package com.saeed.nearlinechat;

import android.app.Activity;
import android.app.KeyguardManager;
import android.content.Intent;
import android.graphics.Color;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

/** An urgent alert can show over keyguard, but never reveals the chat itself. */
public final class NearlineCallActivity extends Activity {
    private final Handler timer = new Handler(Looper.getMainLooper());
    private String token;
    private final Runnable expire = new Runnable() {
        @Override public void run() {
            if (!NearlineNotifications.validCall(token)) finish();
            else timer.postDelayed(this, 1000);
        }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        token = getIntent().getStringExtra(NearlineNotifications.CALL_TOKEN);
        if (!NearlineNotifications.validCall(token)) { finish(); return; }
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setGravity(Gravity.CENTER);
        int spacing = Math.round(24 * getResources().getDisplayMetrics().density);
        layout.setPadding(spacing, spacing, spacing, spacing);
        layout.setBackgroundColor(Color.rgb(17, 25, 22));
        TextView title = new TextView(this);
        title.setText("Incoming Nearline call");
        title.setTextSize(25);
        title.setTextColor(Color.WHITE);
        title.setGravity(Gravity.CENTER);
        layout.addView(title);
        TextView hint = new TextView(this);
        hint.setText("Open Nearline to answer. Your chats stay hidden until you unlock.");
        hint.setTextColor(Color.rgb(196, 218, 204));
        hint.setPadding(0, spacing, 0, spacing);
        hint.setGravity(Gravity.CENTER);
        layout.addView(hint);
        Button open = new Button(this);
        open.setText("Open Nearline");
        open.setOnClickListener(v -> openApp());
        layout.addView(open);
        Button close = new Button(this);
        close.setText("Close alert");
        close.setOnClickListener(v -> finish());
        layout.addView(close);
        setContentView(layout);
        timer.post(expire);
    }

    private void openApp() {
        if (!NearlineNotifications.validCall(token)) { finish(); return; }
        final KeyguardManager keyguard = getSystemService(KeyguardManager.class);
        if (keyguard == null || !keyguard.isKeyguardLocked()) {
            routeToApp();
            return;
        }
        keyguard.requestDismissKeyguard(this, new KeyguardManager.KeyguardDismissCallback() {
            @Override public void onDismissSucceeded() { routeToApp(); }
        });
    }

    private void routeToApp() {
        if (NearlineNotifications.validCall(token)) {
            Intent open = new Intent(this, NearlineActivity.class)
                .setAction(NearlineNotifications.OPEN_CALL)
                .putExtra(NearlineNotifications.CALL_TOKEN, token)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP);
            startActivity(open);
        }
        finish();
    }

    @Override public void onDestroy() {
        timer.removeCallbacksAndMessages(null);
        super.onDestroy();
    }
}
