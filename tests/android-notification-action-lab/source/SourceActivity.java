package com.nearline.notificationlabsource;
import android.app.Activity;
import android.content.*;
import android.os.*;
import android.widget.TextView;
import android.util.Log;

public final class SourceActivity extends Activity {
    private boolean copied;
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setText("Other app: synthetic clipboard fixture");
        setContentView(view);
    }
    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (!focused || copied) return;
        copied = true;
        ClipData data = getIntent().getBooleanExtra("image", false)
            ? ClipData.newUri(getContentResolver(), "synthetic image", android.net.Uri.parse("content://com.nearline.notificationlabsource.image/fixture.png"))
            : ClipData.newPlainText("fixture", "nearline-fresh-fixture-3498");
        if (getIntent().getBooleanExtra("sensitive", false)) {
            PersistableBundle extras = new PersistableBundle();
            extras.putBoolean("android.content.extra.IS_SENSITIVE", true);
            data.getDescription().setExtras(extras);
        }
        getSystemService(ClipboardManager.class).setPrimaryClip(data);
        Log.i("NearlineActionLab", "SOURCE_CLIP_COPIED");
    }
}
