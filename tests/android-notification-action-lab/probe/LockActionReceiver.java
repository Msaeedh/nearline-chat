package com.nearline.notificationlab;
import android.content.*;
import android.util.Log;

public final class LockActionReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context context, Intent intent) {
        if (!"com.nearline.notificationlab.LOCK".equals(intent.getAction())) return;
        // Test dispatch only: no real device is locked, no data is sent.
        ClipboardManager manager = context.getSystemService(ClipboardManager.class);
        Log.i("NearlineActionLab", manager.getPrimaryClip() == null
            ? "BACKGROUND_CLIP_BLOCKED" : "BACKGROUND_CLIP_AVAILABLE");
        Log.i("NearlineActionLab", "LOCK_RECEIVER_DISPATCHED");
    }
}
