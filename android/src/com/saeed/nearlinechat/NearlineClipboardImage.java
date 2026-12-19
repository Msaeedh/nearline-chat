package com.saeed.nearlinechat;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.UUID;

/** Supplies the last copied image through a temporary, grant-only content URI. */
public final class NearlineClipboardImage extends ContentProvider {
    private static byte[] image;
    private static String token;
    private static long expires;
    private static final long LIFETIME = 10 * 60 * 1000L;
    private static final int MAX_BYTES = 4 * 1024 * 1024;

    static synchronized Uri stage(Context context, byte[] png) {
        if (png == null || png.length == 0 || png.length > MAX_BYTES) return null;
        final String next = UUID.randomUUID().toString();
        token = next;
        image = png;
        expires = SystemClock.elapsedRealtime() + LIFETIME;
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> clear(next), LIFETIME);
        return new Uri.Builder().scheme("content")
            .authority(context.getPackageName() + ".clipboardimage").appendPath(next).build();
    }

    private static synchronized void clear(String id) {
        if (id.equals(token)) {
            image = null;
            token = null;
            expires = 0;
        }
    }

    private static synchronized byte[] authorized(Uri uri) {
        return uri.getPathSegments().size() == 1 && uri.getLastPathSegment().equals(token)
            && SystemClock.elapsedRealtime() < expires ? image : null;
    }

    @Override public boolean onCreate() { return true; }
    @Override public String getType(Uri uri) { return authorized(uri) == null ? null : "image/png"; }

    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] args, String order) {
        final byte[] bytes = authorized(uri);
        if (bytes == null) return null;
        String[] columns = projection != null ? projection : new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        MatrixCursor cursor = new MatrixCursor(columns, 1);
        Object[] values = new Object[columns.length];
        for (int i = 0; i < columns.length; ++i) {
            if (OpenableColumns.DISPLAY_NAME.equals(columns[i])) values[i] = "Nearline clipboard.png";
            else if (OpenableColumns.SIZE.equals(columns[i])) values[i] = bytes.length;
        }
        cursor.addRow(values);
        return cursor;
    }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        final byte[] bytes = authorized(uri);
        if (!"r".equals(mode) || bytes == null) throw new FileNotFoundException("Clipboard image expired");
        return openPipeHelper(uri, "image/png", null, bytes, (output, u, type, extras, payload) -> {
            try (ParcelFileDescriptor.AutoCloseOutputStream stream = new ParcelFileDescriptor.AutoCloseOutputStream(output)) {
                stream.write(payload);
            } catch (IOException ignored) { }
        });
    }

    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int delete(Uri uri, String selection, String[] args) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] args) { throw new UnsupportedOperationException(); }
}
