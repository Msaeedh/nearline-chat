package com.saeed.nearlinechat;

import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.media.audiofx.AcousticEchoCanceler;

/** Used only during a visible, explicitly approved phone microphone session. */
public final class NearlineCallMicrophone {
    private static final int RATE = 48000;
    private static final int PACKET = 1920;
    private static AudioRecord record;
    private static AcousticEchoCanceler echo;
    private NearlineCallMicrophone() {}

    public static synchronized boolean start() {
        stop();
        final int minimum = AudioRecord.getMinBufferSize(RATE,
            AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        if (minimum <= 0) return false;
        try {
            record = new AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION, RATE,
                AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, Math.max(minimum, PACKET * 4));
            if (record.getState() != AudioRecord.STATE_INITIALIZED) {
                stop();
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
            if (record.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) return true;
        } catch (RuntimeException ignored) {
            // Qt can try the usual microphone path on this device instead.
        }
        stop();
        return false;
    }

    /** Empty means no packet yet; null or a Java exception means capture stopped. */
    public static synchronized byte[] read(int limit) {
        if (record == null || limit <= 0 || limit > PACKET) return null;
        final byte[] bytes = new byte[limit];
        try {
            final int size = record.read(bytes, 0, bytes.length, AudioRecord.READ_NON_BLOCKING);
            if (size < 0) return null;
            return size == bytes.length ? bytes : java.util.Arrays.copyOf(bytes, size);
        } catch (RuntimeException ignored) {
            return null;
        }
    }

    public static synchronized void stop() {
        if (echo != null) {
            try { echo.release(); } catch (RuntimeException ignored) {}
            echo = null;
        }
        if (record != null) {
            try { record.stop(); } catch (RuntimeException ignored) {}
            try { record.release(); } catch (RuntimeException ignored) {}
            record = null;
        }
    }
}
