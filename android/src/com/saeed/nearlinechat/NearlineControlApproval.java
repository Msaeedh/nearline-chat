package com.saeed.nearlinechat;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.provider.Settings;
import android.view.WindowManager;

/** UI must be opened only by the actual local approval action. */
final class NearlineControlApproval {
    private NearlineControlApproval() {}

    static void enable(Activity activity) {
        try {
            activity.startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS));
        } catch (RuntimeException unavailable) {
            // The session remains view-only if the OS settings are unavailable.
        }
    }

    static void choose(Activity activity, long session) {
        if (activity.isFinishing() || !activity.hasWindowFocus()
                || !NearlineApprovedInput.controlEnabled() || !NearlineProjection.fullDisplayActive(session)) return;
        AlertDialog confirm = new AlertDialog.Builder(activity)
            .setTitle("Allow control on this phone?")
            .setMessage("Allow this paired device to tap, swipe, navigate and type in supported apps for up to five minutes. Protected Android screens and password fields remain local. Stop sharing from the ongoing notification at any time.")
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Allow control", (dialog, button) -> {
                if (!activity.isFinishing()) NearlineApprovedInput.grant(activity, session);
            }).create();
        secure(confirm);
        confirm.show();
    }

    private static void secure(AlertDialog dialog) {
        if (dialog.getWindow() != null) {
            dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
            dialog.getWindow().getDecorView().setFilterTouchesWhenObscured(true);
        }
    }
}
