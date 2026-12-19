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

/** Keeps a user-selected receiving session alive independently of the visible Qt page. */
public final class NearlinePlaybackListening extends Service {
    private static final String CHANNEL = "nearline.playback.listening";
    private static final String START = "com.saeed.nearlinechat.PLAYBACK_LISTEN_START";
    private static final String STOP = "com.saeed.nearlinechat.PLAYBACK_LISTEN_STOP";
    private static final String SESSION = "session";
    private static final int NOTICE_ID = 7325;
    private static final Object LOCK = new Object();
    private static long requested;
    private static long promoted;
    private long active;
    private PowerManager.WakeLock cpu;

    // Process-local, ephemeral session IDs. Never resume audio after force-stop or restart.
    private static native void listeningEnded(long session, boolean failed);

    static boolean start(Context activity, long session) {
        if (activity == null || session == 0) return false;
        synchronized (LOCK) {
            if (requested != 0) return requested == session;
            requested = session;
            try {
                Intent intent = new Intent(activity, NearlinePlaybackListening.class)
                    .setAction(START).putExtra(SESSION, session);
                if (activity.startForegroundService(intent) != null) return true;
            } catch (RuntimeException ignored) {
                // A background start or OS restriction can reject the request.
            }
            requested = 0;
            return false;
        }
    }

    static void stop(Context context, long session) {
        synchronized (LOCK) {
            if (session == 0 || requested != session) return;
            requested = 0;
            // A queued launch still needs to call startForeground before stopping.
            if (context != null && promoted == session)
                context.stopService(new Intent(context, NearlinePlaybackListening.class));
        }
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        long session = intent == null ? 0 : intent.getLongExtra(SESSION, 0);
        String action = intent == null ? null : intent.getAction();
        boolean ended = false;
        boolean failed = false;
        synchronized (LOCK) {
            if (STOP.equals(action)) {
                if (session != 0 && session == active && session == requested) {
                    requested = 0;
                    releaseWakeLock();
                    stopSelfResult(startId);
                    ended = true;
                }
            } else if (START.equals(action) && session != 0) {
                try {
                    Notification note = notification(session);
                    if (Build.VERSION.SDK_INT >= 29)
                        startForeground(NOTICE_ID, note, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK);
                    else startForeground(NOTICE_ID, note);
                    active = promoted = session;
                    if (session != requested) {
                        releaseWakeLock();
                        // A newer start, if any, owns the next foreground notification.
                        if (requested == 0) stopSelfResult(startId);
                    } else {
                        if (cpu == null) {
                            PowerManager manager = getSystemService(PowerManager.class);
                            if (manager != null) {
                                cpu = manager.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,
                                    "Nearline:PlaybackListening");
                                cpu.setReferenceCounted(false);
                            }
                        }
                        // Protect the live receiver only. Android can still stop the app
                        // or restrict networking; never acquire a permanent lock.
                        if (cpu != null && !cpu.isHeld()) cpu.acquire(4 * 60 * 60 * 1000L);
                    }
                } catch (RuntimeException ignored) {
                    if (session == requested) {
                        requested = 0;
                        ended = failed = true;
                    }
                    releaseWakeLock();
                    if (requested == 0) stopSelfResult(startId);
                }
            } else {
                stopSelfResult(startId);
            }
        }
        if (ended) listeningEnded(session, failed);
        return START_NOT_STICKY;
    }

    private Notification notification(long session) {
        NotificationManager manager = getSystemService(NotificationManager.class);
        NotificationChannel channel = new NotificationChannel(CHANNEL, "Playback Audio",
            NotificationManager.IMPORTANCE_LOW);
        channel.setDescription("Shows when you are listening to audio from a linked device");
        channel.setShowBadge(false);
        manager.createNotificationChannel(channel);
        Intent open = new Intent(this, NearlineActivity.class).setAction(Intent.ACTION_MAIN)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        Intent stop = new Intent(this, NearlinePlaybackListening.class).setAction(STOP)
            .putExtra(SESSION, session);
        PendingIntent openAction = PendingIntent.getActivity(this, NOTICE_ID, open,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stopAction = PendingIntent.getService(this, (int) session, stop,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_CANCEL_CURRENT);
        int icon = getResources().getIdentifier("nearline_launcher_monochrome", "drawable", getPackageName());
        if (icon == 0) icon = android.R.drawable.ic_media_play;
        Notification.Builder builder = new Notification.Builder(this, CHANNEL)
            .setSmallIcon(icon)
            .setContentTitle("Nearline Playback Audio")
            .setContentText("Listening to a linked device")
            .setContentIntent(openAction)
            .addAction(new Notification.Action.Builder(null, "Stop audio", stopAction).build())
            .setCategory(Notification.CATEGORY_TRANSPORT)
            .setVisibility(Notification.VISIBILITY_PRIVATE)
            .setOnlyAlertOnce(true)
            .setOngoing(true)
            .setShowWhen(false);
        if (Build.VERSION.SDK_INT >= 31)
            builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        return builder.build();
    }

    private void releaseWakeLock() {
        if (cpu != null && cpu.isHeld()) cpu.release();
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public void onDestroy() {
        long ended = 0;
        synchronized (LOCK) {
            releaseWakeLock();
            if (active != 0 && active == requested) {
                ended = active;
                requested = 0;
            }
            if (active == promoted) promoted = 0;
        }
        if (ended != 0) listeningEnded(ended, false);
        super.onDestroy();
    }
}
