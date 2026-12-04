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
import java.util.concurrent.atomic.AtomicBoolean;

/** Keeps the user-started, native Qt room awake when its Activity is hidden. */
public final class NearlineHostService extends Service {
    private static final String CHANNEL = "nearline.host";
    private static final String START = "com.saeed.nearlinechat.HOST_START";
    private static final String STOP = "com.saeed.nearlinechat.HOST_STOP";
    private static final String SESSION = "session";
    private static final int NOTICE_ID = 7320;
    private static final Object LOCK = new Object();
    private static final AtomicBoolean stopRequested = new AtomicBoolean();
    private static long next;
    private static long requested;
    private static long promoted;

    private long session;
    private PowerManager.WakeLock cpu;

    public static boolean start(Context activity) {
        synchronized (LOCK) {
            if (requested != 0) return true;
            requested = ++next;
            stopRequested.set(false);
            Intent intent = new Intent(activity, NearlineHostService.class).setAction(START)
                .putExtra(SESSION, requested);
            try {
                if (activity.startForegroundService(intent) != null) return true;
            } catch (RuntimeException ignored) {
                // Background-start restrictions or revoked permission. No
                // network listener should remain if Android won't let us host.
            }
            requested = 0;
            return false;
        }
    }

    public static void stop(Context context) {
        synchronized (LOCK) {
            if (context == null) return;
            requested = 0;
            // If promotion is queued but not run, let onStartCommand promote
            // first, then immediately stop. This avoids Android's FGS timeout.
            if (promoted != 0) context.stopService(new Intent(context, NearlineHostService.class));
        }
    }

    public static boolean takeStopRequest() {
        return stopRequested.getAndSet(false);
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        synchronized (LOCK) {
            String action = intent == null ? null : intent.getAction();
            long run = intent == null ? 0 : intent.getLongExtra(SESSION, 0);
            if (STOP.equals(action)) {
                if (run != 0 && run == requested) {
                    requested = 0;
                    stopRequested.set(true);
                    stopSelfResult(startId);
                } else if (requested == 0) {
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
                if (Build.VERSION.SDK_INT >= 34) {
                    startForeground(NOTICE_ID, note, ServiceInfo.FOREGROUND_SERVICE_TYPE_REMOTE_MESSAGING);
                } else {
                    startForeground(NOTICE_ID, note);
                }
                session = promoted = run;
                if (run == requested) {
                    if (cpu == null) {
                        PowerManager power = getSystemService(PowerManager.class);
                        if (power == null) throw new IllegalStateException("Power service unavailable");
                        cpu = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "Nearline:DeviceHost");
                        cpu.setReferenceCounted(false);
                    }
                    if (!cpu.isHeld()) cpu.acquire();
                } else {
                    stopSelfResult(startId);
                }
            } catch (RuntimeException ignored) {
                if (run == requested) {
                    requested = 0;
                    stopRequested.set(true);
                }
                stopSelfResult(startId);
            }
            // No hidden restart after force-stop, application termination, or reboot.
            return START_NOT_STICKY;
        }
    }

    private Notification buildNotification(long run) {
        NotificationManager manager = getSystemService(NotificationManager.class);
        NotificationChannel channel = new NotificationChannel(CHANNEL, "Room hosting",
            NotificationManager.IMPORTANCE_LOW);
        channel.setDescription("Shows when this device is hosting a Nearline room");
        channel.setShowBadge(false);
        manager.createNotificationChannel(channel);

        Intent launch = new Intent(this, NearlineActivity.class)
            .setAction(Intent.ACTION_MAIN)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        PendingIntent open = PendingIntent.getActivity(this, 7320, launch,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        Intent stop = new Intent(this, NearlineHostService.class).setAction(STOP)
            .putExtra(SESSION, run);
        // Different identity per launch, so an action from an old
        // notification can't stop a room that was started again afterward.
        PendingIntent stopAction = PendingIntent.getService(this, (int) run, stop,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_CANCEL_CURRENT);
        int icon = getResources().getIdentifier("nearline_launcher_monochrome",
            "drawable", getPackageName());
        if (icon == 0) icon = android.R.drawable.ic_dialog_email;

        Notification.Builder builder = new Notification.Builder(this, CHANNEL)
            .setSmallIcon(icon)
            .setContentTitle("Nearline room is online")
            .setContentText("This device is hosting. Tap to return.")
            .setContentIntent(open)
            .addAction(new Notification.Action.Builder(null, "Stop hosting", stopAction).build())
            .setCategory(Notification.CATEGORY_SERVICE)
            .setVisibility(Notification.VISIBILITY_PRIVATE)
            .setOngoing(true)
            .setShowWhen(false);
        if (Build.VERSION.SDK_INT >= 31) {
            builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        }
        return builder.build();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public void onDestroy() {
        synchronized (LOCK) {
            if (cpu != null && cpu.isHeld()) cpu.release();
            if (session != 0 && session == requested) {
                requested = 0;
                stopRequested.set(true);
            }
            if (session == promoted) promoted = 0;
        }
        super.onDestroy();
    }
}
