package com.saeed.nearlinechat;

import android.app.Activity;
import android.app.KeyguardManager;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.graphics.Bitmap;
import android.graphics.PixelFormat;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image;
import android.media.ImageReader;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.media.projection.MediaProjectionConfig;
import android.view.WindowManager;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.DisplayMetrics;
import java.io.ByteArrayOutputStream;

/**
 * View-only capture on an already authenticated, locally approved session.
 * The application must call stop() when peer trust, connection or approval ends.
 * This class has no network access, input injection, recording or unattended start.
 */
public final class NearlineProjection extends Service {
    private static final String CHANNEL = "nearline.projection";
    private static final String START = "nearline.projection.START";
    private static final String STOP = "nearline.projection.STOP";
    private static final String SESSION = "session";
    private static final String CONSENT = "consent";
    private static final int NOTICE = 7322;
    private static final int REQUEST_FIRST = 0x6000;
    private static final int REQUEST_LAST = 0x6fff;
    private static final int LONG_EDGE = 960;
    private static final int MAX_JPEG = 768 * 1024;
    private static final long FRAME_PERIOD_MS = 140;
    private static final Object LOCK = new Object();
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static long requested;
    private static long running;
    private static boolean fullDisplay;
    private static int captureWidth, captureHeight, captureRotation;
    private static int pendingCode;
    private static int nextCode = REQUEST_FIRST;
    private static byte[] latest;
    private static long latestAt;

    private MediaProjection projection;
    private VirtualDisplay display;
    private ImageReader reader;
    private HandlerThread captureThread;
    private long localSession;
    private long lastFrameMs;
    private boolean receiverRegistered;

    private final BroadcastReceiver screenOff = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (Intent.ACTION_SCREEN_OFF.equals(intent.getAction())) finish();
        }
    };
    private final MediaProjection.Callback projectionCallback = new MediaProjection.Callback() {
        @Override public void onStop() { finish(); }
        @Override public void onCapturedContentResize(int width, int height) {
            // OEMs may offer single-app capture even for a default-display request.
            // Never send input with coordinates derived from a differently sized surface.
            synchronized (LOCK) {
                if (!fullDisplay || requested != localSession
                        || width == captureWidth && height == captureHeight) return;
            }
            finish();
        }
    };

    /** Called on the open Activity's main thread only, after the target presses Approve. */
    public static boolean request(Activity activity, long session) {
        return request(activity, session, false);
    }

    /** Full-display mode must be explicitly described by the local approval UI. */
    public static boolean request(Activity activity, long session, boolean full) {
        if (Looper.myLooper() != Looper.getMainLooper() || session <= 0 ||
                activity.isFinishing() || !activity.hasWindowFocus() || !unlocked(activity)) return false;
        MediaProjectionManager manager = activity.getSystemService(MediaProjectionManager.class);
        NotificationManager notifications = activity.getSystemService(NotificationManager.class);
        if (manager == null || notifications == null || !notifications.areNotificationsEnabled()) return false;
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel channel = notifications.getNotificationChannel(CHANNEL);
            if (channel != null && channel.getImportance() == NotificationManager.IMPORTANCE_NONE) return false;
        }
        final int requestCode;
        synchronized (LOCK) {
            if (requested != 0 || running != 0 || nextCode > REQUEST_LAST) return false;
            requestCode = nextCode++;
            requested = session;
            fullDisplay = full;
            pendingCode = requestCode;
        }
        try {
            Intent permission = full && Build.VERSION.SDK_INT >= 34
                ? manager.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay())
                : manager.createScreenCaptureIntent();
            activity.startActivityForResult(permission, requestCode);
            MAIN.postDelayed(() -> {
                synchronized (LOCK) {
                    if (pendingCode != requestCode) return;
                    clearLocked(session);
                }
            }, 60_000L);
            return true;
        } catch (RuntimeException denied) {
            synchronized (LOCK) { clearLocked(session); }
            return false;
        }
    }

    /** Dispatch before other Activity result handlers; consumed codes are never reused in-process. */
    public static boolean handleResult(Activity activity, int code, int result, Intent consent) {
        if (code < REQUEST_FIRST || code > REQUEST_LAST) return false;
        final long session;
        synchronized (LOCK) {
            if (code != pendingCode) return true;
            session = requested;
            pendingCode = 0;
            if (result != Activity.RESULT_OK || consent == null || !unlocked(activity)) {
                clearLocked(session);
                return true;
            }
        }
        try {
            Intent start = new Intent(activity, NearlineProjection.class).setAction(START)
                .putExtra(SESSION, session).putExtra(CONSENT, consent);
            if (Build.VERSION.SDK_INT >= 26) activity.startForegroundService(start);
            else activity.startService(start);
        } catch (RuntimeException denied) {
            synchronized (LOCK) { clearLocked(session); }
        }
        return true;
    }

    /** 0 absent/ended; 1 waiting for Android consent or startup; 2 actively sharing. */
    public static int state(long session) {
        synchronized (LOCK) {
            if (session <= 0 || session != requested) return 0;
            return running == session ? 2 : 1;
        }
    }

    public static boolean fullDisplayActive(long session) {
        synchronized (LOCK) {
            return session > 0 && session == requested && session == running && fullDisplay;
        }
    }

    public static boolean matchesControlGeometry(long session, int width, int height, int rotation) {
        synchronized (LOCK) {
            return fullDisplayActive(session) && width == captureWidth && height == captureHeight
                && rotation == captureRotation;
        }
    }

    /** Single-consumer latest JPEG; null means none is available. Nothing is written to storage. */
    public static byte[] takeFrame(Context context, long session) {
        if (!unlocked(context)) {
            stop(context, session);
            return null;
        }
        synchronized (LOCK) {
            if (session <= 0 || session != running || session != requested) return null;
            byte[] out = SystemClock.elapsedRealtime() - latestAt <= 1000 ? latest : null;
            latest = null;
            return out;
        }
    }

    /** Revoke before returning. Service shutdown on the UI looper is best-effort cleanup. */
    public static void stop(Context context, long session) {
        final boolean wasRunning;
        synchronized (LOCK) {
            if (session <= 0 || session != requested) return;
            wasRunning = session == running;
            clearLocked(session);
        }
        if (wasRunning) {
            Context application = context.getApplicationContext();
            MAIN.post(() -> {
                synchronized (LOCK) {
                    if (running == session)
                        application.stopService(new Intent(application, NearlineProjection.class));
                }
            });
        }
    }

    private static boolean unlocked(Context context) {
        KeyguardManager keyguard = context.getSystemService(KeyguardManager.class);
        PowerManager power = context.getSystemService(PowerManager.class);
        return keyguard != null && power != null && power.isInteractive() &&
            !keyguard.isKeyguardLocked() && !keyguard.isDeviceLocked();
    }

    private static void clearLocked(long session) {
        if (session == requested) {
            requested = 0;
            pendingCode = 0;
            fullDisplay = false;
            captureWidth = captureHeight = captureRotation = 0;
            latest = null;
            latestAt = 0;
        }
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null) {
            finish();
            return START_NOT_STICKY;
        }
        long session = intent.getLongExtra(SESSION, 0);
        if (STOP.equals(intent.getAction())) {
            if (session == localSession) finish();
            return START_NOT_STICKY;
        }
        if (!START.equals(intent.getAction()) || session <= 0 || localSession != 0) return START_NOT_STICKY;
        localSession = session;
        try {
            // Always promote after startForegroundService, even when the session
            // was revoked between Activity result delivery and this callback.
            Notification notice = notice(session);
            if (Build.VERSION.SDK_INT >= 29)
                startForeground(NOTICE, notice, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
            else startForeground(NOTICE, notice);
            synchronized (LOCK) {
                if (requested != session || !unlocked(this)) {
                    finish();
                    return START_NOT_STICKY;
                }
            }
            Intent consent = Build.VERSION.SDK_INT >= 33
                ? intent.getParcelableExtra(CONSENT, Intent.class) : intent.getParcelableExtra(CONSENT);
            if (consent == null) throw new IllegalStateException("No screen sharing consent");
            MediaProjectionManager manager = getSystemService(MediaProjectionManager.class);
            if (manager == null) throw new IllegalStateException("Screen sharing unavailable");
            projection = manager.getMediaProjection(Activity.RESULT_OK, consent);
            if (projection == null) throw new IllegalStateException("Screen sharing unavailable");
            projection.registerCallback(projectionCallback, MAIN);
            if (Build.VERSION.SDK_INT >= 33)
                registerReceiver(screenOff, new IntentFilter(Intent.ACTION_SCREEN_OFF), Context.RECEIVER_NOT_EXPORTED);
            else registerReceiver(screenOff, new IntentFilter(Intent.ACTION_SCREEN_OFF));
            receiverRegistered = true;
            DisplayMetrics metrics = new DisplayMetrics();
            WindowManager windows = getSystemService(WindowManager.class);
            if (windows == null) throw new IllegalStateException("Display unavailable");
            windows.getDefaultDisplay().getRealMetrics(metrics);
            synchronized (LOCK) {
                if (requested == session) {
                    captureWidth = metrics.widthPixels;
                    captureHeight = metrics.heightPixels;
                    captureRotation = windows.getDefaultDisplay().getRotation();
                }
            }
            float scale = Math.min(1f, (float) LONG_EDGE / Math.max(metrics.widthPixels, metrics.heightPixels));
            int width = Math.max(2, Math.round(metrics.widthPixels * scale));
            int height = Math.max(2, Math.round(metrics.heightPixels * scale));
            captureThread = new HandlerThread("NearlineProjection");
            captureThread.start();
            reader = ImageReader.newInstance(width, height, PixelFormat.RGBA_8888, 2);
            reader.setOnImageAvailableListener(r -> capture(r, session), new Handler(captureThread.getLooper()));
            // The one-time consent token creates exactly one virtual display.
            display = projection.createVirtualDisplay("NearlineScreen", width, height, metrics.densityDpi,
                DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, reader.getSurface(), null, MAIN);
            if (display == null) throw new IllegalStateException("Virtual display unavailable");
            synchronized (LOCK) {
                if (requested == session) running = session;
                else finish();
            }
        } catch (RuntimeException denied) {
            finish();
        }
        return START_NOT_STICKY;
    }

    private Notification notice(long session) {
        Notification.Builder builder;
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationManager manager = getSystemService(NotificationManager.class);
            NotificationChannel channel =
                new NotificationChannel(CHANNEL, "Screen sharing", NotificationManager.IMPORTANCE_LOW);
            channel.setShowBadge(false);
            manager.createNotificationChannel(channel);
            builder = new Notification.Builder(this, CHANNEL);
        } else builder = new Notification.Builder(this);
        Intent stop = new Intent(this, NearlineProjection.class).setAction(STOP).putExtra(SESSION, session);
        PendingIntent stopAction = PendingIntent.getService(this, NOTICE, stop,
            PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        return builder.setSmallIcon(android.R.drawable.ic_menu_view)
            .setContentTitle("Nearline screen sharing is active")
            .setContentText("Tap Stop sharing to end the session")
            .setOnlyAlertOnce(true).setOngoing(true)
            .addAction(new Notification.Action.Builder(null, "Stop sharing", stopAction).build())
            .build();
    }

    private void capture(ImageReader source, long session) {
        try (Image image = source.acquireLatestImage()) {
            if (image == null) return;
            long now = SystemClock.elapsedRealtime();
            if (now - lastFrameMs < FRAME_PERIOD_MS) return;
            if (!unlocked(this)) { MAIN.post(this::finish); return; }
            synchronized (LOCK) {
                if (session != requested || session != running) return;
            }
            lastFrameMs = now;
            Image.Plane plane = image.getPlanes()[0];
            int width = image.getWidth();
            int height = image.getHeight();
            int paddedWidth = plane.getRowStride() / 4;
            if (plane.getPixelStride() != 4 || width <= 0 || height <= 0 ||
                    paddedWidth < width || paddedWidth > LONG_EDGE + 256) return;
            // The final ImageReader row can omit its stride padding. Copy
            // only actual pixels per row rather than reading a padded Bitmap.
            java.nio.ByteBuffer buffer = plane.getBuffer().duplicate();
            int origin = buffer.position();
            int stride = plane.getRowStride();
            int rowBytes = width * 4;
            if ((long) origin + (long) (height - 1) * stride + rowBytes > buffer.limit()) return;
            if (stride != rowBytes) {
                java.nio.ByteBuffer packed = java.nio.ByteBuffer.allocate(rowBytes * height);
                for (int y = 0; y < height; ++y) {
                    int row = origin + y * stride;
                    buffer.limit(row + rowBytes);
                    buffer.position(row);
                    packed.put(buffer);
                }
                packed.flip();
                buffer = packed;
            }
            Bitmap bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888);
            try {
                bitmap.copyPixelsFromBuffer(buffer);
                ByteArrayOutputStream encoded = new ByteArrayOutputStream(32 * 1024);
                if (bitmap.compress(Bitmap.CompressFormat.JPEG, 62, encoded) && encoded.size() <= MAX_JPEG) {
                    synchronized (LOCK) {
                        if (session == requested && session == running) {
                            latest = encoded.toByteArray();
                            latestAt = now;
                        }
                    }
                }
            } finally {
                bitmap.recycle();
            }
        } catch (RuntimeException ignored) {
            // Surfaces can disappear while Android is ending projection.
        }
    }

    private void finish() {
        synchronized (LOCK) { clearLocked(localSession); }
        stopSelf();
    }

    @Override public void onDestroy() {
        synchronized (LOCK) {
            clearLocked(localSession);
            if (running == localSession) running = 0;
        }
        if (receiverRegistered) unregisterReceiver(screenOff);
        if (display != null) display.release();
        if (captureThread != null) {
            // Close the reader on the capture thread, after any held image.
            new Handler(captureThread.getLooper()).post(() -> {
                if (reader != null) reader.close();
                captureThread.quitSafely();
            });
        }
        if (projection != null) {
            projection.unregisterCallback(projectionCallback);
            projection.stop();
        }
        stopForeground(true);
        super.onDestroy();
    }
}
