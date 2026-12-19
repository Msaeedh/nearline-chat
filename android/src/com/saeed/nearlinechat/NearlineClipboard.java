package com.saeed.nearlinechat;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.PersistableBundle;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicInteger;

/** Explicit clipboard actions. Notification callbacks never read the clipboard. */
public final class NearlineClipboard {
    private static final String CHANNEL = "nearline.clipboard";
    private static final String ACTION = "com.saeed.nearlinechat.CLIPBOARD";
    private static final String MARKER = "com.saeed.nearlinechat.LINKED_CLIPBOARD";
    private static volatile String token;
    private static final int SEND = 7331, COPY = 7332;
    private static final AtomicInteger pendingAction = new AtomicInteger();
    private static volatile Context context;
    private static volatile boolean allowed;

    static void attach(Context app) {
        context = app.getApplicationContext();
        android.content.SharedPreferences prefs = context.getSharedPreferences("nearline.clipboard", Context.MODE_PRIVATE);
        token = prefs.getString("shortcut_token", null);
        if (token == null) {
            token = UUID.randomUUID().toString();
            prefs.edit().putString("shortcut_token", token).apply();
        }
    }

    static void refreshShortcut() {
        if (allowed) show(SEND, 1, "Nearline clipboard sharing", "Send the current clipboard to linked devices.", "Send clipboard", true);
    }

    static void accept(Intent intent) {
        if (token != null && intent != null && ACTION.equals(intent.getAction())
                && token.equals(intent.getStringExtra("token"))) {
            int value = intent.getIntExtra("kind", 0);
            if (value == 1 || value == 2) pendingAction.set(value);
        }
    }

    public static int takeAction() { return pendingAction.getAndSet(0); }

    public static void setEnabled(boolean enabled) {
        allowed = enabled;
        Context c = context;
        if (c == null) return;
        NotificationManager m = c.getSystemService(NotificationManager.class);
        if (!enabled) {
            pendingAction.set(0);
            if (m != null) { m.cancel(SEND); m.cancel(COPY); }
        } else refreshShortcut();
    }

    public static void notifyReceived() {
        if (allowed) show(COPY, 2, "Linked clipboard ready", "Open Nearline to copy it. Nothing is shown on the notification.", "Copy to clipboard", false);
    }

    public static void clearReceivedNotice() {
        Context c = context;
        if (c == null) return;
        NotificationManager m = c.getSystemService(NotificationManager.class);
        if (m != null) m.cancel(COPY);
    }

    private static void show(int id, int kind, String title, String detail, String action, boolean ongoing) {
        Context c = context;
        if (c == null || !NearlineNotifications.canNotify(c)) return;
        NotificationManager m = c.getSystemService(NotificationManager.class);
        if (m == null) return;
        NotificationChannel channel = new NotificationChannel(CHANNEL, "Linked clipboard", NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        m.createNotificationChannel(channel);
        if (m.getNotificationChannel(CHANNEL).getImportance() == NotificationManager.IMPORTANCE_NONE) return;
        Intent intent = new Intent(c, NearlineActivity.class).setAction(ACTION)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP)
            .putExtra("kind", kind).putExtra("token", token);
        PendingIntent open = PendingIntent.getActivity(c, id, intent,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        int icon = c.getResources().getIdentifier("nearline_launcher_monochrome", "drawable", c.getPackageName());
        if (icon == 0) icon = android.R.drawable.ic_dialog_email;
        m.notify(id, new Notification.Builder(c, CHANNEL).setSmallIcon(icon)
            .setContentTitle(title).setContentText(detail).setVisibility(Notification.VISIBILITY_PRIVATE)
            .setContentIntent(open).setOngoing(ongoing).setAutoCancel(!ongoing).setShowWhen(false)
            .addAction(new Notification.Action.Builder(null, action, open).build()).build());
    }

    public static boolean sensitive() {
        Context c = context;
        if (c == null || !NearlineActivity.clipboardWindowFocused()) return true;
        try {
            ClipboardManager manager = c.getSystemService(ClipboardManager.class);
            ClipDescription description = manager == null ? null : manager.getPrimaryClipDescription();
            PersistableBundle extras = description == null ? null : description.getExtras();
            return extras != null && (extras.getBoolean("android.content.extra.IS_SENSITIVE", false)
                || extras.getBoolean(MARKER, false));
        } catch (RuntimeException denied) { return true; }
    }

    public static boolean copyText(String text) {
        if (text == null || text.isEmpty()) return false;
        return copy(ClipData.newPlainText("Nearline clipboard", text));
    }

    public static boolean copyImage(byte[] png) {
        Context c = context;
        if (c == null || !NearlineActivity.clipboardWindowFocused()) return false;
        Uri uri = NearlineClipboardImage.stage(c, png);
        if (uri == null) return false;
        return copy(new ClipData("Nearline clipboard image", new String[]{"image/png"}, new ClipData.Item(uri)));
    }

    private static boolean copy(ClipData clip) {
        Context c = context;
        if (c == null || !allowed || !NearlineActivity.clipboardWindowFocused()) return false;
        try {
            ClipboardManager manager = c.getSystemService(ClipboardManager.class);
            if (manager == null) return false;
            PersistableBundle extras = new PersistableBundle();
            extras.putBoolean(MARKER, true);
            clip.getDescription().setExtras(extras);
            manager.setPrimaryClip(clip);
            return true;
        } catch (RuntimeException denied) { return false; }
    }

    private NearlineClipboard() {}
}
