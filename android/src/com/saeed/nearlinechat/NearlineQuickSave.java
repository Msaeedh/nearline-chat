package com.saeed.nearlinechat;

import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;

public final class NearlineQuickSave {
    private NearlineQuickSave() {}

    // Scoped storage: insert a private, pending item first, then make it
    // visible to Downloads, Music, or the Gallery only after the write closes.
    public static String begin(Context context, String name, String mime, String destination) {
        if (context == null || Build.VERSION.SDK_INT < 29 || name == null || name.isEmpty()
                || name.contains("/") || name.contains("\\") || mime == null) return "";
        final Uri collection;
        final String folder;
        switch (destination) {
            case "downloads":
                collection = MediaStore.Downloads.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY);
                folder = Environment.DIRECTORY_DOWNLOADS;
                break;
            case "music":
                if (!mime.startsWith("audio/")) return "";
                collection = MediaStore.Audio.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY);
                folder = Environment.DIRECTORY_MUSIC;
                break;
            case "gallery":
                if (!mime.startsWith("video/")) return "";
                collection = MediaStore.Video.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY);
                folder = Environment.DIRECTORY_MOVIES;
                break;
            default:
                return "";
        }
        try {
            final ContentValues values = new ContentValues();
            values.put(MediaStore.MediaColumns.DISPLAY_NAME, name);
            values.put(MediaStore.MediaColumns.MIME_TYPE, mime);
            values.put(MediaStore.MediaColumns.RELATIVE_PATH, folder);
            values.put(MediaStore.MediaColumns.IS_PENDING, 1);
            final Uri row = context.getContentResolver().insert(collection, values);
            return row != null ? row.toString() : "";
        } catch (RuntimeException error) {
            return "";
        }
    }

    public static boolean finish(Context context, String value, boolean written) {
        if (context == null || Build.VERSION.SDK_INT < 29 || value == null) return false;
        final Uri row = Uri.parse(value);
        if (!"content".equals(row.getScheme()) || !"media".equals(row.getAuthority())) return false;
        final ContentResolver resolver = context.getContentResolver();
        try {
            if (written) {
                final ContentValues values = new ContentValues();
                values.put(MediaStore.MediaColumns.IS_PENDING, 0);
                if (resolver.update(row, values, null, null) == 1) return true;
            }
        } catch (RuntimeException error) {
            // Incomplete or unpublishable bytes must not remain visible.
        }
        try { resolver.delete(row, null, null); }
        catch (RuntimeException ignored) { /* An abandoned pending item is cleaned by MediaStore. */ }
        return false;
    }
}
