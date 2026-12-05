package com.saeed.nearlinechat;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.UriPermission;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.webkit.MimeTypeMap;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import org.json.JSONException;
import org.json.JSONObject;

/** Copies finished private downloads into a user-authorized Android document tree. */
final class NearlineDownloadTree {
    private static final int REQUEST = 0x4E74;
    private static final int READ = Intent.FLAG_GRANT_READ_URI_PERMISSION;
    private static final int WRITE = Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
    private static final AtomicBoolean pending = new AtomicBoolean();
    private static final AtomicReference<String> selection = new AtomicReference<>();

    private NearlineDownloadTree() {}

    static boolean open(Activity activity) {
        if (activity == null || activity.isFinishing() || !pending.compareAndSet(false, true)) return false;
        selection.set(null);
        activity.runOnUiThread(() -> {
            try {
                if (activity.isFinishing() || activity.isDestroyed()) throw new IllegalStateException();
                activity.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                    .addFlags(READ | WRITE | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
                        | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION), REQUEST);
            } catch (RuntimeException failure) {
                selection.set("{\"error\":\"Android could not open the folder picker.\"}");
                pending.set(false);
            }
        });
        return true;
    }

    static boolean onActivityResult(Context context, int request, int result, Intent data) {
        if (request != REQUEST) return false;
        try {
            if (result != Activity.RESULT_OK || data == null || data.getData() == null) {
                selection.set("{\"canceled\":true}");
                return true;
            }
            final Uri tree = data.getData();
            final int grants = data.getFlags() & (READ | WRITE);
            if (!validTree(tree) || (grants & WRITE) == 0) throw new SecurityException();
            final ContentResolver resolver = context.getContentResolver();
            resolver.takePersistableUriPermission(tree, grants);
            if (!hasGrant(context, tree.toString())) throw new SecurityException();
            JSONObject value = new JSONObject();
            value.put("uri", tree.toString());
            value.put("label", folderLabel(resolver, tree));
            selection.set(value.toString());
        } catch (RuntimeException | JSONException failure) {
            selection.set("{\"error\":\"Android did not grant lasting write access to this folder.\"}");
        } finally {
            pending.set(false);
        }
        return true;
    }

    static String takeSelection() {
        final String result = selection.getAndSet(null);
        return result == null ? "" : result;
    }

    static boolean hasGrant(Context context, String treeUri) {
        if (context == null || treeUri == null || treeUri.isEmpty()) return false;
        try {
            final Uri tree = Uri.parse(treeUri);
            if (!validTree(tree)) return false;
            for (UriPermission grant : context.getContentResolver().getPersistedUriPermissions())
                if (grant.isWritePermission() && tree.equals(grant.getUri())) return true;
        } catch (RuntimeException ignored) {
            return false;
        }
        return false;
    }

    static void releaseGrant(Context context, String treeUri) {
        if (context == null || treeUri == null || treeUri.isEmpty()) return;
        try {
            final Uri tree = Uri.parse(treeUri);
            if (!validTree(tree)) return;
            final ContentResolver resolver = context.getContentResolver();
            for (UriPermission grant : resolver.getPersistedUriPermissions()) {
                if (!tree.equals(grant.getUri())) continue;
                final int flags = (grant.isReadPermission() ? READ : 0) | (grant.isWritePermission() ? WRITE : 0);
                if (flags != 0) resolver.releasePersistableUriPermission(tree, flags);
                return;
            }
        } catch (RuntimeException ignored) {
            // Access may already be revoked.
        }
    }

    static String export(Context context, String treeUri, String sourcePath, String displayName) {
        if (!hasGrant(context, treeUri) || sourcePath == null || displayName == null) return "";
        final String name = displayName.trim().replaceAll("[/\\\\\\p{Cntrl}]", "_");
        if (name.isEmpty() || ".".equals(name) || "..".equals(name)) return "";
        final ContentResolver resolver = context.getContentResolver();
        Uri destination = null;
        boolean complete = false;
        try {
            final File source = new File(sourcePath).getCanonicalFile();
            if (!(inside(source, context.getFilesDir()) || inside(source, context.getCacheDir()))
                    || !source.isFile()) return "";
            final Uri tree = Uri.parse(treeUri);
            final Uri folder = root(tree);
            try (FileInputStream input = new FileInputStream(source)) {
                // Create a new document rather than opening an existing same-name file.
                final Uri created = DocumentsContract.createDocument(resolver, folder, mime(name), name);
                if (created == null || !"content".equals(created.getScheme())
                        || !tree.getAuthority().equals(created.getAuthority())) return "";
                destination = created;
                try (OutputStream output = resolver.openOutputStream(destination, "w")) {
                    if (output == null) return "";
                    final byte[] buffer = new byte[64 * 1024];
                    for (int count; (count = input.read(buffer)) != -1;) output.write(buffer, 0, count);
                    output.flush();
                }
            }
            complete = true;
            return destination.toString();
        } catch (IOException | RuntimeException failure) {
            return "";
        } finally {
            if (!complete && destination != null) {
                try { DocumentsContract.deleteDocument(resolver, destination); }
                catch (IOException | RuntimeException ignored) {
                    // A provider that denies deletion may leave a partial copy.
                }
            }
        }
    }

    private static boolean inside(File file, File root) throws IOException {
        return root != null && file.getPath().startsWith(root.getCanonicalPath() + File.separator);
    }

    private static boolean validTree(Uri uri) {
        return uri != null && "content".equals(uri.getScheme()) && uri.getAuthority() != null
            && DocumentsContract.isTreeUri(uri) && !DocumentsContract.getTreeDocumentId(uri).isEmpty();
    }

    private static Uri root(Uri tree) {
        return DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
    }

    private static String folderLabel(ContentResolver resolver, Uri tree) {
        try (Cursor cursor = resolver.query(root(tree),
                new String[]{DocumentsContract.Document.COLUMN_DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                final String label = cursor.getString(0);
                if (label != null && !label.trim().isEmpty()) return label;
            }
        } catch (RuntimeException ignored) {
            // A valid write grant is still useful if the provider hides the label.
        }
        return "Selected folder";
    }

    private static String mime(String name) {
        final int dot = name.lastIndexOf('.');
        if (dot >= 0) {
            final String type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(
                name.substring(dot + 1).toLowerCase(Locale.ROOT));
            if (type != null) return type;
        }
        return "application/octet-stream";
    }
}
