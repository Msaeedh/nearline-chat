package com.nearline.testsharesender;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public final class FixtureProvider extends ContentProvider {
    static boolean allowed(String name) {
        return "handoff-first.zip".equals(name) || "handoff-second.zip".equals(name)
            || "handoff-missing.zip".equals(name);
    }

    @Override public boolean onCreate() { return true; }
    @Override public String getType(Uri uri) { return "application/zip"; }
    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] args, String sort) {
        String name = uri.getLastPathSegment();
        String[] columns = projection == null ? new String[]{OpenableColumns.DISPLAY_NAME} : projection;
        MatrixCursor cursor = new MatrixCursor(columns);
        if (!allowed(name)) return cursor;
        Object[] values = new Object[columns.length];
        for (int i = 0; i < columns.length; ++i) {
            if (OpenableColumns.DISPLAY_NAME.equals(columns[i])) values[i] = name;
        }
        cursor.addRow(values);
        return cursor;
    }

    @Override public synchronized ParcelFileDescriptor openFile(Uri uri, String mode)
            throws FileNotFoundException {
        String name = uri.getLastPathSegment();
        if (!"r".equals(mode) || !allowed(name) || "handoff-missing.zip".equals(name))
            throw new FileNotFoundException("Unavailable test fixture");
        File file = new File(getContext().getCacheDir(), name);
        try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(file))) {
            zip.putNextEntry(new ZipEntry("fixture.txt"));
            zip.write(("Nearline test: " + name).getBytes(StandardCharsets.UTF_8));
            zip.closeEntry();
        } catch (IOException error) {
            throw new FileNotFoundException("Cannot create test fixture");
        }
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int delete(Uri uri, String selection, String[] args) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }
}
