package com.saeed.nearlinechat;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;

/** Keeps the existing Qt messaging session eligible to run while the UI is hidden. */
public final class NearlineDeliveryService extends Service {
    private static final String CHANNEL = "nearline.delivery";
    private static final String START = "com.saeed.nearlinechat.DELIVERY_START";
    private static final String STOP = "com.saeed.nearlinechat.DELIVERY_STOP";
    private static final String PREFS = "nearline.delivery";
    private static final String STOP_PREFERENCE = "stop_requested";
    private static final String SESSION = "session";
    private static final int NOTICE_ID = 7321;
    private static final Object LOCK = new Object();
    private static long next;
    private static long requested;
    private static long promoted;

    private long session;
    private PowerManager.WakeLock cpu;

    // The notification can stop delivery before the Qt event loop polls again.
    static boolean stopPreferencePending(Context context) {
        synchronized (LOCK) {
            return context != null
                && context.getSharedPreferences(PREFS, MODE_PRIVATE).getBoolean(STOP_PREFERENCE, false);
        }
    }

    static void clearStopPreference(Context context) {
        synchronized (LOCK) {
            if (context != null)
                context.getSharedPreferences(PREFS, MODE_PRIVATE).edit().remove(STOP_PREFERENCE).commit();
        }
    }

    static int state() {
        synchronized (LOCK) {
            return requested == 0 ? 0 : requested == promoted ? 2 : 1;
        }
    }

    static boolean hasVisibleForegroundNotice(Context context) {
        if (state() != 2 || !NearlineNotifications.canNotify(context)) return false;
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        NotificationChannel channel = manager == null ? null : manager.getNotificationChannel(CHANNEL);
        return channel != null && channel.getImportance() != NotificationManager.IMPORTANCE_NONE;
    }

    static boolean start(Context activity) {
        synchronized (LOCK) {
            if (requested != 0) return true;
            NotificationManager manager = activity.getSystemService(NotificationManager.class);
            NotificationChannel channel = manager == null ? null : manager.getNotificationChannel(CHANNEL);
            if (manager == null || (channel != null && channel.getImportance() == NotificationManager.IMPORTANCE_NONE))
                return false;
            requested = ++next;
            Intent intent = new Intent(activity, NearlineDeliveryService.class)
                .setAction(START).putExtra(SESSION, requested);
            try {
                if (activity.startForegroundService(intent) != null) return true;
            } catch (RuntimeException ignored) {
                // A background start or user/OS restriction can deny the session.
            }
            requested = 0;
            return false;
        }
    }

    static void stop(Context context) {
        synchronized (LOCK) {
            requested = 0;
            // If promotion is queued, onStartCommand must promote first to satisfy
            // startForegroundService's timeout, then stop without holding a lock.
            if (context != null && promoted != 0)
                context.stopService(new Intent(context, NearlineDeliveryService.class));
        }
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        synchronized (LOCK) {
            String action = intent == null ? null : intent.getAction();
            long run = intent == null ? 0 : intent.getLongExtra(SESSION, 0);
            if (STOP.equals(action)) {
                if (run != 0 && run == requested) {
                    getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                        .putBoolean(STOP_PREFERENCE, true).commit();
                    requested = 0;
                    stopSelfResult(startId);
                }
                return START_NOT_STICKY;
            }
            if (!START.equals(action) || run == 0) {
                stopSelfResult(startId);
                return START_NOT_STICKY;
            }
            try {
                Notification note = buildNotification(run);
                if (Build.VERSION.SDK_INT >= 34)
                    startForeground(NOTICE_ID, note, ServiceInfo.FOREGROUND_SERVICE_TYPE_REMOTE_MESSAGING);
                else startForeground(NOTICE_ID, note);
                session = promoted = run;
                if (run != requested) {
                    stopSelfResult(startId);
                    return START_NOT_STICKY;
                }
                if (cpu == null) {
                    PowerManager power = getSystemService(PowerManager.class);
                    if (power == null) throw new IllegalStateException("Power service unavailable");
                    cpu = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "Nearline:BackgroundDelivery");
                    cpu.setReferenceCounted(false);
                }
                // Time-bounded lock; a new explicit session can restore it. An FGS
                // does not override Doze, network restrictions, or force-stop.
                if (!cpu.isHeld()) cpu.acquire(4 * 60 * 60 * 1000L);
                NearlineActivity.updateNearbyMulticastSoon();
            } catch (RuntimeException ignored) {
                if (run == requested) requested = 0;
                stopSelfResult(startId);
            }
            return START_NOT_STICKY;
        }
    }

    private Notification buildNotification(long run) {
        NotificationManager manager = getSystemService(NotificationManager.class);
        NotificationChannel channel = new NotificationChannel(CHANNEL, "Background delivery",
            NotificationManager.IMPORTANCE_LOW);
        channel.setDescription("Shows when Nearline is keeping your current session open");
        channel.setShowBadge(false);
        manager.createNotificationChannel(channel);
        Intent launch = new Intent(this, NearlineActivity.class).setAction(Intent.ACTION_MAIN)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        PendingIntent open = PendingIntent.getActivity(this, NOTICE_ID, launch,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        Intent stop = new Intent(this, NearlineDeliveryService.class).setAction(STOP)
            .putExtra(SESSION, run);
        PendingIntent stopAction = PendingIntent.getService(this, (int) run, stop,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_CANCEL_CURRENT);
        int icon = getResources().getIdentifier("nearline_launcher_monochrome",
            "drawable", getPackageName());
        if (icon == 0) icon = android.R.drawable.ic_dialog_email;
        Notification.Builder builder = new Notification.Builder(this, CHANNEL)
            .setSmallIcon(icon)
            .setContentTitle("Nearline background delivery is on")
            .setContentText("Messages, calls and allowed linked-device activity.")
            .setContentIntent(open)
            .addAction(new Notification.Action.Builder(null, "Stop delivery", stopAction).build())
            .setCategory(Notification.CATEGORY_SERVICE)
            .setVisibility(Notification.VISIBILITY_PRIVATE)
            .setOngoing(true)
            .setShowWhen(false);
        if (Build.VERSION.SDK_INT >= 31)
            builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        return builder.build();
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public void onDestroy() {
        synchronized (LOCK) {
            if (cpu != null && cpu.isHeld()) cpu.release();
            if (session != 0 && session == requested) requested = 0;
            if (session == promoted) promoted = 0;
        }
        NearlineActivity.updateNearbyMulticastSoon();
        super.onDestroy();
    }
}
