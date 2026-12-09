package com.saeed.nearlinechat;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.ResolveInfo;
import android.provider.Settings;
import android.view.WindowManager;
import java.util.ArrayList;
import java.util.HashSet;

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
                || !NearlineApprovedInput.enabled() || !NearlineProjection.fullDisplayActive(session)) return;
        Intent launcher = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
        ArrayList<String> names = new ArrayList<>();
        ArrayList<String> packages = new ArrayList<>();
        HashSet<String> seen = new HashSet<>();
        for (ResolveInfo app : activity.getPackageManager().queryIntentActivities(launcher, 0)) {
            String name = app.activityInfo.packageName;
            if (NearlineApprovedInput.selectable(activity, name) && seen.add(name)) {
                names.add(app.loadLabel(activity.getPackageManager()) + "\n" + name);
                packages.add(name);
            }
        }
        AlertDialog choices = new AlertDialog.Builder(activity)
            .setTitle("Allow input in one Android app")
            .setNegativeButton("Cancel", null)
            .setItems(names.toArray(new String[0]), (dialog, index) -> confirm(activity, session, packages.get(index)))
            .create();
        secure(choices);
        choices.show();
    }

    private static void confirm(Activity activity, long session, String target) {
        if (!NearlineProjection.fullDisplayActive(session)) return;
        AlertDialog confirm = new AlertDialog.Builder(activity)
            .setTitle("Allow input for this session?")
            .setMessage("Allow taps in " + target + " for up to five minutes. Screen sharing remains visible, and you can stop it from your notification. Text entry and system screens are not supported.")
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Allow input", (dialog, button) -> {
                WindowManager display = activity.getSystemService(WindowManager.class);
                if (display != null && !activity.isFinishing()) {
                    NearlineApprovedInput.grant(activity, session, target, display.getDefaultDisplay().getRotation());
                }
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
