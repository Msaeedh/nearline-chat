package com.saeed.nearlinechat;

import android.app.AlarmManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.util.Log;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;

/** Local, best-effort alarms. No task text, network connection or Qt Activity is required. */
public final class NearlineTaskAlarm extends BroadcastReceiver {
    private static final String TAG = "NearlineTaskAlarm";
    private static final String FIRE = "com.saeed.nearlinechat.TASK_ALARM";
    private static final String CHANNEL = "nearline.task-reminders";
    private static final String SETTINGS = "nearline-task-alarms";
    private static final String LEDGER = "nearline-task-alarm-delivered";
    private static final int NOTICE = 7430;
    private static final int MAX_FILE = 12 * 1024 * 1024;
    private static final long GRACE = 86400000L;
    private static final ExecutorService WORK = Executors.newSingleThreadExecutor();
    private static final AtomicBoolean refreshQueued = new AtomicBoolean();
    private static volatile long nextWake = Long.MAX_VALUE;

    // JNI entry point. Commit the path and preference before returning so an existing
    // alarm can never act on an older setting while waiting for the worker.
    public static boolean configure(Context context, String path, boolean enabled) {
        if (context == null) return false;
        final Context app = context.getApplicationContext();
        final boolean usable = privateTaskFile(app, path) != null;
        synchronized (NearlineTaskAlarm.class) {
            SharedPreferences config = app.getSharedPreferences(SETTINGS, Context.MODE_PRIVATE);
            if (!config.edit().putString("path", path == null ? "" : path)
                .putBoolean("enabled", enabled && usable).commit()) return false;
        }
        changed(app);
        return usable;
    }

    public static void changed(Context context) {
        if (context == null) return;
        Context app = context.getApplicationContext();
        if (!refreshQueued.compareAndSet(false, true)) return;
        WORK.execute(() -> {
            refreshQueued.set(false);
            refresh(app);
        });
    }

    // With Qt alive, check the exact due time without repeatedly reading disk.
    // The alarm path is still responsible for delivery and deduplication.
    public static void tick(Context context) {
        if (System.currentTimeMillis() >= nextWake) changed(context);
    }

    public static boolean wasDelivered(Context context, String id, long at) {
        return context != null && id != null && at > 0
            && context.getSharedPreferences(LEDGER, Context.MODE_PRIVATE).getLong(id, 0) == at;
    }

    @Override public void onReceive(Context context, Intent intent) {
        final String action = intent == null ? null : intent.getAction();
        if (!FIRE.equals(action) && !Intent.ACTION_BOOT_COMPLETED.equals(action)
                && !Intent.ACTION_TIME_CHANGED.equals(action) && !Intent.ACTION_MY_PACKAGE_REPLACED.equals(action))
            return;
        final PendingResult done = goAsync();
        final Context app = context.getApplicationContext();
        WORK.execute(() -> {
            try { refresh(app, action); }
            finally { done.finish(); }
        });
    }

    private static File privateTaskFile(Context context, String source) {
        if (source == null || source.isEmpty()) return null;
        try {
            File path = new File(source).getCanonicalFile();
            String root = context.getFilesDir().getCanonicalPath() + File.separator;
            String suffix = File.separator + "private-tasks" + File.separator + "nearby-v1.json";
            return path.getPath().startsWith(root) && path.getPath().endsWith(suffix) ? path : null;
        } catch (IOException | SecurityException ex) { return null; }
    }

    private static JSONObject readPlan(Context context, String source) {
        File path = privateTaskFile(context, source);
        if (path == null || !path.isFile() || path.length() > MAX_FILE) return null;
        try {
            try (FileInputStream input = new FileInputStream(path);
                 ByteArrayOutputStream bytes = new ByteArrayOutputStream()) {
                final byte[] block = new byte[16384];
                for (int n; (n = input.read(block)) != -1;) {
                    if (bytes.size() > MAX_FILE - n) return null;
                    bytes.write(block, 0, n);
                }
                JSONObject envelope = new JSONObject(new String(bytes.toByteArray(), StandardCharsets.UTF_8));
                JSONObject plan = envelope.optJSONObject("pendingSystemReminders");
                return envelope.optInt("version") == 1 && plan != null && plan.length() <= 1024 ? plan : null;
            }
        } catch (IOException | org.json.JSONException | SecurityException ex) { return null; }
    }

    private static void refresh(Context context) { refresh(context, null); }

    private static synchronized void refresh(Context context, String action) {
        nextWake = Long.MAX_VALUE;
        final AlarmManager alarms = context.getSystemService(AlarmManager.class);
        if (alarms == null) return;
        final PendingIntent wake = PendingIntent.getBroadcast(context, NOTICE,
            new Intent(context, NearlineTaskAlarm.class).setAction(FIRE),
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        SharedPreferences config = context.getSharedPreferences(SETTINGS, Context.MODE_PRIVATE);
        if (!config.getBoolean("enabled", false)) {
            if (action != null) Log.i(TAG, action + ": reminders disabled");
            alarms.cancel(wake);
            return;
        }
        JSONObject plan = readPlan(context, config.getString("path", ""));
        if (plan == null) {
            if (action != null) Log.w(TAG, action + ": reminder plan unavailable");
            alarms.cancel(wake);
            return;
        }
        final long now = System.currentTimeMillis();
        final SharedPreferences ledger = context.getSharedPreferences(LEDGER, Context.MODE_PRIVATE);
        final ArrayList<String> fired = new ArrayList<>();
        long next = Long.MAX_VALUE;
        boolean canNotify = canNotify(context);
        for (Iterator<String> it = plan.keys(); it.hasNext();) {
            final String key = it.next();
            final long when = plan.optLong(key, 0);
            if (when < 946684800000L || when >= 4102444800000L || when % 60000L != 0 || when < now - GRACE
                    || ledger.getLong(key, 0) == when) continue;
            if (when <= now) {
                if (canNotify) fired.add(key);
            } else next = Math.min(next, when);
        }
        if (action != null)
            Log.i(TAG, action + ": plan rows=" + plan.length() + " due=" + fired.size()
                + " Android notifications allowed=" + canNotify);
        if (!fired.isEmpty()) {
            SharedPreferences.Editor delivery = ledger.edit();
            for (String id : fired) delivery.putLong(id, plan.optLong(id));
            // Persist first so an interrupted/repeated system broadcast won't buzz twice.
            if (delivery.commit()) {
                if (show(context)) Log.i(TAG, "Android To-do reminder submitted");
                else {
                    SharedPreferences.Editor retry = ledger.edit();
                    for (String id : fired) retry.remove(id);
                    if (retry.commit()) next = Math.min(next, now + 60000L);
                }
            } else next = Math.min(next, now + 60000L);
        }
        nextWake = next;
        if (next == Long.MAX_VALUE) alarms.cancel(wake);
        else alarms.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, next, wake);
    }

    // Exposed only to the local UI/paired status protocol. Check the To-do
    // channel as well as the app's Android notification grant.
    public static boolean notificationsAllowed(Context context) {
        return context != null && canNotify(context);
    }

    private static boolean canNotify(Context context) {
        if (!NearlineNotifications.canNotify(context)) return false;
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel(CHANNEL, "Private To-do reminders",
            NotificationManager.IMPORTANCE_DEFAULT));
        NotificationChannel channel = manager.getNotificationChannel(CHANNEL);
        return channel != null && channel.getImportance() != NotificationManager.IMPORTANCE_NONE;
    }

    private static boolean show(Context context) {
        Intent launch = new Intent(context, NearlineActivity.class)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        PendingIntent open = PendingIntent.getActivity(context, NOTICE, launch,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        int icon = context.getResources().getIdentifier("nearline_launcher_monochrome", "drawable",
            context.getPackageName());
        if (icon == 0) icon = android.R.drawable.ic_dialog_info;
        Notification note = new Notification.Builder(context, CHANNEL)
            .setSmallIcon(icon).setContentTitle("Nearline")
            .setContentText("Private To-do reminder").setVisibility(Notification.VISIBILITY_PRIVATE)
            .setCategory(Notification.CATEGORY_REMINDER).setContentIntent(open).setAutoCancel(true).build();
        try {
            context.getSystemService(NotificationManager.class).notify(NOTICE, note);
            return true;
        } catch (SecurityException denied) {
            Log.w(TAG, "Android rejected the To-do notification");
            return false;
        }
    }
}
