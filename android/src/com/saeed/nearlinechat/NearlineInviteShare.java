package com.saeed.nearlinechat;

import android.app.Activity;
import android.content.ClipData;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.UUID;
import java.util.regex.Pattern;

/** Only checked invitation PNGs in our private cache can be granted to a share target. */
public final class NearlineInviteShare extends ContentProvider {
    private static final String DIR = "nearline-invite-shares";
    private static final long MAX_AGE_MS = 15 * 60 * 1000;
    private static final Pattern NAME = Pattern.compile("[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\\.png");

    public static boolean share(Context context, byte[] png) {
        if (context == null || png == null || png.length < 24 || png.length > 1024 * 1024) return false;
        final File dir = new File(context.getCacheDir(), DIR);
        if (!dir.isDirectory() && !dir.mkdirs()) return false;
        final long now = System.currentTimeMillis();
        final File[] previous = dir.listFiles();
        if (previous != null) {
            for (File old : previous)
                if (old.lastModified() < now - MAX_AGE_MS) old.delete();
        }
        // Avoid an unbounded cache if the user taps Share repeatedly.
        if (previous != null && previous.length >= 32) {
            int remaining = 0;
            for (File old : previous) if (old.exists()) ++remaining;
            if (remaining >= 32) return false;
        }
        final File file = new File(dir, UUID.randomUUID().toString() + ".png");
        try (FileOutputStream stream = new FileOutputStream(file)) {
            stream.write(png);
        } catch (IOException | SecurityException ex) {
            file.delete();
            return false;
        }

        final Uri uri = new Uri.Builder().scheme("content")
            .authority(context.getPackageName() + ".invitefiles")
            .appendPath(file.getName()).build();
        final Intent send = new Intent(Intent.ACTION_SEND)
            .setType("image/png")
            .putExtra(Intent.EXTRA_STREAM, uri)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        send.setClipData(ClipData.newRawUri("Nearline room QR", uri));
        final Intent chooser = Intent.createChooser(send, "Share room QR");
        if (!(context instanceof Activity)) chooser.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        final Handler main = new Handler(Looper.getMainLooper());
        main.postDelayed(new Runnable() {
            @Override public void run() {
                context.revokeUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                file.delete();
            }
        }, MAX_AGE_MS);
        return main.post(new Runnable() {
            @Override public void run() {
                try {
                    context.startActivity(chooser);
                } catch (RuntimeException ex) {
                    file.delete();
                }
            }
        });
    }

    private File resolve(Uri uri) {
        final Context context = getContext();
        if (context == null || uri == null
            || !(context.getPackageName() + ".invitefiles").equals(uri.getAuthority())
            || uri.getPathSegments().size() != 1) return null;
        final String name = uri.getPathSegments().get(0);
        if (!NAME.matcher(name).matches()) return null;
        final File file = new File(new File(context.getCacheDir(), DIR), name);
        if (!file.isFile()) return null;
        if (file.lastModified() < System.currentTimeMillis() - MAX_AGE_MS) {
            file.delete();
            return null;
        }
        return file;
    }

    @Override public boolean onCreate() { return true; }
    @Override public String getType(Uri uri) { return resolve(uri) == null ? null : "image/png"; }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        final File file = resolve(uri);
        if (file == null || !"r".equals(mode)) throw new FileNotFoundException();
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] args, String order) {
        final File file = resolve(uri);
        final String[] columns = projection != null ? projection
            : new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        final MatrixCursor result = new MatrixCursor(columns, 1);
        if (file != null) {
            final Object[] row = new Object[columns.length];
            for (int i = 0; i < columns.length; ++i) {
                if (OpenableColumns.DISPLAY_NAME.equals(columns[i])) row[i] = "Nearline-room-QR.png";
                else if (OpenableColumns.SIZE.equals(columns[i])) row[i] = file.length();
            }
            result.addRow(row);
        }
        return result;
    }

    @Override public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException();
    }

    @Override public int update(Uri uri, ContentValues values, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }

    @Override public int delete(Uri uri, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }
}
