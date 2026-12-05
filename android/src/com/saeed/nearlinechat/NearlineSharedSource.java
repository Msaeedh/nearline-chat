package com.saeed.nearlinechat;

import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;

public final class NearlineSharedSource {
    private NearlineSharedSource() {}

    // Only prune when the provider successfully reports that no item exists.
    // Permission loss, a stopped provider or an unavailable drive is reversible.
    public static boolean confirmsMissing(Context context, String value) {
        if (context == null || value == null) return false;
        final Uri uri = Uri.parse(value);
        if (!"content".equals(uri.getScheme())) return false;
        try (Cursor cursor = context.getContentResolver().query(uri,
                 new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            return cursor != null && !cursor.moveToFirst();
        } catch (RuntimeException unavailable) {
            return false;
        }
    }
}
