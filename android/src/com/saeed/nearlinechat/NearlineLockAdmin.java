package com.saeed.nearlinechat;

import android.app.Activity;
import android.app.KeyguardManager;
import android.app.admin.DeviceAdminReceiver;
import android.app.admin.DevicePolicyManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.PowerManager;

/** Optional force-lock only. Nearline never makes this receiver a device owner. */
public final class NearlineLockAdmin extends DeviceAdminReceiver {
    private static ComponentName component(Context context) {
        return new ComponentName(context, NearlineLockAdmin.class);
    }

    private static DevicePolicyManager manager(Context context) {
        return context.getSystemService(DevicePolicyManager.class);
    }

    // Mirrors devicelockstate.h. A sleeping display alone does not prove a lock.
    public static int state(Context context) {
        if (context == null) return 0;
        try {
            KeyguardManager keyguard = context.getSystemService(KeyguardManager.class);
            PowerManager power = context.getSystemService(PowerManager.class);
            if (keyguard == null || power == null) return 0;
            if (keyguard.isDeviceLocked() || keyguard.isKeyguardLocked()) return 1;
            return power.isInteractive() ? 2 : 0;
        } catch (RuntimeException unavailable) {
            return 0;
        }
    }

    public static boolean allowed(Context context) {
        if (context == null) return false;
        try {
            DevicePolicyManager manager = manager(context);
            return manager != null && manager.isAdminActive(component(context));
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    // Called only for an explicit local setup action on Android's main looper.
    public static boolean openPermission(Context context) {
        if (!(context instanceof Activity)) return false;
        Activity activity = (Activity) context;
        if (activity.isFinishing() || !activity.hasWindowFocus() || allowed(context)) return false;
        try {
            Intent intent = new Intent(DevicePolicyManager.ACTION_ADD_DEVICE_ADMIN);
            intent.putExtra(DevicePolicyManager.EXTRA_DEVICE_ADMIN, component(context));
            intent.putExtra(DevicePolicyManager.EXTRA_ADD_EXPLANATION,
                    "Allow Nearline to lock this device after you approve a linked-device request. It cannot unlock the device.");
            context.startActivity(intent);
            return true;
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    public static boolean removePermission(Context context) {
        if (!allowed(context)) return false;
        try {
            manager(context).removeActiveAdmin(component(context));
            return true;
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    // A caller must already have the target user's approval for this request.
    // Success here only means Android accepted the call; observe state() after.
    public static boolean requestLock(Context context) {
        if (!allowed(context) || state(context) != 2) return false;
        try {
            manager(context).lockNow();
            return true;
        } catch (RuntimeException denied) {
            return false;
        }
    }
}
