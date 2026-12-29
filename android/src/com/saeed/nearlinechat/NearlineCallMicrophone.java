package com.saeed.nearlinechat;

import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.media.audiofx.AcousticEchoCanceler;
import android.os.Process;
import java.util.ArrayDeque;

/** Used only during a visible, explicitly approved phone microphone session. */
public final class NearlineCallMicrophone {
    private static final int RATE = 48000;
    private static final int PACKET = 1920;
    private static final int MAX_FRAMES = 8; // 160 ms; discard oldest on prolonged UI stalls.
    private static final byte[] EMPTY = new byte[0];
    private static Session current;
    private NearlineCallMicrophone() {}

    private static final class Session implements Runnable {
        final AudioRecord record;
        final AcousticEchoCanceler echo;
        final ArrayDeque<byte[]> frames = new ArrayDeque<>();
        final Thread worker;
        volatile boolean running = true;
        Session(AudioRecord record, AcousticEchoCanceler echo) {
            this.record = record;
            this.echo = echo;
            worker = new Thread(this, "Nearline microphone capture");
        }
        @Override public void run() {
            try {
                try { Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO); }
                catch (RuntimeException ignored) {}
                final short[] samples = new short[PACKET / 2];
                int filled = 0;
                while (running) {
                    // PCM16 short reads avoid byte-array format ambiguity.
                    final int count = record.read(samples, filled, samples.length - filled,
                        AudioRecord.READ_BLOCKING);
                    if (count < 0 || count > samples.length - filled) break;
                    if (count == 0) {
                        Thread.sleep(5); // defensive guard for a driver returning zero
                        continue;
                    }
                    filled += count;
                    if (filled != samples.length) continue;
                    final byte[] packet = new byte[PACKET];
                    for (int i = 0; i < samples.length; ++i) {
                        packet[2 * i] = (byte) samples[i];
                        packet[2 * i + 1] = (byte) (samples[i] >> 8);
                    }
                    filled = 0;
                    synchronized (frames) {
                        if (!running) break;
                        if (frames.size() == MAX_FRAMES) frames.removeFirst();
                        frames.addLast(packet);
                    }
                }
            } catch (RuntimeException | InterruptedException ignored) {
                // read() exposes interruption to the native session owner.
            } finally {
                running = false;
                synchronized (frames) { frames.clear(); }
                release(record, echo);
            }
        }
        byte[] read() {
            synchronized (frames) {
                if (!running) return null;
                final byte[] packet = frames.pollFirst();
                return packet == null ? EMPTY : packet;
            }
        }
    }

    private static void release(AudioRecord record, AcousticEchoCanceler echo) {
        if (echo != null) {
            try { echo.release(); } catch (RuntimeException ignored) {}
        }
        if (record != null) {
            try { record.stop(); } catch (RuntimeException ignored) {}
            try { record.release(); } catch (RuntimeException ignored) {}
        }
    }

    public static synchronized boolean start() {
        stop();
        // Never start a second recorder while the preceding one is stopping.
        if (current != null) return false;
        final int minimum = AudioRecord.getMinBufferSize(RATE,
            AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        if (minimum <= 0) return false;
        AudioRecord record = null;
        AcousticEchoCanceler echo = null;
        try {
            record = new AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION, RATE,
                AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, Math.max(minimum, PACKET * 8));
            if (record.getState() != AudioRecord.STATE_INITIALIZED || record.getSampleRate() != RATE) {
                release(record, null);
                return false;
            }
            if (AcousticEchoCanceler.isAvailable()) {
                try {
                    echo = AcousticEchoCanceler.create(record.getAudioSessionId());
                    if (echo != null) echo.setEnabled(true);
                } catch (RuntimeException ignored) {
                    // Recording can continue without an optional echo effect.
                }
            }
            record.startRecording();
            if (record.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) {
                final Session session = new Session(record, echo);
                current = session;
                session.worker.start();
                return true;
            }
        } catch (RuntimeException ignored) {
            // Qt can try the usual microphone path on this device instead.
        }
        current = null;
        release(record, echo);
        return false;
    }

    /** A stopping recorder must finish before the Qt fallback can open another. */
    public static synchronized boolean isStopping() {
        return current != null && !current.running && current.worker.isAlive();
    }

    /** Empty means no frame yet; null or a Java exception means capture stopped. */
    public static synchronized byte[] read(int limit) {
        // The native consumer never receives partial frames from this path.
        if (current == null || limit != PACKET) return null;
        return current.read();
    }

    public static synchronized void stop() {
        final Session session = current;
        if (session == null) return;
        session.running = false;
        synchronized (session.frames) { session.frames.clear(); }
        // Unblock a pending microphone read; the worker owns final release.
        try { session.record.stop(); } catch (RuntimeException ignored) {}
        session.worker.interrupt();
        try { session.worker.join(300); }
        catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
        if (!session.worker.isAlive()) current = null;
    }
}
