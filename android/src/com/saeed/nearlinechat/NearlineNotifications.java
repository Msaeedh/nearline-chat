package com.saeed.nearlinechat;

import android.Manifest;
import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.media.AudioAttributes;
import android.media.RingtoneManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.service.notification.StatusBarNotification;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicReference;

/** Android alerts from an already running Nearline session. Not a push service. */
public final class NearlineNotifications {
    private static final String ACTIVITY_CHANNEL = "nearline.activity";
    private static final String CALL_CHANNEL = "nearline.calls";
    private static final int REQUEST_NOTIFICATIONS = 20741;
    private static final int NOTICE_ID_BASE = 7300;
    private static final int NOTICE_SLOTS = 8;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    static final String OPEN_CALL = "com.saeed.nearlinechat.OPEN_CALL";
    static final String CALL_TOKEN = "nearlineCallToken";
    static final int CALL_TIMEOUT = 28000;
    private static volatile String currentToken;
    private static volatile String currentRoom;
    private static final AtomicReference<String> openedRoom = new AtomicReference<>();
    private static int nextNotice = 0;

    private NearlineNotifications() {}

    public static void requestPermission(Context context) {
        if (Build.VERSION.SDK_INT >= 33 && context instanceof Activity
            && context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) {
            ((Activity) context).requestPermissions(
                new String[]{Manifest.permission.POST_NOTIFICATIONS}, REQUEST_NOTIFICATIONS);
        }
    }

    public static boolean canNotify(Context context) {
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        return manager != null && manager.areNotificationsEnabled()
            && (Build.VERSION.SDK_INT < 33 || context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                == PackageManager.PERMISSION_GRANTED);
    }

    public static boolean canUseFullScreen(Context context) {
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        return manager != null && (Build.VERSION.SDK_INT >= 34 ? manager.canUseFullScreenIntent()
            : Build.VERSION.SDK_INT < 29 || context.checkSelfPermission(Manifest.permission.USE_FULL_SCREEN_INTENT)
                == PackageManager.PERMISSION_GRANTED);
    }

    public static void post(Context context, String kind, String room, String title, String preview, String key) {
        Context app = context.getApplicationContext();
        MAIN.post(() -> postOnMain(app, kind, room, title, preview, key));
    }

    public static void dismissMessage(Context context, String key) {
        if (key == null || key.isEmpty()) return;
        Context app = context.getApplicationContext();
        MAIN.post(() -> {
            NotificationManager manager = app.getSystemService(NotificationManager.class);
            if (manager == null) return;
            for (StatusBarNotification notification : manager.getActiveNotifications()) {
                if (key.equals(notification.getTag())) manager.cancel(key, notification.getId());
            }
        });
    }

    private static void postOnMain(Context context, String kind, String room,
                                   String title, String preview, String key) {
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        if (manager == null || !canNotify(context)) return;

        boolean call = "call".equals(kind);
        String channelId = call ? CALL_CHANNEL : ACTIVITY_CHANNEL;
        NotificationChannel channel = new NotificationChannel(
            channelId, call ? "Incoming calls" : "Chat and room activity",
            call ? NotificationManager.IMPORTANCE_HIGH : NotificationManager.IMPORTANCE_DEFAULT);
        if (call) {
            channel.setSound(RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE),
                new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_NOTIFICATION_RINGTONE).build());
            channel.enableVibration(true);
            channel.setLockscreenVisibility(Notification.VISIBILITY_PRIVATE);
        }
        manager.createNotificationChannel(channel);

        Intent launch = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
        if (launch == null) return;
        String callToken = null;
        if (call && room != null && !room.isEmpty() && room.length() <= 200) {
            callToken = UUID.randomUUID().toString();
            currentRoom = room;
            currentToken = callToken;
            launch.setAction(OPEN_CALL).putExtra(CALL_TOKEN, callToken)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            final String scheduledToken = callToken;
            MAIN.postDelayed(() -> {
                if (scheduledToken.equals(currentToken)) clearCallOnMain(context);
            }, CALL_TIMEOUT);
        }
        PendingIntent open = PendingIntent.getActivity(context, call ? 7309 : 0, launch,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        int icon = context.getResources().getIdentifier("nearline_launcher_monochrome",
            "drawable", context.getPackageName());
        if (icon == 0) icon = android.R.drawable.ic_dialog_email;

        String body = "New room activity";
        if (call) body = "Incoming voice call";
        else if ("message".equals(kind)) body = "New chat message";
        else if ("file".equals(kind)) body = "New shared file";
        else if ("voice".equals(kind)) body = "New voice note";
        else if ("host-online".equals(kind)) body = "A room host is back online";
        else if ("connection".equals(kind)) body = "Connection update";
        else if ("task".equals(kind)) body = "Private To-do reminder";

        Notification.Builder builder = new Notification.Builder(context, channelId)
            .setSmallIcon(icon)
            .setContentTitle(title == null || title.isEmpty() ? "Nearline Chat" : title)
            .setContentText(preview == null || preview.isEmpty() ? body : preview)
            .setVisibility(Notification.VISIBILITY_PRIVATE)
            .setContentIntent(open)
            .setAutoCancel(true)
            .setTimeoutAfter(call ? CALL_TIMEOUT : 7200000)
            .setCategory(call ? Notification.CATEGORY_CALL : Notification.CATEGORY_MESSAGE);
        if (preview != null && !preview.isEmpty())
            builder.setStyle(new Notification.BigTextStyle().bigText(preview));
        if (callToken != null && canUseFullScreen(context)) {
            Intent overlay = new Intent(context, NearlineCallActivity.class)
                .putExtra(CALL_TOKEN, callToken)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            PendingIntent fullscreen = PendingIntent.getActivity(context, 7310, overlay,
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
            builder.setFullScreenIntent(fullscreen, true);
        }
        try {
            int slot = NOTICE_ID_BASE + (call ? NOTICE_SLOTS : nextNotice++ % NOTICE_SLOTS);
            if (call) manager.notify(slot, builder.build());
            else {
                // Keep the same bounded number of notifications even when
                // different linked message keys use the same rotating slot.
                for (StatusBarNotification notification : manager.getActiveNotifications()) {
                    if (notification.getId() == slot) manager.cancel(notification.getTag(), slot);
                }
                manager.notify(key == null || key.isEmpty() ? null : key, slot, builder.build());
            }
        } catch (SecurityException ignored) {
            if (call) {
                // Special access or notification permission can change mid-post.
                builder.setFullScreenIntent(null, false);
                try { manager.notify(NOTICE_ID_BASE + NOTICE_SLOTS, builder.build()); }
                catch (SecurityException revoked) { clearCallOnMain(context); }
            }
        }
    }

    static boolean validCall(String token) {
        return token != null && token.equals(currentToken);
    }

    static void acceptCallLaunch(Intent intent) {
        if (intent == null || !OPEN_CALL.equals(intent.getAction())) return;
        try {
            final String token = intent.getStringExtra(CALL_TOKEN);
            intent.removeExtra(CALL_TOKEN);
            if (validCall(token) && currentRoom != null) openedRoom.set(currentRoom);
        } catch (RuntimeException ignored) {
            // The chat Activity is exported for launcher/invite handling.
        }
    }

    static String takeOpenedCallRoom() { return openedRoom.getAndSet(null); }

    private static void clearCallOnMain(Context app) {
        currentToken = null;
        currentRoom = null;
        openedRoom.set(null);
        NotificationManager manager = app.getSystemService(NotificationManager.class);
        if (manager != null) manager.cancel(NOTICE_ID_BASE + NOTICE_SLOTS);
    }

    public static void clearCalls(Context context) {
        if (context == null) return;
        Context app = context.getApplicationContext();
        MAIN.post(() -> clearCallOnMain(app));
    }
}
