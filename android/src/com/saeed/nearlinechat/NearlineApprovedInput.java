package com.saeed.nearlinechat;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.GestureDescription;
import android.app.Activity;
import android.app.KeyguardManager;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.graphics.Path;
import android.graphics.Rect;
import android.os.Build;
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
 * session. Never call grant from network code. No text injection or arbitrary
 * key/action execution. Only a locally selected non-system app can get input.
 */
public final class NearlineApprovedInput extends AccessibilityService {
    public static final int TAP = 1, SWIPE = 2, BACK = 3, HOME = 4;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final Object LOCK = new Object();
    private static final long GRANT_MS = 5 * 60 * 1000L;
    private static volatile NearlineApprovedInput service;
    private static long token;
    private static long lockToken;
    private static long lockUntil;
    private static long until;
    private static String targetApp = "";
    private static boolean queued;
    private static int expectedRotation;

    /** Read-only status, independent of Accessibility: -1 unknown, 0 unlocked, 1 locked. */
    public static int lockStatus(Context context) {
        KeyguardManager keyguard = context.getSystemService(KeyguardManager.class);
        return keyguard == null ? -1 : keyguard.isKeyguardLocked() || keyguard.isDeviceLocked() ? 1 : 0;
    }

    public static boolean enabled() { return service != null; }

    /** Only after the local target user chooses the named app and presses Allow control. */
    public static boolean grant(Activity activity, long session, String localPackage, int rotation) {
        if (Looper.myLooper() != Looper.getMainLooper() || session <= 0 || service == null ||
                !usable(activity) || rotation < 0 || rotation > 3 ||
                !geometryMatches(activity, session) || !selectable(activity, localPackage)) return false;
        synchronized (LOCK) {
            clearLocked();
            token = session;
            targetApp = localPackage;
            expectedRotation = rotation;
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

    public static boolean tap(long session, double x, double y) {
        final NearlineApprovedInput input = service;
        if (input == null || !Double.isFinite(x) || !Double.isFinite(y)
                || x < 0 || x >= 1 || y < 0 || y >= 1) return false;
        WindowManager manager = input.getSystemService(WindowManager.class);
        if (manager == null) return false;
        DisplayMetrics display = new DisplayMetrics();
        manager.getDefaultDisplay().getRealMetrics(display);
        return command(session, TAP, (int) (x * display.widthPixels),
                       (int) (y * display.heightPixels), 0, 0, 0);
    }

    public static void revoke(long session) {
        synchronized (LOCK) {
            if (session == token) clearLocked();
            if (session == lockToken) lockToken = lockUntil = 0;
        }
    }

    /** Queue one request; true means scheduled, not that Android performed the action. */
    public static boolean command(long session, int action, int x1, int y1, int x2, int y2,
                                  int durationMs) {
        if (action < TAP || action > HOME) return false;
        synchronized (LOCK) {
            if (queued || !validLocked(session) || service == null) return false;
            queued = true;
        }
        return MAIN.post(() -> {
            synchronized (LOCK) {
                if (token != session) return;
                queued = false;
                NearlineApprovedInput target = service;
                if (target == null || !validLocked(session) || !usable(target) || !geometryMatches(target, session)) {
                    clearLocked();
                    return;
                }
                try {
                    target.apply(action, x1, y1, x2, y2, durationMs);
                } catch (RuntimeException transition) {
                    // Android may change windows or disable the service between
                    // querying and dispatching. Do not retry on a new surface.
                    clearLocked();
                }
            }
        });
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

    static boolean selectable(Context context, String packageName) {
        if (packageName == null || packageName.isEmpty() || packageName.length() > 200 ||
                packageName.equals(context.getPackageName())) return false;
        try {
            // Never drive permission controllers, setup, launchers, settings,
            // or other system packages from this adapter.
            ApplicationInfo info = context.getPackageManager().getApplicationInfo(packageName, 0);
            return (info.flags & (ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_UPDATED_SYSTEM_APP)) == 0;
        } catch (Exception notVisible) {
            return false;
        }
    }

    private static boolean validLocked(long session) {
        return session > 0 && session == token && SystemClock.elapsedRealtime() < until &&
            NearlineProjection.fullDisplayActive(session);
    }

    private static void clearLocked() {
        token = until = 0;
        queued = false;
        targetApp = "";
    }

    @SuppressWarnings("deprecation") // Explicitly recycle for pre-API-33 devices.
    private void apply(int action, int x1, int y1, int x2, int y2, int durationMs) {
        AccessibilityNodeInfo root = getRootInActiveWindow();
        if (root == null) return;
        try {
            AccessibilityWindowInfo active = root.getWindow();
            if (active == null) return;
            try {
                if (active.getType() != AccessibilityWindowInfo.TYPE_APPLICATION ||
                        !active.isActive() || !targetApp.contentEquals(root.getPackageName()) ||
                        root.isPassword()) return;
            } finally { active.recycle(); }
            AccessibilityNodeInfo focus = root.findFocus(AccessibilityNodeInfo.FOCUS_INPUT);
            if (focus != null) {
                try { if (focus.isPassword()) return; }
                finally { focus.recycle(); }
            }
            WindowManager manager = getSystemService(WindowManager.class);
            if (manager == null || manager.getDefaultDisplay().getRotation() != expectedRotation) return;
            if (action == BACK || action == HOME) {
                performGlobalAction(action == BACK ? GLOBAL_ACTION_BACK : GLOBAL_ACTION_HOME);
                return;
            }
            DisplayMetrics display = new DisplayMetrics();
            manager.getDefaultDisplay().getRealMetrics(display);
            Rect safe = new Rect();
            root.getBoundsInScreen(safe);
            int edge = Math.max(12, Math.round(24 * display.density));
            if (!safe.intersect(edge, edge, display.widthPixels - edge, display.heightPixels - edge)) return;
            final int rootWindow = root.getWindowId();
            boolean foundRoot = false;
            for (AccessibilityWindowInfo window : getWindows()) {
                try {
                    if (window.getId() == rootWindow) {
                        foundRoot = true;
                    } else if (window.isActive() || window.isFocused() || !foundRoot) {
                        Rect other = new Rect();
                        window.getBoundsInScreen(other);
                        if (other.contains(x1, y1) || (action == SWIPE && other.contains(x2, y2))) return;
                    }
                } finally { window.recycle(); }
            }
            if (!foundRoot) return;
            if (!safe.contains(x1, y1) || (action == SWIPE && !safe.contains(x2, y2))) return;
            Path path = new Path();
            path.moveTo(x1, y1);
            if (action == SWIPE) path.lineTo(x2, y2);
            // Bound any gesture already dispatched before a revocation.
            long duration = action == TAP ? 35 : Math.max(65, Math.min(280, durationMs));
            dispatchGesture(new GestureDescription.Builder()
                .addStroke(new GestureDescription.StrokeDescription(path, 0, duration))
                .build(), null, MAIN);
        } finally { root.recycle(); }
    }

    @Override public void onServiceConnected() { service = this; }
    @Override public void onAccessibilityEvent(AccessibilityEvent event) {
        if (lockStatus(this) != 0) synchronized (LOCK) {
            lockToken = lockUntil = 0;
            clearLocked();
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
