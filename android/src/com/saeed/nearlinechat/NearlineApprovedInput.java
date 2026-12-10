package com.saeed.nearlinechat;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.GestureDescription;
import android.app.Activity;
import android.app.KeyguardManager;
import android.content.Context;
import android.graphics.Path;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.util.DisplayMetrics;
import android.view.WindowManager;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityWindowInfo;

/**
 * Local Android input adapter for a verified, expressly approved Nearline
 * session. A local grant permits navigation between normal app windows.
 * Android 14+ is required for an OS-enforced secure-window check: a
 * per-window screenshot probe is discarded locally and never transmitted.
 */
public final class NearlineApprovedInput extends AccessibilityService {
    private static final int TAP = 1, SWIPE = 2, BACK = 3, HOME = 4, RECENTS = 5, TEXT = 6;
    private static final long PROBE_TIMEOUT_MS = 850L;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final Object LOCK = new Object();
    private static final long GRANT_MS = 5 * 60 * 1000L;
    private static volatile NearlineApprovedInput service;
    private static long token;
    private static long lockToken;
    private static long lockUntil;
    private static long until;
    private static long commandSerial;
    private static long windowEpoch;
    private static boolean queued;

    /** Read-only status, independent of Accessibility: -1 unknown, 0 unlocked, 1 locked. */
    public static int lockStatus(Context context) {
        KeyguardManager keyguard = context.getSystemService(KeyguardManager.class);
        return keyguard == null ? -1 : keyguard.isKeyguardLocked() || keyguard.isDeviceLocked() ? 1 : 0;
    }

    public static boolean enabled() { return service != null; }

    /** Only after the owner has authorized this peer and Android approved this projection. */
    public static boolean grant(Context activity, long session) {
        if (Build.VERSION.SDK_INT < 34 || Looper.myLooper() != Looper.getMainLooper() ||
                session <= 0 || service == null || !usable(activity) ||
                !geometryMatches(activity, session)) return false;
        synchronized (LOCK) {
            clearLocked();
            token = session;
            until = SystemClock.elapsedRealtime() + GRANT_MS;
        }
        MAIN.postDelayed(() -> {
            synchronized (LOCK) {
                if (token == session && SystemClock.elapsedRealtime() >= until) clearLocked();
            }
        }, GRANT_MS);
        return true;
    }

    public static boolean active(long session) {
        synchronized (LOCK) {
            return validLocked(session) && service != null && usable(service) && geometryMatches(service, session);
        }
    }

    public static boolean controlEnabled() { return Build.VERSION.SDK_INT >= 34 && service != null; }

    private static boolean normalized(double value) {
        return Double.isFinite(value) && value >= 0.0 && value < 1.0;
    }

    public static boolean tap(long session, double x, double y) {
        return normalized(x) && normalized(y) && command(session, TAP, x, y, x, y, null);
    }

    public static boolean swipe(long session, double x1, double y1, double x2, double y2) {
        return normalized(x1) && normalized(y1) && normalized(x2) && normalized(y2)
            && (Math.abs(x1 - x2) >= 0.03 || Math.abs(y1 - y2) >= 0.03)
            && command(session, SWIPE, x1, y1, x2, y2, null);
    }

    public static boolean navigate(long session, int action) {
        return action >= 0 && action <= 2 && command(session, BACK + action, 0, 0, 0, 0, null);
    }

    public static boolean typeText(long session, String text) {
        if (text == null || text.isEmpty() || text.length() > 160) return false;
        for (int i = 0; i < text.length(); ++i)
            if (Character.isISOControl(text.charAt(i))) return false;
        return command(session, TEXT, 0, 0, 0, 0, text);
    }

    public static void revoke(long session) {
        synchronized (LOCK) {
            if (session == token) clearLocked();
            if (session == lockToken) lockToken = lockUntil = 0;
        }
    }

    /** At most one active probe/input; true means scheduled, not performed. */
    private static boolean command(long session, int action, double ax, double ay, double bx, double by,
                                   String text) {
        final long serial;
        synchronized (LOCK) {
            if (Build.VERSION.SDK_INT < 34 || queued || !validLocked(session) || service == null) return false;
            queued = true;
            serial = ++commandSerial;
        }
        final boolean posted = MAIN.post(() -> {
            synchronized (LOCK) {
                if (token != session || commandSerial != serial || !queued) return;
                NearlineApprovedInput target = service;
                if (target == null || !target.commandValid(session, serial)) {
                    clearLocked();
                    return;
                }
                try {
                    target.probeThenApply(session, serial, action, ax, ay, bx, by, text);
                } catch (RuntimeException transition) {
                    queued = false;
                }
            }
        });
        if (posted) MAIN.postDelayed(() -> {
            synchronized (LOCK) {
                if (token == session && commandSerial == serial) queued = false;
            }
        }, PROBE_TIMEOUT_MS);
        else synchronized (LOCK) {
            if (token == session && commandSerial == serial) queued = false;
        }
        return posted;
    }

    /** Only the local approval UI calls this after accepting a separate Lock request. */
    public static boolean grantRemoteLock(Activity activity, long session) {
        if (Looper.myLooper() != Looper.getMainLooper() || Build.VERSION.SDK_INT < 28 ||
                session <= 0 || service == null || !activity.hasWindowFocus() || !usable(activity)) return false;
        synchronized (LOCK) {
            lockToken = session;
            lockUntil = SystemClock.elapsedRealtime() + 30_000L;
        }
        return true;
    }

    /** One-shot Lock for that verified session: true means scheduled, not confirmed. */
    public static boolean requestRemoteLock(long session) {
        synchronized (LOCK) {
            if (session <= 0 || lockToken != session || lockUntil <= SystemClock.elapsedRealtime()
                    || service == null) return false;
        }
        return MAIN.post(() -> {
            NearlineApprovedInput target = service;
            synchronized (LOCK) {
                if (lockToken != session || lockUntil <= SystemClock.elapsedRealtime()
                        || target == null || !usable(target)) return;
                lockToken = lockUntil = 0;
                clearLocked();
            }
            // Stop the capture first. Confirm the result separately via lockStatus.
            NearlineProjection.stop(target, session);
            target.performGlobalAction(GLOBAL_ACTION_LOCK_SCREEN);
        });
    }

    private static boolean geometryMatches(Context context, long session) {
        WindowManager manager = context.getSystemService(WindowManager.class);
        if (manager == null) return false;
        DisplayMetrics display = new DisplayMetrics();
        manager.getDefaultDisplay().getRealMetrics(display);
        return NearlineProjection.matchesControlGeometry(session, display.widthPixels,
            display.heightPixels, manager.getDefaultDisplay().getRotation());
    }

    private static boolean usable(Context context) {
        PowerManager manager = context.getSystemService(PowerManager.class);
        return manager != null && manager.isInteractive() && lockStatus(context) == 0;
    }

    private static boolean validLocked(long session) {
        return session > 0 && session == token && SystemClock.elapsedRealtime() < until &&
            NearlineProjection.fullDisplayActive(session);
    }

    private static void clearLocked() {
        token = until = 0;
        queued = false;
        ++commandSerial;
    }

    private boolean commandValid(long session, long serial) {
        return queued && service == this && commandSerial == serial && validLocked(session) &&
            usable(this) && geometryMatches(this, session);
    }

    @SuppressWarnings("deprecation") // Explicitly recycle for pre-API-33 devices.
    private void probeThenApply(long session, long serial, int action, double ax, double ay,
                                double bx, double by, String text) {
        final long initialEpoch = windowEpoch;
        final int windowId;
        final String packageName;
        AccessibilityNodeInfo root = getRootInActiveWindow();
        if (root == null) { queued = false; return; }
        try {
            if (!eligible(root)) { queued = false; return; }
            windowId = root.getWindowId();
            packageName = root.getPackageName().toString();
        } finally { root.recycle(); }
        // Android refuses this call on FLAG_SECURE windows. The buffer is used
        // only as the OS decision, immediately closed, and never shared/stored.
        takeScreenshotOfWindow(windowId, this::postProbeCallback, new TakeScreenshotCallback() {
            @Override public void onSuccess(ScreenshotResult result) {
                result.getHardwareBuffer().close();
                synchronized (LOCK) {
                    if (!commandValid(session, serial) || windowEpoch != initialEpoch) {
                        if (commandSerial == serial) queued = false;
                        return;
                    }
                    try {
                        apply(action, windowId, packageName, ax, ay, bx, by, text);
                    } catch (RuntimeException ignored) {
                        // Never re-run input on another window after a race.
                    } finally {
                        queued = false;
                    }
                }
            }
            @Override public void onFailure(int reason) {
                synchronized (LOCK) {
                    if (commandSerial == serial) queued = false;
                }
            }
        });
    }

    private void postProbeCallback(Runnable callback) { MAIN.post(callback); }

    @SuppressWarnings("deprecation")
    private boolean eligible(AccessibilityNodeInfo root) {
        if (root.getPackageName() == null || root.isPassword() ||
                root.isAccessibilityDataSensitive()) return false;
        // Android's permission-management surface is a local authorization
        // boundary, not a configurable app/content list.
        String name = root.getPackageName().toString();
        if ("com.android.permissioncontroller".equals(name) ||
                "com.google.android.permissioncontroller".equals(name)) return false;
        AccessibilityWindowInfo w = root.getWindow();
        if (w == null) return false;
        try {
            if (!w.isActive() || w.getType() != AccessibilityWindowInfo.TYPE_APPLICATION ||
                    w.getDisplayId() != android.view.Display.DEFAULT_DISPLAY) return false;
        } finally { w.recycle(); }
        AccessibilityNodeInfo focus = root.findFocus(AccessibilityNodeInfo.FOCUS_INPUT);
        if (focus == null) return true;
        try { return !focus.isPassword() && !focus.isAccessibilityDataSensitive(); }
        finally { focus.recycle(); }
    }

    @SuppressWarnings("deprecation")
    private void apply(int action, int windowId, String packageName, double ax, double ay,
                       double bx, double by, String text) {
        AccessibilityNodeInfo root = getRootInActiveWindow();
        if (root == null) return;
        try {
            if (!eligible(root) || root.getWindowId() != windowId ||
                    !packageName.contentEquals(root.getPackageName())) return;
            if (action == BACK || action == HOME || action == RECENTS) {
                performGlobalAction(action == BACK ? GLOBAL_ACTION_BACK :
                    action == HOME ? GLOBAL_ACTION_HOME : GLOBAL_ACTION_RECENTS);
                return;
            }
            if (action == TEXT) { insertText(root, text); return; }
            WindowManager manager = getSystemService(WindowManager.class);
            if (manager == null) return;
            DisplayMetrics display = new DisplayMetrics();
            manager.getDefaultDisplay().getRealMetrics(display);
            final int x1 = (int) (ax * display.widthPixels), y1 = (int) (ay * display.heightPixels);
            final int x2 = (int) (bx * display.widthPixels), y2 = (int) (by * display.heightPixels);
            Rect safe = new Rect();
            root.getBoundsInScreen(safe);
            int edge = Math.max(12, Math.round(24 * display.density));
            if (!safe.intersect(edge, edge, display.widthPixels - edge, display.heightPixels - edge) ||
                    !safe.contains(x1, y1) || !safe.contains(x2, y2)) return;
            Rect pathBounds = new Rect(Math.min(x1, x2), Math.min(y1, y2),
                                        Math.max(x1, x2) + 1, Math.max(y1, y2) + 1);
            boolean foundRoot = false, obstructed = false;
            for (AccessibilityWindowInfo window : getWindows()) {
                try {
                    if (window.getId() == windowId) foundRoot = true;
                    else if (!foundRoot || window.isActive() || window.isFocused()) {
                        Rect other = new Rect();
                        window.getBoundsInScreen(other);
                        if (Rect.intersects(pathBounds, other)) obstructed = true;
                    }
                } finally { window.recycle(); }
            }
            if (!foundRoot || obstructed) return;
            Path path = new Path();
            path.moveTo(x1, y1);
            if (action == SWIPE) path.lineTo(x2, y2);
            dispatchGesture(new GestureDescription.Builder()
                .addStroke(new GestureDescription.StrokeDescription(path, 0, action == TAP ? 35 : 180))
                .build(), null, MAIN);
        } finally { root.recycle(); }
    }

    @SuppressWarnings("deprecation")
    private void insertText(AccessibilityNodeInfo root, String text) {
        AccessibilityNodeInfo field = root.findFocus(AccessibilityNodeInfo.FOCUS_INPUT);
        if (field == null) return;
        try {
            if (field.getWindowId() != root.getWindowId() || !field.isEditable() ||
                    !field.isEnabled() || !field.isVisibleToUser() || field.isPassword() ||
                    field.isAccessibilityDataSensitive()) return;
            CharSequence existing = field.isShowingHintText() ? "" : field.getText();
            String old = existing == null ? "" : existing.toString();
            if (old.length() + text.length() > 4096) return;
            int first = old.isEmpty() ? 0 : field.getTextSelectionStart();
            int last = old.isEmpty() ? 0 : field.getTextSelectionEnd();
            if (first < 0 || last < 0 || first > old.length() || last > old.length()) return;
            int lo = Math.min(first, last), hi = Math.max(first, last);
            Bundle value = new Bundle();
            value.putCharSequence(AccessibilityNodeInfo.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE,
                                   old.substring(0, lo) + text + old.substring(hi));
            if (field.performAction(AccessibilityNodeInfo.ACTION_SET_TEXT, value)) {
                Bundle cursor = new Bundle();
                cursor.putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_START_INT, lo + text.length());
                cursor.putInt(AccessibilityNodeInfo.ACTION_ARGUMENT_SELECTION_END_INT, lo + text.length());
                field.performAction(AccessibilityNodeInfo.ACTION_SET_SELECTION, cursor);
            }
        } finally { field.recycle(); }
    }

    @Override public void onServiceConnected() { service = this; }
    @Override public void onAccessibilityEvent(AccessibilityEvent event) {
        synchronized (LOCK) {
            ++windowEpoch;
            if (lockStatus(this) != 0) {
                lockToken = lockUntil = 0;
                clearLocked();
            }
        }
    }
    @Override public void onInterrupt() {
        synchronized (LOCK) {
            lockToken = lockUntil = 0;
            clearLocked();
        }
    }
    @Override public void onDestroy() {
        synchronized (LOCK) {
            if (service == this) service = null;
            lockToken = lockUntil = 0;
            clearLocked();
        }
        super.onDestroy();
    }
}
