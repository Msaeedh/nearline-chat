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
import android.os.Build;
import android.os.Handler;
import android.os.Looper;

/** Android alerts from an already running Nearline session. Not a push service. */
public final class NearlineNotifications {
    private static final String ACTIVITY_CHANNEL = "nearline.activity";
    private static final String CALL_CHANNEL = "nearline.calls";
    private static final int REQUEST_NOTIFICATIONS = 20741;
    private static final int NOTICE_ID_BASE = 7300;
    private static final int NOTICE_SLOTS = 8;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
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

    public static void post(Context context, String kind) {
        Context app = context.getApplicationContext();
        MAIN.post(() -> postOnMain(app, kind));
    }

    private static void postOnMain(Context context, String kind) {
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        if (manager == null || !manager.areNotificationsEnabled()) return;
        if (Build.VERSION.SDK_INT >= 33
            && context.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                != PackageManager.PERMISSION_GRANTED) return;

        boolean call = "call".equals(kind);
        String channelId = call ? CALL_CHANNEL : ACTIVITY_CHANNEL;
        NotificationChannel channel = new NotificationChannel(
            channelId, call ? "Incoming calls" : "Chat and room activity",
            call ? NotificationManager.IMPORTANCE_HIGH : NotificationManager.IMPORTANCE_DEFAULT);
        manager.createNotificationChannel(channel);

        Intent launch = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
        if (launch == null) return;
        PendingIntent open = PendingIntent.getActivity(context, 0, launch,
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

        Notification notification = new Notification.Builder(context, channelId)
            .setSmallIcon(icon)
            .setContentTitle("Nearline Chat")
            .setContentText(body)
            .setVisibility(Notification.VISIBILITY_PRIVATE)
            .setContentIntent(open)
            .setAutoCancel(true)
            .setTimeoutAfter(call ? 28000 : 7200000)
            .setCategory(call ? Notification.CATEGORY_CALL : Notification.CATEGORY_MESSAGE)
            .build();
        try {
            manager.notify(NOTICE_ID_BASE + (call ? NOTICE_SLOTS : nextNotice++ % NOTICE_SLOTS),
                notification);
        } catch (SecurityException ignored) {
            // The user can revoke this system permission at any time.
        }
    }

    public static void clearCalls(Context context) {
        Context app = context.getApplicationContext();
        MAIN.post(() -> {
            NotificationManager manager = app.getSystemService(NotificationManager.class);
            if (manager != null) manager.cancel(NOTICE_ID_BASE + NOTICE_SLOTS);
        });
    }
}
