package com.saeed.nearlinechat;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.provider.Settings;
import android.content.Intent;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import java.util.concurrent.atomic.AtomicReference;
import org.qtproject.qt.android.bindings.QtActivity;

public final class NearlineActivity extends QtActivity {
    private static final AtomicReference<String> pendingInvite = new AtomicReference<>();
    private static volatile Context application;
    private static volatile boolean nearbyMulticastRequested;
    private WifiManager.MulticastLock nearbyMulticastLock;
    private static final int MICROPHONE_REQUEST_CODE = 0x4E73;
    private static final String MICROPHONE_PREFS = "nearline-permissions";
    private static final String MICROPHONE_ASKED = "microphone-asked";
    private long microphoneRequest;
    private static native void microphonePermissionResult(long request, int result);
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
        NearlineNotifications.acceptCallLaunch(getIntent());
        super.onCreate(state);
    }

    @Override
    public void onResume() {
        super.onResume();
        resumed.set(this);
        updateNearbyMulticast();
    }

    // Only keep the Wi-Fi multicast receive filter open while this Activity
    // is visible and the user has Nearby enabled; normal unicast is unchanged.
    public static void setNearbyMulticastEnabled(boolean enabled) {
        nearbyMulticastRequested = enabled;
        final NearlineActivity activity = resumed.get();
        if (activity != null) activity.runOnUiThread(activity::updateNearbyMulticast);
    }

    private void updateNearbyMulticast() {
        if (!nearbyMulticastRequested || resumed.get() != this || isFinishing()) {
            releaseNearbyMulticast();
            return;
        }
        try {
            if (nearbyMulticastLock == null) {
                final WifiManager wifi = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
                if (wifi == null) return;
                nearbyMulticastLock = wifi.createMulticastLock("nearline:nearby");
                nearbyMulticastLock.setReferenceCounted(false);
            }
            if (!nearbyMulticastLock.isHeld()) nearbyMulticastLock.acquire();
        } catch (RuntimeException ignored) {
            // Wi-Fi multicast is best effort; IPv4 broadcast and direct
            // discovery remain available if the OS does not grant this lock.
        }
    }

    private void releaseNearbyMulticast() {
        if (nearbyMulticastLock == null) return;
        try {
            if (nearbyMulticastLock.isHeld()) nearbyMulticastLock.release();
        } catch (RuntimeException ignored) {
            // The OS may already have released a dying Activity's lock.
        } finally {
            nearbyMulticastLock = null;
        }
    }

    @Override
    public void onPause() {
        resumed.compareAndSet(this, null);
        releaseNearbyMulticast();
        super.onPause();
    }

    @Override
    public void onDestroy() {
        resumed.compareAndSet(this, null);
        releaseNearbyMulticast();
        if (microphoneRequest != 0) {
            final long request = microphoneRequest;
            microphoneRequest = 0;
            microphonePermissionResult(request, 3);
        }
        if (isFinishing()) {
            NearlineHostService.stop(application);
            NearlineDeliveryService.stop(application);
            NearlineNotifications.clearCalls(application);
        }
        super.onDestroy();
    }

    @Override
    public void onNewIntent(Intent intent) {
        stageInvite(intent);
        NearlineNotifications.acceptCallLaunch(intent);
        super.onNewIntent(intent);
    }

    public static String takeOpenedCallRoom() {
        return NearlineNotifications.takeOpenedCallRoom();
    }

    public static String takePendingInvite() {
        return pendingInvite.getAndSet(null);
    }

    public static void finishNearline() {
        // C++ has stopped its networking and both foreground services. Remove
        // the Activity task, without killing the process or clearing settings.
        final NearlineActivity activity = resumed.get();
        if (activity != null) {
            activity.runOnUiThread(() -> {
                if (!activity.isFinishing()) activity.finishAndRemoveTask();
            });
        }
    }

    // Called by Qt over JNI. Promote only from the visible Activity.
    public static boolean startHostingForeground() {
        NearlineActivity activity = resumed.get();
        return activity != null && !activity.isFinishing()
            && NearlineHostService.start(activity);
    }

    public static void stopHostingForeground() {
        NearlineHostService.stop(application);
    }

    // Never start from a receiver, an alert action, or a suspended Qt activity.
    public static boolean startDeliveryForeground() {
        NearlineActivity activity = resumed.get();
        return activity != null && !activity.isFinishing()
            && NearlineNotifications.canNotify(activity) && NearlineDeliveryService.start(activity);
    }

    public static void stopDeliveryForeground() {
        NearlineDeliveryService.stop(application);
    }

    public static int deliveryState() {
        return NearlineDeliveryService.state();
    }

    public static boolean fullScreenCallPermission() {
        return application != null && NearlineNotifications.canUseFullScreen(application);
    }

    public static boolean openFullScreenCallSettings() {
        NearlineActivity activity = resumed.get();
        if (Build.VERSION.SDK_INT < 34 || activity == null || activity.isFinishing()) return false;
        activity.runOnUiThread(() -> {
            try {
                Intent settings = new Intent(Settings.ACTION_MANAGE_APP_USE_FULL_SCREEN_INTENT,
                    Uri.fromParts("package", activity.getPackageName(), null));
                activity.startActivity(settings);
            } catch (RuntimeException ignored) {
                // Notification fallback works without special access.
            }
        });
        return true;
    }

    public static boolean requestNearlineMicrophone(long request) {
        NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing()) return false;
        activity.runOnUiThread(() -> activity.requestMicrophoneOnUi(request));
        return true;
    }

    private void requestMicrophoneOnUi(long request) {
        if (isFinishing() || isDestroyed() || microphoneRequest != 0) {
            microphonePermissionResult(request, 3); // unavailable
            return;
        }
        final String permission = Manifest.permission.RECORD_AUDIO;
        if (checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED) {
            microphonePermissionResult(request, 0);
            return;
        }
        final boolean asked = getSharedPreferences(MICROPHONE_PREFS, MODE_PRIVATE)
            .getBoolean(MICROPHONE_ASKED, false);
        if (asked && !shouldShowRequestPermissionRationale(permission)) {
            microphonePermissionResult(request, 2); // system settings required
            return;
        }
        microphoneRequest = request;
        try {
            requestPermissions(new String[]{permission}, MICROPHONE_REQUEST_CODE);
        } catch (RuntimeException exception) {
            microphoneRequest = 0;
            microphonePermissionResult(request, 3);
        }
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] permissions, int[] grants) {
        if (code != MICROPHONE_REQUEST_CODE) {
            super.onRequestPermissionsResult(code, permissions, grants);
            return;
        }
        final long request = microphoneRequest;
        microphoneRequest = 0;
        if (request == 0) return;
        if (grants.length == 0) {
            microphonePermissionResult(request, 3);
            return;
        }
        getSharedPreferences(MICROPHONE_PREFS, MODE_PRIVATE).edit().putBoolean(MICROPHONE_ASKED, true).apply();
        final boolean granted = checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED;
        final boolean canAskAgain = shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO);
        microphonePermissionResult(request, granted ? 0 : canAskAgain ? 1 : 2);
    }

    public static boolean openNearlinePermissionSettings() {
        NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing()) return false;
        activity.runOnUiThread(() -> {
            try {
                Intent settings = new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                    Uri.fromParts("package", activity.getPackageName(), null));
                activity.startActivity(settings);
            } catch (RuntimeException exception) {
                // Screen still explains how to open settings manually.
            }
        });
        return true;
    }

    public static boolean takeHostStopRequest() {
        return NearlineHostService.takeStopRequest();
    }
}
