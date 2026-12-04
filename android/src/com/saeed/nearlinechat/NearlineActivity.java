package com.saeed.nearlinechat;

import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import java.util.concurrent.atomic.AtomicReference;
import org.qtproject.qt.android.bindings.QtActivity;

public final class NearlineActivity extends QtActivity {
    private static final AtomicReference<String> pendingInvite = new AtomicReference<>();
    private static volatile Context application;
    private static final AtomicReference<NearlineActivity> resumed = new AtomicReference<>();

    // The exported Activity receives untrusted links. Only stage them for the
    // Qt settings UI; Java never performs network operations or logs data.
    private static void stageInvite(Intent intent) {
        if (intent == null || !Intent.ACTION_VIEW.equals(intent.getAction())) {
            return;
        }
        Uri uri = intent.getData();
        if (uri == null || !"nearline".equals(uri.getScheme()) || !"join".equals(uri.getHost())) {
            return;
        }
        String text = uri.toString();
        if (!text.isEmpty() && text.length() <= 1024) {
            pendingInvite.set(text);
        }
        // Avoid retaining the room key in Activity.getIntent() after staging it.
        intent.setData(null);
    }

    @Override
    public void onCreate(Bundle state) {
        application = getApplicationContext();
        stageInvite(getIntent());
        super.onCreate(state);
    }

    @Override
    public void onResume() {
        super.onResume();
        resumed.set(this);
    }

    @Override
    public void onPause() {
        resumed.compareAndSet(this, null);
        super.onPause();
    }

    @Override
    public void onDestroy() {
        resumed.compareAndSet(this, null);
        if (isFinishing()) NearlineHostService.stop(application);
        super.onDestroy();
    }

    @Override
    public void onNewIntent(Intent intent) {
        stageInvite(intent);
        super.onNewIntent(intent);
    }

    public static String takePendingInvite() {
        return pendingInvite.getAndSet(null);
    }

    // Called by Qt over JNI. This queues a foreground-service promotion only
    // from the visible Activity; notification/OS stops are polled by Qt.
    public static boolean startHostingForeground() {
        NearlineActivity activity = resumed.get();
        return activity != null && !activity.isFinishing()
            && NearlineHostService.start(activity);
    }

    public static void stopHostingForeground() {
        NearlineHostService.stop(application);
    }

    public static boolean takeHostStopRequest() {
        return NearlineHostService.takeStopRequest();
    }
}
