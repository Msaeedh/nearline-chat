package com.nearline.notificationlab;
import android.app.Activity;
import android.content.*;
import android.os.*;
import android.util.Log;

public final class ClipboardActionActivity extends Activity {
    private boolean done;
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        if (!"com.nearline.notificationlab.SHARE".equals(getIntent().getAction())) {
            finishAndRemoveTask(); return;
        }
        // The user explicitly tapped the notification. No main window or confirmation.
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            if (!done) { done = true; Log.e("NearlineActionLab", "CLIP_FOCUS_TIMEOUT"); finishAndRemoveTask(); }
        }, 5000);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (!focused || done) return;
        done = true;
        ClipboardManager manager = getSystemService(ClipboardManager.class);
        ClipDescription desc = manager.getPrimaryClipDescription();
        PersistableBundle extras = desc == null ? null : desc.getExtras();
        if (extras != null && extras.getBoolean("android.content.extra.IS_SENSITIVE", false)) {
            Log.i("NearlineActionLab", "SENSITIVE_REJECTED");
        } else {
            ClipData clip = manager.getPrimaryClip();
            if (clip != null && clip.getItemCount() == 1 && clip.getItemAt(0).getUri() != null) {
                try (java.io.InputStream in = getContentResolver().openInputStream(clip.getItemAt(0).getUri())) {
                    java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
                    byte[] buf = new byte[256]; int count;
                    while ((count = in.read(buf)) != -1) { out.write(buf, 0, count); if (out.size() > 1024) throw new java.io.IOException("fixture too large"); }
                    byte[] expected = android.util.Base64.decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aL5sAAAAASUVORK5CYII=", android.util.Base64.DEFAULT);
                    Log.i("NearlineActionLab", java.util.Arrays.equals(expected, out.toByteArray()) ? "CLIP_IMAGE_MATCH" : "CLIP_IMAGE_MISMATCH");
                } catch (Exception e) {
                    Log.e("NearlineActionLab", "CLIP_IMAGE_ERROR", e);
                }
                finishAndRemoveTask(); return;
            }
            CharSequence value = clip == null || clip.getItemCount() == 0 ? null : clip.getItemAt(0).getText();
            Log.i("NearlineActionLab", "nearline-fresh-fixture-3498".contentEquals(value == null ? "" : value)
                ? "CLIP_FRESH_MATCH" : "CLIP_FRESH_MISMATCH");
        }
        finishAndRemoveTask();
    }
}
