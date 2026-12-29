package com.saeed.nearlinechat;

import android.Manifest;
import android.content.Context;
import android.content.ClipData;
import android.app.Activity;
import java.util.concurrent.atomic.AtomicBoolean;
import org.json.JSONArray;
import android.content.pm.PackageManager;
import android.content.pm.ActivityInfo;
import android.provider.Settings;
import android.content.Intent;
import android.database.Cursor;
import android.provider.OpenableColumns;
import android.webkit.MimeTypeMap;
import android.net.Uri;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import java.util.concurrent.atomic.AtomicReference;
import org.qtproject.qt.android.bindings.QtActivity;

public final class NearlineActivity extends QtActivity {
    private static final AtomicReference<String> pendingInvite = new AtomicReference<>();
    private static volatile Context application;
    private static volatile boolean nearbyMulticastRequested;
    private static volatile boolean backgroundDeliveryWanted;
    private static final AtomicBoolean indexedStorageProbe = new AtomicBoolean();
    public static boolean consumeIndexedStorageProbe() { return indexedStorageProbe.getAndSet(false); }
    // Owned and touched on the Android main looper, not by an Activity
    // instance: the foreground delivery session also needs LAN discovery.
    private static final Handler mainHandler = new Handler(Looper.getMainLooper());
    private static WifiManager.MulticastLock nearbyMulticastLock;
    private static final int MICROPHONE_REQUEST_CODE = 0x4E73;
    private static final int CHAT_FILE_REQUEST_CODE = 0x4E74;
    private static final AtomicBoolean chatPickerOpen = new AtomicBoolean();
    private static final AtomicReference<String> chatPickerResult = new AtomicReference<>();
    private boolean ownsChatPicker;
    private static final int SAVE_FILE_REQUEST_CODE = 0x4E75;
    private static final AtomicBoolean savePickerOpen = new AtomicBoolean();
    private static final AtomicReference<String> savePickerResult = new AtomicReference<>();
    private boolean ownsSavePicker;
    private long microphoneRequest;
    private static native void microphonePermissionResult(long request, int result);
    private static final AtomicReference<NearlineActivity> resumed = new AtomicReference<>();
    private static boolean viewerLandscapeRequested; // Main looper only.
    private Integer beforeViewerOrientation;

    public static void setDeviceViewerLandscape(boolean enabled) {
        mainHandler.post(() -> {
            viewerLandscapeRequested = enabled;
            NearlineActivity active = resumed.get();
            if (active != null) active.applyViewerOrientation();
        });
    }

    private void applyViewerOrientation() {
        if (isFinishing() || isDestroyed()) return;
        if (viewerLandscapeRequested && beforeViewerOrientation == null) {
            beforeViewerOrientation = getRequestedOrientation();
            setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        } else if (!viewerLandscapeRequested && beforeViewerOrientation != null) {
            int original = beforeViewerOrientation;
            beforeViewerOrientation = null;
            setRequestedOrientation(original);
        }
    }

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
        indexedStorageProbe.set(getIntent() != null && getIntent().getBooleanExtra("nearline_indexed_storage_probe", false));
        NearlineClipboard.attach(application);
        NearlineClipboard.accept(getIntent());
        stageInvite(getIntent());
        NearlineIncomingShare.stage(application, getIntent());
        NearlineNotifications.acceptCallLaunch(getIntent());
        super.onCreate(state);
    }

    @Override
    public void onResume() {
        super.onResume();
        resumed.set(this);
        NearlineClipboard.refreshShortcut();
        applyViewerOrientation();
        maybeStartDeliveryFromVisibleActivity();
        updateNearbyMulticast();
    }

    @Override public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) maybeStartDeliveryFromVisibleActivity();
    }

    // Bit 0: a Wi-Fi/Ethernet LAN can carry IPv4 Nearby discovery.
    // Bit 1: the app can observe an active VPN. -1 means unavailable/unknown.
    public static int nearbyNetworkFlags() {
        final Context context = application;
        if (context == null) return -1;
        try {
            final ConnectivityManager cm =
                    (ConnectivityManager) context.getSystemService(Context.CONNECTIVITY_SERVICE);
            if (cm == null) return -1;
            int flags = 0;
            for (Network network : cm.getAllNetworks()) {
                final NetworkCapabilities caps = cm.getNetworkCapabilities(network);
                if (caps == null) continue;
                if (caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) {
                    flags |= 2;
                    continue;
                }
                if (!caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
                        && !caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) continue;
                final LinkProperties props = cm.getLinkProperties(network);
                if (props != null && props.getLinkAddresses().stream().anyMatch(
                        address -> address.getAddress() instanceof java.net.Inet4Address
                                && !address.getAddress().isLoopbackAddress())) flags |= 1;
            }
            return flags;
        } catch (RuntimeException unavailable) {
            return -1;
        }
    }

    public static boolean clipboardWindowFocused() {
        final NearlineActivity foreground = resumed.get();
        return foreground != null && foreground.hasWindowFocus();
    }

    public static boolean clipboardTextEligible() {
        final NearlineActivity foreground = resumed.get();
        if (foreground == null || !foreground.hasWindowFocus()) return false;
        try {
            android.content.ClipboardManager clipboard = (android.content.ClipboardManager)
                    foreground.getSystemService(Context.CLIPBOARD_SERVICE);
            if (clipboard == null) return false;
            android.content.ClipDescription description = clipboard.getPrimaryClipDescription();
            return description != null && description.hasMimeType("text/*")
                && (description.getExtras() == null
                    || !description.getExtras().getBoolean("android.content.extra.IS_SENSITIVE", false));
        } catch (RuntimeException denied) { return false; }
    }

    public static String clipboardImageUri() {
        final NearlineActivity foreground = resumed.get();
        if (foreground == null || !foreground.hasWindowFocus()) return "";
        try {
            android.content.ClipboardManager clipboard = (android.content.ClipboardManager)
                    foreground.getSystemService(Context.CLIPBOARD_SERVICE);
            if (clipboard == null) return "";
            android.content.ClipDescription description = clipboard.getPrimaryClipDescription();
            if (description == null) return "";
            final boolean declaresImage = description.hasMimeType("image/*");
            ClipData clip = clipboard.getPrimaryClip();
            if (clip == null || clip.getItemCount() == 0) return declaresImage ? "unreadable" : "";
            for (int i = 0; i < clip.getItemCount(); ++i) {
                Uri uri = clip.getItemAt(i).getUri();
                if (uri == null || !"content".equals(uri.getScheme())) continue;
                // Some screenshot providers describe clipboard clips as text/uri-list.
                if (declaresImage) return uri.toString();
                String contentType = foreground.getContentResolver().getType(uri);
                if (contentType != null && contentType.startsWith("image/"))
                    return uri.toString();
            }
            return declaresImage ? "unreadable" : "";
        } catch (RuntimeException denied) {
            return "unreadable";
        }
    }

    public static byte[] readClipboardImage(String value) {
        final NearlineActivity foreground = resumed.get();
        if (foreground == null || !foreground.hasWindowFocus()
                || value == null || !value.equals(clipboardImageUri())) return null;
        final int limit = 20 * 1024 * 1024;
        try (java.io.InputStream input = foreground.getContentResolver().openInputStream(Uri.parse(value));
             java.io.ByteArrayOutputStream output = new java.io.ByteArrayOutputStream()) {
            if (input == null) return null;
            byte[] chunk = new byte[64 * 1024];
            for (int n; (n = input.read(chunk)) != -1;) {
                if (n == 0 || n > limit - output.size()) return null;
                output.write(chunk, 0, n);
            }
            return output.toByteArray();
        } catch (java.io.IOException | RuntimeException denied) {
            return null;
        }
    }

    public static void setNearbyMulticastEnabled(boolean enabled) {
        nearbyMulticastRequested = enabled;
        updateNearbyMulticastSoon();
    }

    static void updateNearbyMulticastSoon() {
        mainHandler.post(NearlineActivity::updateNearbyMulticast);
    }

    private static void updateNearbyMulticast() {
        final NearlineActivity foreground = resumed.get();
        final Context context = application;
        if (!nearbyMulticastRequested || context == null
                || ((foreground == null || foreground.isFinishing()) && NearlineDeliveryService.state() != 2)) {
            releaseNearbyMulticast();
            return;
        }
        try {
            if (nearbyMulticastLock == null) {
                final WifiManager wifi = (WifiManager) context.getSystemService(Context.WIFI_SERVICE);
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

    private static void releaseNearbyMulticast() {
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
        updateNearbyMulticast();
        super.onPause();
    }

    @Override
    public void onDestroy() {
        resumed.compareAndSet(this, null);
        if (ownedLinkedStorage != 0) stopDeviceStorage(ownedLinkedStorage);
        if (microphoneRequest != 0) {
            final long request = microphoneRequest;
            microphoneRequest = 0;
            microphonePermissionResult(request, 3);
        }
        if (ownsChatPicker) finishChatPicker("[]");
        if (ownsSavePicker) finishSavePicker("");
        if (isFinishing()) {
            NearlineHostService.stop(application);
            stopDeliveryForeground();
            NearlineNotifications.clearCalls(application);
        }
        updateNearbyMulticast();
        super.onDestroy();
    }

    @Override
    public void onNewIntent(Intent intent) {
        NearlineClipboard.accept(intent);
        stageInvite(intent);
        NearlineIncomingShare.stage(application, intent);
        NearlineNotifications.acceptCallLaunch(intent);
        super.onNewIntent(intent);
    }

    private static final Object DEVICE_PROJECTION_REQUEST_LOCK = new Object();
    private static long pendingDeviceProjection;

    public static boolean requestDeviceScreen(long id, boolean full) {
        final NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing()) return false;
        synchronized (DEVICE_PROJECTION_REQUEST_LOCK) {
            pendingDeviceProjection = id;
        }
        activity.runOnUiThread(() -> {
            synchronized (DEVICE_PROJECTION_REQUEST_LOCK) {
                if (pendingDeviceProjection != id) return;
                pendingDeviceProjection = 0;
                NearlineProjection.request(activity, id, full);
            }
        });
        return true;
    }

    public static void openDeviceInputSettings() {
        final NearlineActivity activity = resumed.get();
        if (activity != null && !activity.isFinishing())
            activity.runOnUiThread(() -> NearlineControlApproval.enable(activity));
    }

    public static void chooseDeviceInputApp(long id) {
        final NearlineActivity activity = resumed.get();
        if (activity != null && !activity.isFinishing())
            activity.runOnUiThread(() -> NearlineControlApproval.choose(activity, id));
    }

    /** Called after saved owner authorization and system-approved projection. */
    public static boolean grantTrustedDeviceInput(long id) {
        final Context context = application;
        if (id <= 0 || context == null || !NearlineApprovedInput.controlEnabled()) return false;
        new android.os.Handler(android.os.Looper.getMainLooper()).post(() -> {
            if (NearlineProjection.state(id) == 2) NearlineApprovedInput.grant(context, id);
        });
        return true;
    }

    public static byte[] readDeviceScreen(long id) {
        return NearlineProjection.takeFrame(application, id);
    }

    public static void stopDeviceScreen(long id) {
        synchronized (DEVICE_PROJECTION_REQUEST_LOCK) {
            if (pendingDeviceProjection == id) pendingDeviceProjection = 0;
            NearlineProjection.stop(application, id);
        }
    }

    private static final int PLAYBACK_PERMISSION_REQUEST_CODE = 0x6f03;
    private static final Object PLAYBACK_REQUEST_LOCK = new Object();
    private static long pendingPlayback;

    public static boolean startPlaybackListening(long session) {
        final NearlineActivity activity = resumed.get();
        return activity != null && !activity.isFinishing() && !activity.isDestroyed()
            && NearlinePlaybackListening.start(activity, session);
    }

    public static void stopPlaybackListening(long session) {
        NearlinePlaybackListening.stop(application, session);
    }

    public static boolean requestDevicePlayback(long id) {
        final NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing() || Build.VERSION.SDK_INT < 29) return false;
        synchronized (PLAYBACK_REQUEST_LOCK) {
            if (pendingPlayback != 0) return false;
            pendingPlayback = id;
        }
        activity.runOnUiThread(() -> {
            synchronized (PLAYBACK_REQUEST_LOCK) {
                if (pendingPlayback != id) return;
                if (activity.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED) {
                    pendingPlayback = 0;
                    NearlinePlaybackCapture.request(activity, id);
                } else {
                    try {
                        activity.requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, PLAYBACK_PERMISSION_REQUEST_CODE);
                    } catch (RuntimeException error) { pendingPlayback = 0; }
                }
            }
        });
        return true;
    }

    public static boolean playbackRequestPending(long id) {
        synchronized (PLAYBACK_REQUEST_LOCK) { return pendingPlayback == id; }
    }

    public static byte[] readDevicePlayback(long id) {
        return NearlinePlaybackCapture.read(application, id);
    }

    public static void stopDevicePlayback(long id) {
        synchronized (PLAYBACK_REQUEST_LOCK) {
            if (pendingPlayback == id) pendingPlayback = 0;
            NearlinePlaybackCapture.stop(application, id);
        }
    }

    private static final Object LINKED_STORAGE_REQUEST_LOCK = new Object();
    private static long queuedLinkedStorage;
    private long ownedLinkedStorage;

    /** Only after local consent for this authenticated session; true means queued, not granted. */
    public static boolean requestDeviceStorage(long id, boolean keepDarkDisplay) {
        final NearlineActivity foreground = resumed.get();
        final Context context = application;
        if (id <= 0 || context == null) return false;
        final boolean granted = NearlineLinkedStorage.systemAllowed();
        if (!granted && (foreground == null || foreground.isFinishing() || foreground.isDestroyed())) return false;
        synchronized (LINKED_STORAGE_REQUEST_LOCK) {
            if (queuedLinkedStorage != 0) return false;
            queuedLinkedStorage = id;
        }
        new android.os.Handler(android.os.Looper.getMainLooper()).post(() -> {
            synchronized (LINKED_STORAGE_REQUEST_LOCK) {
                if (queuedLinkedStorage != id) return;
                queuedLinkedStorage = 0;
                if (granted) {
                    NearlineLinkedStorage.activateExisting(context, id, keepDarkDisplay);
                } else if (foreground != null && resumed.get() == foreground && !foreground.isDestroyed()
                        && NearlineLinkedStorage.request(foreground, id, keepDarkDisplay)) foreground.ownedLinkedStorage = id;
            }
        });
        return true;
    }

    /** 0 absent/ended; 1 queued or waiting for Settings; 2 active read/write storage session. */
    public static int deviceStorageState(long id) {
        synchronized (LINKED_STORAGE_REQUEST_LOCK) {
            if (id > 0 && queuedLinkedStorage == id) return 1;
            return NearlineLinkedStorage.state(id);
        }
    }

    public static void stopDeviceStorage(long id) {
        synchronized (LINKED_STORAGE_REQUEST_LOCK) {
            if (queuedLinkedStorage == id) queuedLinkedStorage = 0;
            NearlineLinkedStorage.revoke(id);
        }
    }

    // These can block on storage I/O; call only from dedicated I/O workers.
    private static boolean storageWorkerThread() {
        return android.os.Looper.myLooper() != android.os.Looper.getMainLooper();
    }

    public static byte[] listDeviceStorage(long id, String folder, int offset) {
        return storageWorkerThread() ? NearlineLinkedStorage.list(id, folder, offset) : null;
    }

    public static String createDeviceStorage(long id, String folder, String name, boolean directory) {
        return storageWorkerThread() ? NearlineLinkedStorage.create(id, folder, name, directory) : null;
    }

    public static int renameDeviceStorage(long id, String handle, String name) {
        return storageWorkerThread() ? NearlineLinkedStorage.rename(id, handle, name) : 0;
    }

    public static boolean deleteDeviceStorage(long id, String handle) {
        return storageWorkerThread() && NearlineLinkedStorage.delete(id, handle);
    }

    public static boolean openDeviceStorageTransfer(long id, String handle, boolean write) {
        return storageWorkerThread() && NearlineLinkedStorage.openTransfer(id, handle, write);
    }

    public static byte[] readDeviceStorageChunk(long id) {
        return storageWorkerThread() ? NearlineLinkedStorage.readChunk(id) : null;
    }

    public static boolean writeDeviceStorageChunk(long id, byte[] bytes) {
        return storageWorkerThread() && NearlineLinkedStorage.writeChunk(id, bytes);
    }

    public static boolean endDeviceStorageTransfer(long id) {
        return storageWorkerThread() && NearlineLinkedStorage.endTransfer(id);
    }

    public static boolean requestComparisonFolder(long token) {
        final NearlineActivity foreground = resumed.get();
        return foreground != null && NearlineFolderCompare.request(foreground, token);
    }

    public static byte[] takeComparisonFolder(long token) {
        return NearlineFolderCompare.take(token);
    }

    public static void cancelComparisonFolder(long token) {
        NearlineFolderCompare.cancel(token);
    }

    @Override
    public void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (NearlineFolderCompare.handleResult(this, requestCode, resultCode, data)) return;
        synchronized (LINKED_STORAGE_REQUEST_LOCK) {
            if (NearlineLinkedStorage.handleResult(this, requestCode, resultCode, data)) return;
        }
        if (NearlinePlaybackCapture.handleResult(this, requestCode, resultCode, data)) return;
        if (NearlineProjection.handleResult(this, requestCode, resultCode, data)) return;
        if (requestCode == SAVE_FILE_REQUEST_CODE) {
            if (ownsSavePicker) {
                Uri uri = resultCode == Activity.RESULT_OK && data != null ? data.getData() : null;
                finishSavePicker(uri == null ? "" : "content".equals(uri.getScheme())
                    && uri.toString().length() <= 8192 ? uri.toString() : "invalid");
            }
            return;
        }
        if (requestCode == CHAT_FILE_REQUEST_CODE) {
            if (ownsChatPicker) receiveChatFiles(resultCode, data);
            return;
        }
        if (!NearlineDownloadTree.onActivityResult(this, requestCode, resultCode, data))
            super.onActivityResult(requestCode, resultCode, data);
    }

    public static String documentName(String documentUri) {
        final Context context = application;
        final Uri uri = Uri.parse(documentUri);
        if (context == null || !"content".equals(uri.getScheme())) return "";
        try (Cursor cursor = context.getContentResolver().query(uri,
                 new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            return cursor != null && cursor.moveToFirst() && !cursor.isNull(0) ? cursor.getString(0) : "";
        } catch (RuntimeException error) {
            return "";
        }
    }

    public static boolean openSavePicker(String name) {
        final NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing() || !savePickerOpen.compareAndSet(false, true)) return false;
        savePickerResult.set(null);
        activity.runOnUiThread(() -> {
            activity.ownsSavePicker = true;
            try {
                if (activity.isFinishing() || activity.isDestroyed()) throw new IllegalStateException();
                final int dot = name.lastIndexOf('.');
                final String mime = dot < 0 ? null : MimeTypeMap.getSingleton().getMimeTypeFromExtension(
                    name.substring(dot + 1).toLowerCase(java.util.Locale.ROOT));
                activity.startActivityForResult(new Intent(Intent.ACTION_CREATE_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE)
                    .setType(mime == null ? "application/octet-stream" : mime)
                    .putExtra(Intent.EXTRA_TITLE, name)
                    .addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION), SAVE_FILE_REQUEST_CODE);
            } catch (RuntimeException error) {
                activity.finishSavePicker("invalid");
            }
        });
        return true;
    }

    private void finishSavePicker(String result) {
        ownsSavePicker = false;
        savePickerResult.set(result);
    }

    public static String takeSaveSelection() {
        String result = savePickerResult.getAndSet(null);
        if (result != null) savePickerOpen.set(false);
        return result;
    }

    public static boolean openChatFilePicker() {
        final NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing() || !chatPickerOpen.compareAndSet(false, true)) return false;
        chatPickerResult.set(null);
        activity.runOnUiThread(() -> {
            activity.ownsChatPicker = true;
            try {
                if (activity.isFinishing() || activity.isDestroyed()) throw new IllegalStateException();
                Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE)
                    .setType("*/*")
                    .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                activity.startActivityForResult(intent, CHAT_FILE_REQUEST_CODE);
            } catch (RuntimeException error) {
                activity.finishChatPicker("unavailable");
            }
        });
        return true;
    }

    private void receiveChatFiles(int resultCode, Intent data) {
        if (resultCode != Activity.RESULT_OK || data == null) {
            finishChatPicker("[]");
            return;
        }
        final ClipData clip = data.getClipData();
        final int count = clip != null ? clip.getItemCount() : 1;
        if (count > 10) {
            finishChatPicker("limit");
            return;
        }
        final JSONArray urls = new JSONArray();
        for (int i = 0; i < count; ++i) {
            Uri uri = clip != null ? clip.getItemAt(i).getUri() : data.getData();
            if (uri == null || !"content".equals(uri.getScheme()) || uri.toString().length() > 8192) {
                finishChatPicker("invalid");
                return;
            }
            urls.put(uri.toString());
        }
        finishChatPicker(urls.toString());
    }

    private void finishChatPicker(String result) {
        ownsChatPicker = false;
        chatPickerResult.set(result);
    }

    public static String takeChatFileSelection() {
        final String result = chatPickerResult.getAndSet(null);
        if (result != null) chatPickerOpen.set(false);
        return result;
    }

    public static boolean openDownloadFolderPicker() {
        return NearlineDownloadTree.open(resumed.get());
    }

    public static String takeDownloadFolderSelection() {
        return NearlineDownloadTree.takeSelection();
    }

    public static boolean hasDownloadTreeGrant(String uri) {
        return NearlineDownloadTree.hasGrant(application, uri);
    }

    public static void releaseDownloadTreeGrant(String uri) {
        NearlineDownloadTree.releaseGrant(application, uri);
    }

    public static String exportDownloadToTree(String treeUri, String appPrivateFilePath, String displayName) {
        return NearlineDownloadTree.export(application, treeUri, appPrivateFilePath, displayName);
    }

    public static String takeOpenedCallRoom() {
        return NearlineNotifications.takeOpenedCallRoom();
    }

    public static String takePendingInvite() {
        return pendingInvite.getAndSet(null);
    }

    public static boolean moveNearlineTaskToBackground() {
        final NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing()) return false;
        // A normal Back action hides the task instead of finishing the only
        // Qt Activity that owns the live messaging session.
        activity.runOnUiThread(() -> {
            if (!activity.isFinishing()) activity.moveTaskToBack(true);
        });
        return true;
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

    // Qt supplies the saved preference once the user profile is ready. Native
    // lifecycle callbacks start the notification before the screen goes dark;
    // a screen-off receiver or suspended Activity must not start a service.
    public static void prepareDeliveryForeground() {
        backgroundDeliveryWanted = true;
        mainHandler.post(NearlineActivity::maybeStartDeliveryFromVisibleActivity);
    }

    private static void maybeStartDeliveryFromVisibleActivity() {
        final NearlineActivity activity = resumed.get();
        if (!backgroundDeliveryWanted || activity == null || activity.isFinishing()
                || activity.isDestroyed() || NearlineDeliveryService.state() != 0
                || NearlineDeliveryService.stopPreferencePending(activity)
                || !NearlineNotifications.canNotify(activity)) return;
        final android.os.PowerManager power = activity.getSystemService(android.os.PowerManager.class);
        if (power == null || !power.isInteractive()) return;
        NearlineDeliveryService.start(activity);
    }

    public static void stopDeliveryForeground() {
        backgroundDeliveryWanted = false;
        NearlineDeliveryService.stop(application);
    }

    public static void requestDeliveryNotifications() {
        final NearlineActivity activity = resumed.get();
        if (activity == null || activity.isFinishing() || deliveryNotificationsAllowed()) return;
        final android.content.SharedPreferences prefs =
            activity.getSharedPreferences("nearline.notifications", MODE_PRIVATE);
        final String asked = "delivery_permission_asked";
        if (Build.VERSION.SDK_INT >= 33
                && activity.checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS)
                    != android.content.pm.PackageManager.PERMISSION_GRANTED
                && (!prefs.getBoolean(asked, false)
                    || activity.shouldShowRequestPermissionRationale(android.Manifest.permission.POST_NOTIFICATIONS))) {
            prefs.edit().putBoolean(asked, true).apply();
            NearlineNotifications.requestPermission(activity);
            return;
        }
        try {
            activity.startActivity(new Intent(android.provider.Settings.ACTION_APP_NOTIFICATION_SETTINGS)
                .putExtra(android.provider.Settings.EXTRA_APP_PACKAGE, activity.getPackageName()));
        } catch (RuntimeException ignored) {
            // OEM devices can handle this action differently.
        }
    }

    public static boolean deliveryNotificationsAllowed() {
        Context context = application;
        return context != null && NearlineNotifications.canNotify(context);
    }

    public static boolean deliveryStopPreferencePending() {
        return NearlineDeliveryService.stopPreferencePending(application);
    }

    public static void clearDeliveryStopPreference() {
        NearlineDeliveryService.clearStopPreference(application);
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
        // A previous prompt is not permanent state: Android can expire a
        // one-time grant or auto-reset permissions. Let the OS decide whether
        // to show the prompt, then distinguish a retryable denial from a
        // Settings-only denial using the actual result.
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
        if (code == PLAYBACK_PERMISSION_REQUEST_CODE) {
            synchronized (PLAYBACK_REQUEST_LOCK) {
                final long id = pendingPlayback;
                if (id == 0) return;
                if (checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                    pendingPlayback = 0;
                    return;
                }
                // Restore foreground focus after Android dismisses its permission dialog.
                new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> {
                    synchronized (PLAYBACK_REQUEST_LOCK) {
                        if (pendingPlayback != id) return;
                        pendingPlayback = 0;
                        if (!isFinishing() && !isDestroyed()) NearlinePlaybackCapture.request(this, id);
                    }
                }, 300);
            }
            return;
        }
        if (code != MICROPHONE_REQUEST_CODE) {
            super.onRequestPermissionsResult(code, permissions, grants);
            return;
        }
        final long request = microphoneRequest;
        microphoneRequest = 0;
        if (request == 0) return;
        if (permissions == null || grants == null || permissions.length != 1
                || grants.length != 1 || !Manifest.permission.RECORD_AUDIO.equals(permissions[0])) {
            microphonePermissionResult(request, 3);
            return;
        }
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
