package com.saeed.nearlinechat;

import android.Manifest;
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
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioPlaybackCaptureConfiguration;
import android.media.AudioRecord;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import java.util.ArrayDeque;

/** Playback only; never falls back to microphone input. No network or disk access. */
public final class NearlinePlaybackCapture extends Service {
    private static final String CHANNEL = "nearline.playback.capture";
    private static final String START = "com.saeed.nearlinechat.playback.START";
    private static final String STOP = "com.saeed.nearlinechat.playback.STOP";
    private static final String SESSION = "session";
    private static final String CONSENT = "consent";
    private static final int NOTICE = 7323;
    private static final int REQUEST_FIRST = 0x7000;
    private static final int REQUEST_LAST = 0x77ff;
    private static final int RATE = 48000;
    private static final int FRAME_BYTES = 3840; // 20 ms, signed 16-bit stereo LE.
    private static final int FRAME_LIMIT = 4;
    private static final long APPROVAL_TIMEOUT_MS = 60_000L;
    private static final long PIPELINE_LIMIT_MS = 30 * 60_000L;
    private static final long FRAME_MAX_AGE_MS = 120L;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final Object LOCK = new Object();
    private static final ArrayDeque<Frame> FRAMES = new ArrayDeque<>(FRAME_LIMIT);
    private static long requested, running, highestSession;
    private static int pendingCode;
    private static int nextCode = REQUEST_FIRST;
    private MediaProjection projection;
    private long localSession;
    private boolean registered;
    private boolean closing;

    private static final class Frame {
        final byte[] bytes;
        final long created = SystemClock.elapsedRealtime();
        Frame(byte[] bytes) { this.bytes = bytes; }
    }

    private final BroadcastReceiver screenOff = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (Intent.ACTION_SCREEN_OFF.equals(intent.getAction())) finish();
        }
    };
    private final MediaProjection.Callback revoked = new MediaProjection.Callback() {
        @Override public void onStop() { finish(); }
    };

    /** Main thread only, directly following approval on the target device. */
    public static boolean request(Activity activity, long session) {
        if (Build.VERSION.SDK_INT < 29 || Looper.myLooper() != Looper.getMainLooper()
                || session <= 0 || activity.isFinishing() || !activity.hasWindowFocus()
                || !unlocked(activity) || activity.checkSelfPermission(Manifest.permission.RECORD_AUDIO)
                    != PackageManager.PERMISSION_GRANTED) return false;
        MediaProjectionManager manager = activity.getSystemService(MediaProjectionManager.class);
        NotificationManager notices = activity.getSystemService(NotificationManager.class);
        if (manager == null || notices == null || !notices.areNotificationsEnabled()) return false;
        NotificationChannel channel = notices.getNotificationChannel(CHANNEL);
        if (channel != null && channel.getImportance() == NotificationManager.IMPORTANCE_NONE) return false;
        final int code;
        synchronized (LOCK) {
            if (requested != 0 || running != 0 || session <= highestSession || nextCode > REQUEST_LAST) return false;
            requested = highestSession = session;
            pendingCode = code = nextCode++;
        }
        try {
            activity.startActivityForResult(manager.createScreenCaptureIntent(), code);
            MAIN.postDelayed(() -> {
                synchronized (LOCK) {
                    if (requested == session && running != session) clearLocked(session);
                }
            }, APPROVAL_TIMEOUT_MS);
            return true;
        } catch (RuntimeException unavailable) {
            synchronized (LOCK) { clearLocked(session); }
            return false;
        }
    }

    /** Dispatch before other result handlers; false means this helper did not own the result. */
    public static boolean handleResult(Activity activity, int code, int result, Intent consent) {
        if (code < REQUEST_FIRST || code > REQUEST_LAST) return false;
        final long session;
        synchronized (LOCK) {
            if (pendingCode != code) return true;
            session = requested;
            pendingCode = 0;
            if (result != Activity.RESULT_OK || consent == null || !unlocked(activity)) {
                clearLocked(session);
                return true;
            }
        }
        try {
            Intent service = new Intent(activity, NearlinePlaybackCapture.class).setAction(START)
                .putExtra(SESSION, session).putExtra(CONSENT, consent);
            activity.startForegroundService(service);
        } catch (RuntimeException unavailable) {
            synchronized (LOCK) { clearLocked(session); }
        }
        return true;
    }

    /** 0 absent/ended; 1 pending; 2 capturing playback. */
    public static int state(long session) {
        synchronized (LOCK) {
            if (session <= 0 || session != requested) return 0;
            return running == session ? 2 : 1;
        }
    }

    /** Pull one current complete PCM frame. Old or undeliverable audio is discarded. */
    public static byte[] read(Context context, long session) {
        if (!unlocked(context)) {
            stop(context, session);
            return null;
        }
        synchronized (LOCK) {
            if (session <= 0 || session != requested || session != running) return null;
            while (!FRAMES.isEmpty()) {
                Frame frame = FRAMES.removeFirst();
                if (SystemClock.elapsedRealtime() - frame.created <= FRAME_MAX_AGE_MS) return frame.bytes;
            }
            return null;
        }
    }

    public static void stop(Context context, long session) {
        synchronized (LOCK) {
            if (session <= 0 || session != requested) return;
            final boolean started = session == running;
            clearLocked(session);
            if (!started) return;
        }
        MAIN.post(() -> {
            synchronized (LOCK) {
                if (running == session)
                    context.getApplicationContext().stopService(new Intent(context, NearlinePlaybackCapture.class));
            }
        });
    }

    private static void clearLocked(long session) {
        if (session == requested) {
            requested = 0;
            pendingCode = 0;
            FRAMES.clear();
        }
    }

    private static boolean unlocked(Context context) {
        KeyguardManager keyguard = context.getSystemService(KeyguardManager.class);
        PowerManager power = context.getSystemService(PowerManager.class);
        return keyguard != null && power != null && power.isInteractive() &&
            !keyguard.isKeyguardLocked() && !keyguard.isDeviceLocked();
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null) { stopSelf(); return START_NOT_STICKY; }
        long session = intent.getLongExtra(SESSION, 0);
        if (STOP.equals(intent.getAction())) {
            if (session == localSession) finish();
            return START_NOT_STICKY;
        }
        synchronized (LOCK) {
            if (localSession != 0) return START_NOT_STICKY;
            if (!START.equals(intent.getAction()) || session <= 0 || requested != session
                    || !unlocked(this) || Build.VERSION.SDK_INT < 29) {
                clearLocked(session);
                stopSelf(startId);
                return START_NOT_STICKY;
            }
            localSession = session;
        }
        AudioRecord recorder = null;
        try {
            startForeground(NOTICE, createNotice(session), ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
            Intent consent = Build.VERSION.SDK_INT >= 33
                ? intent.getParcelableExtra(CONSENT, Intent.class) : intent.getParcelableExtra(CONSENT);
            MediaProjectionManager manager = getSystemService(MediaProjectionManager.class);
            if (manager == null || consent == null) throw new IllegalStateException("No Android playback consent");
            projection = manager.getMediaProjection(Activity.RESULT_OK, consent);
            if (projection == null) throw new IllegalStateException("Playback capture unavailable");
            projection.registerCallback(revoked, MAIN);
            if (Build.VERSION.SDK_INT >= 33)
                registerReceiver(screenOff, new IntentFilter(Intent.ACTION_SCREEN_OFF), Context.RECEIVER_NOT_EXPORTED);
            else registerReceiver(screenOff, new IntentFilter(Intent.ACTION_SCREEN_OFF));
            registered = true;

            int min = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_STEREO, AudioFormat.ENCODING_PCM_16BIT);
            if (min <= 0 || min > 64 * 1024) throw new IllegalStateException("Unsupported PCM format");
            AudioFormat format = new AudioFormat.Builder().setSampleRate(RATE)
                .setChannelMask(AudioFormat.CHANNEL_IN_STEREO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build();
            AudioPlaybackCaptureConfiguration config = new AudioPlaybackCaptureConfiguration.Builder(projection)
                .addMatchingUsage(AudioAttributes.USAGE_MEDIA).addMatchingUsage(AudioAttributes.USAGE_GAME).build();
            recorder = new AudioRecord.Builder().setAudioFormat(format)
                .setBufferSizeInBytes(Math.max(min, FRAME_BYTES * 2))
                .setAudioPlaybackCaptureConfig(config).build();
            if (recorder.getState() != AudioRecord.STATE_INITIALIZED)
                throw new IllegalStateException("Playback capture unavailable");
            recorder.startRecording();
            if (recorder.getRecordingState() != AudioRecord.RECORDSTATE_RECORDING)
                throw new IllegalStateException("Playback capture not started");
            synchronized (LOCK) {
                if (requested != session) throw new IllegalStateException("Playback approval ended");
                running = session;
            }
            final AudioRecord activeRecorder = recorder;
            new Thread(() -> pump(activeRecorder, session), "NearlinePlayback").start();
            recorder = null; // Worker now owns the recorder and will release it.
            MAIN.postDelayed(() -> {
                if (localSession == session && !closing) finish();
            }, PIPELINE_LIMIT_MS);
        } catch (RuntimeException unavailable) {
            if (recorder != null) release(recorder);
            finish();
        }
        return START_NOT_STICKY;
    }

    private void pump(AudioRecord recorder, long session) {
        try {
            byte[] frame = new byte[FRAME_BYTES];
            int filled = 0;
            while (state(session) == 2 && unlocked(this)) {
                int count = recorder.read(frame, filled, frame.length - filled, AudioRecord.READ_NON_BLOCKING);
                if (count < 0) break;
                if (count == 0) {
                    SystemClock.sleep(4);
                    continue;
                }
                filled += count;
                if (filled == FRAME_BYTES) {
                    synchronized (LOCK) {
                        if (session != requested || session != running) break;
                        if (FRAMES.size() == FRAME_LIMIT) FRAMES.removeFirst();
                        FRAMES.addLast(new Frame(frame));
                    }
                    frame = new byte[FRAME_BYTES];
                    filled = 0;
                }
            }
        } catch (RuntimeException stopped) {
            // Audio policy changes can invalidate the audio source. Require a new consent.
        } finally {
            synchronized (LOCK) { clearLocked(session); }
            release(recorder);
            MAIN.post(() -> {
                if (localSession == session && !closing) finish();
            });
        }
    }

    private static void release(AudioRecord recorder) {
        try { recorder.stop(); } catch (RuntimeException ignored) {}
        try { recorder.release(); } catch (RuntimeException ignored) {}
    }

    private Notification createNotice(long session) {
        NotificationManager notices = getSystemService(NotificationManager.class);
        if (notices == null || !notices.areNotificationsEnabled()) throw new IllegalStateException("Playback indicator unavailable");
        NotificationChannel channel = new NotificationChannel(CHANNEL, "Playback audio sharing", NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        notices.createNotificationChannel(channel);
        if (notices.getNotificationChannel(CHANNEL).getImportance() == NotificationManager.IMPORTANCE_NONE)
            throw new IllegalStateException("Playback indicator blocked");
        Intent stop = new Intent(this, NearlinePlaybackCapture.class).setAction(STOP).putExtra(SESSION, session);
        PendingIntent button = PendingIntent.getService(this, NOTICE, stop, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(android.R.drawable.ic_media_play)
            .setContentTitle("Nearline is sharing playback audio").setContentText("This does not use your microphone.")
            .setOnlyAlertOnce(true).setOngoing(true)
            .addAction(new Notification.Action.Builder(null, "Stop audio sharing", button).build()).build();
    }

    private void finish() {
        if (closing) return;
        closing = true;
        synchronized (LOCK) {
            clearLocked(localSession);
            if (running == localSession) running = 0;
        }
        if (registered) {
            unregisterReceiver(screenOff);
            registered = false;
        }
        if (projection != null) {
            projection.unregisterCallback(revoked);
            projection.stop();
            projection = null;
        }
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
    }

    @Override public void onDestroy() {
        finish();
        super.onDestroy();
    }
}
