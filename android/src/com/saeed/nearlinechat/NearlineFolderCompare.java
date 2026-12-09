package com.saeed.nearlinechat;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;
import org.json.JSONArray;
import org.json.JSONObject;

/** Single-use read-only SAF folder snapshot, never persisted or sent to the linked peer. */
final class NearlineFolderCompare {
    private static final int FIRST = 0x5000, LAST = 0x57ff, LIMIT = 120;
    private static final byte[] EMPTY = new byte[0];
    private static int nextCode = FIRST;
    private static Job active;

    private static final class Job {
        final long token;
        final int requestCode;
        final WeakReference<Activity> owner;
        final CancellationSignal cancellation = new CancellationSignal();
        byte[] result;
        Job(long token, int requestCode, Activity owner) {
            this.token = token; this.requestCode = requestCode; this.owner = new WeakReference<>(owner);
        }
    }

    private NearlineFolderCompare() {}

    static synchronized boolean request(Activity activity, long token) {
        if (active != null || nextCode > LAST || token <= 0 || activity.isFinishing() || activity.isDestroyed())
            return false;
        final Job job = new Job(token, nextCode++, activity);
        active = job;
        activity.runOnUiThread(() -> {
            synchronized (NearlineFolderCompare.class) {
                if (active != job) return;
                try {
                    if (activity.isFinishing() || activity.isDestroyed() || !activity.hasWindowFocus()) {
                        job.result = EMPTY;
                        return;
                    }
                    activity.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
                            | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION), job.requestCode);
                } catch (RuntimeException unavailable) {
                    job.result = EMPTY;
                }
            }
        });
        return true;
    }

    static synchronized boolean handleResult(Activity activity, int code, int resultCode, Intent data) {
        if (code < FIRST || code > LAST) return false;
        final Job job = active;
        if (job == null || job.requestCode != code || job.owner.get() != activity) return true;
        final Uri tree = data == null ? null : data.getData();
        if (resultCode != Activity.RESULT_OK || tree == null || !"content".equals(tree.getScheme())
                || !DocumentsContract.isTreeUri(tree) || (data.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0) {
            job.result = EMPTY;
            return true;
        }
        final Context context = activity.getApplicationContext();
        new Thread(() -> scan(context, tree, job), "NearlineFolderComparison").start();
        return true;
    }

    private static void scan(Context context, Uri tree, Job job) {
        byte[] bytes = EMPTY;
        try {
            Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
            String[] columns = {Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE};
            JSONArray entries = new JSONArray();
            boolean partial = false;
            try (Cursor cursor = context.getContentResolver().query(children, columns, null, null, null, job.cancellation)) {
                if (cursor != null) {
                    int scanned = 0;
                    while (cursor.moveToNext()) {
                        if (job.cancellation.isCanceled()) return;
                        if (++scanned > LIMIT) { partial = true; break; }
                        String name = cursor.getString(0), mime = cursor.getString(1);
                        if (name == null || name.length() > 256 || mime == null) { partial = true; continue; }
                        boolean directory = Document.MIME_TYPE_DIR.equals(mime);
                        entries.put(new JSONObject().put("name", name).put("directory", directory)
                            .put("size", directory || cursor.isNull(2) ? -1 : cursor.getLong(2)));
                    }
                    bytes = new JSONObject().put("entries", entries).put("partial", partial)
                        .toString().getBytes(StandardCharsets.UTF_8);
                }
            }
        } catch (Exception unavailableOrRevoked) {
            bytes = EMPTY;
        } finally {
            synchronized (NearlineFolderCompare.class) {
                if (active == job) job.result = bytes;
            }
        }
    }

    static synchronized byte[] take(long token) {
        if (active == null || active.token != token) return EMPTY;
        if (active.result == null) return null;
        final byte[] result = active.result;
        active = null;
        return result;
    }

    static void cancel(long token) {
        final Job job;
        synchronized (NearlineFolderCompare.class) {
            if (active == null || active.token != token) return;
            job = active;
            active = null;
        }
        new Thread(() -> {
            try { job.cancellation.cancel(); } catch (RuntimeException ignored) {}
        }, "NearlineFolderComparisonCancel").start();
    }
}
