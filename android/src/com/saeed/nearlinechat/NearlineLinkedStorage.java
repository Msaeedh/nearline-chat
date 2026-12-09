package com.saeed.nearlinechat;

import android.app.Activity;
import android.app.KeyguardManager;
import android.content.BroadcastReceiver;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import java.io.Closeable;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Session-only, picker-approved Storage Access Framework tree. No cached
 * directory data, raw paths, persisted grants, or networking. Integrators must
 * authenticate the linked peer, obtain local approval and revoke on disconnect.
 */
public final class NearlineLinkedStorage {
    private static final int FIRST = 0x7800, LAST = 0x7fff;
    private static final int HANDLE_LIMIT = 2048, PAGE_LIMIT = 200, CHUNK = 64 * 1024;
    private static final int GRANT = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
    private static final long APPROVAL_MS = 60_000L, ACCESS_MS = 10 * 60_000L;
    private static final Object LOCK = new Object();
    private static int nextCode = FIRST;
    private static long highest, pending, pendingUntil;
    private static int pendingCode;
    private static Scope active;
    private static boolean cleaning;

    private static final class Scope {
        final long id;
        final Context context;
        final Uri tree;
        final long expiry = now() + ACCESS_MS;
        final HashMap<String, Uri> handles = new HashMap<>();
        final CancellationSignal cancel = new CancellationSignal();
        final BroadcastReceiver screenOff = new BroadcastReceiver() {
            @Override public void onReceive(Context ignored, Intent intent) {
                if (Intent.ACTION_SCREEN_OFF.equals(intent.getAction())) revoke(id);
            }
        };
        boolean registered, busy;
        Closeable transfer;
        Scope(long id, Context context, Uri tree) {
            this.id = id; this.context = context.getApplicationContext(); this.tree = tree;
            handles.put("root", DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree)));
        }
    }

    private NearlineLinkedStorage() {}
    private static long now() { return SystemClock.elapsedRealtime(); }

    /** Main thread only, directly following local permission for a verified current session. */
    public static boolean request(Activity activity, long session) {
        if (Looper.myLooper() != Looper.getMainLooper() || !activity.hasWindowFocus()
                || activity.isFinishing() || !unlocked(activity)) return false;
        final int code;
        synchronized (LOCK) {
            if (pending != 0 && now() >= pendingUntil) pending = 0;
            if (active != null || cleaning || pending != 0 || session <= highest || nextCode > LAST) return false;
            pending = highest = session;
            pendingUntil = now() + APPROVAL_MS;
            pendingCode = code = nextCode++;
        }
        try {
            activity.startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                .addFlags(GRANT | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION), code);
            return true;
        } catch (RuntimeException unavailable) {
            revoke(session);
            return false;
        }
    }

    /** Route this before generic Activity result handlers. No persisted URI permission is taken. */
    public static boolean handleResult(Activity activity, int code, int result, Intent data) {
        if (code < FIRST || code > LAST) return false;
        synchronized (LOCK) {
            if (pending == 0 || pendingCode != code) return true;
            final long session = pending;
            pending = 0;
            if (now() >= pendingUntil || result != Activity.RESULT_OK || data == null || !unlocked(activity))
                return true;
            Uri tree = data.getData();
            if ((data.getFlags() & GRANT) != GRANT || tree == null || !"content".equals(tree.getScheme())
                    || !DocumentsContract.isTreeUri(tree)) return true;
            try {
                Scope scope = new Scope(session, activity, tree);
                IntentFilter screenOff = new IntentFilter(Intent.ACTION_SCREEN_OFF);
                if (Build.VERSION.SDK_INT >= 33)
                    scope.context.registerReceiver(scope.screenOff, screenOff, Context.RECEIVER_NOT_EXPORTED);
                else scope.context.registerReceiver(scope.screenOff, screenOff);
                scope.registered = true;
                active = scope;
                new Handler(Looper.getMainLooper()).postDelayed(() -> revoke(session), ACCESS_MS);
            } catch (RuntimeException denied) {
                active = null;
            }
        }
        return true;
    }

    private static boolean unlocked(Context context) {
        KeyguardManager keyguard = context.getSystemService(KeyguardManager.class);
        PowerManager power = context.getSystemService(PowerManager.class);
        return keyguard != null && power != null && power.isInteractive()
            && !keyguard.isKeyguardLocked() && !keyguard.isDeviceLocked();
    }

    /** 0 absent/ended; 1 waiting for picker; 2 approved. Poll from a session watchdog. */
    public static int state(long session) {
        Scope scope;
        synchronized (LOCK) {
            if (pending == session && session > 0) {
                if (now() < pendingUntil) return 1;
                pending = 0;
            }
            scope = active;
        }
        if (scope == null || scope.id != session) return 0;
        if (!unlocked(scope.context) || now() >= scope.expiry) { revoke(session); return 0; }
        synchronized (LOCK) { return active == scope ? 2 : 0; }
    }

    /** Invalidates handles before asking the OS to cancel or close in-flight I/O. */
    public static void revoke(long session) {
        final Scope scope;
        final Closeable transfer;
        synchronized (LOCK) {
            if (pending == session) pending = 0;
            if (active == null || active.id != session) return;
            scope = active;
            active = null;
            cleaning = true;
            scope.handles.clear();
            transfer = scope.transfer;
            scope.transfer = null;
        }
        if (scope.registered)
            try { scope.context.unregisterReceiver(scope.screenOff); } catch (RuntimeException ignored) {}
        new Thread(() -> {
            try {
                try { scope.cancel.cancel(); } catch (RuntimeException ignored) {}
                close(transfer);
            } finally {
                synchronized (LOCK) { cleaning = false; }
            }
        }, "NearlineStorageRevoke").start();
    }

    private static void close(Closeable io) {
        if (io != null) try { io.close(); } catch (Exception ignored) {}
    }

    private static Scope acquire(long session, boolean needsTransfer) {
        if (state(session) != 2) return null;
        synchronized (LOCK) {
            if (active == null || active.id != session || active.busy
                    || needsTransfer != (active.transfer != null)) return null;
            active.busy = true;
            return active;
        }
    }

    private static void done(Scope scope) {
        synchronized (LOCK) { scope.busy = false; }
    }

    private static Uri resolve(Scope scope, String handle) {
        synchronized (LOCK) { return active == scope ? scope.handles.get(handle) : null; }
    }

    private static String issue(Scope scope, Uri uri) {
        if (uri == null) return null;
        synchronized (LOCK) {
            if (active != scope) return null;
            for (Map.Entry<String, Uri> entry : scope.handles.entrySet())
                if (entry.getValue().equals(uri)) return entry.getKey();
            if (scope.handles.size() >= HANDLE_LIMIT) return null;
            String handle = UUID.randomUUID().toString();
            scope.handles.put(handle, uri);
            return handle;
        }
    }

    private static ContentResolver resolver(Scope scope) { return scope.context.getContentResolver(); }

    /** List one directory page. Return JSON UTF-8 bytes; null if unavailable. No provider IDs leave this helper. */
    public static byte[] list(long session, String handle, int offset) {
        if (offset < 0 || offset >= HANDLE_LIMIT) return null;
        Scope scope = acquire(session, false);
        if (scope == null) return null;
        try {
            Uri parent = resolve(scope, handle);
            if (parent == null) return null;
            Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(scope.tree, DocumentsContract.getDocumentId(parent));
            String[] columns = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
                                Document.COLUMN_SIZE, Document.COLUMN_LAST_MODIFIED};
            JSONArray items = new JSONArray();
            int next = -1;
            try (Cursor cursor = resolver(scope).query(children, columns, null, null, null, scope.cancel)) {
                if (cursor == null) return null;
                if (cursor.moveToPosition(offset)) {
                    do {
                        final int position = cursor.getPosition();
                        if (position >= HANDLE_LIMIT) break;
                        if (position - offset >= PAGE_LIMIT) { next = position; break; }
                        String id = cursor.getString(0), name = cursor.getString(1), mime = cursor.getString(2);
                        if (id == null || name == null || name.length() > 256 || mime == null || mime.length() > 128) continue;
                        String child = issue(scope, DocumentsContract.buildDocumentUriUsingTree(scope.tree, id));
                        if (child == null) return null;
                        JSONObject row = new JSONObject().put("handle", child).put("name", name)
                            .put("mime", mime).put("directory", Document.MIME_TYPE_DIR.equals(mime))
                            .put("size", cursor.isNull(3) ? -1 : cursor.getLong(3))
                            .put("modified", cursor.isNull(4) ? -1 : cursor.getLong(4));
                        items.put(row);
                    } while (cursor.moveToNext());
                }
            }
            if (state(session) != 2) return null;
            byte[] result = new JSONObject().put("entries", items)
                .put("nextOffset", next)
                .toString().getBytes(StandardCharsets.UTF_8);
            return result;
        } catch (Exception unavailable) {
            return null;
        } finally { done(scope); }
    }

    private static boolean nameAllowed(String name) {
        if (name == null || name.trim().isEmpty() || name.length() > 255 || ".".equals(name) || "..".equals(name)) return false;
        for (int i = 0; i < name.length(); i++) {
            char c = name.charAt(i);
            if (c == '/' || c == '\\' || Character.isISOControl(c)) return false;
        }
        return true;
    }

    /** New file or folder; returns its session handle, or null. No overwrite by name. */
    public static String create(long session, String parent, String name, boolean directory) {
        if (!nameAllowed(name)) return null;
        Scope scope = acquire(session, false);
        if (scope == null) return null;
        try {
            Uri dir = resolve(scope, parent);
            if (dir == null || state(session) != 2) return null;
            synchronized (LOCK) { if (scope.handles.size() >= HANDLE_LIMIT) return null; }
            Uri created = DocumentsContract.createDocument(resolver(scope), dir,
                directory ? Document.MIME_TYPE_DIR : "application/octet-stream", name);
            return state(session) == 2 ? issue(scope, created) : null;
        } catch (Exception unavailable) { return null; }
        finally { done(scope); }
    }

    public static boolean delete(long session, String handle) {
        return mutate(session, handle, null) != null;
    }

    /** Returns the new handle. The original handle must not be used again. */
    public static String rename(long session, String handle, String name) {
        return nameAllowed(name) ? mutate(session, handle, name) : null;
    }

    private static String mutate(long session, String handle, String newName) {
        if ("root".equals(handle)) return null;
        Scope scope = acquire(session, false);
        if (scope == null) return null;
        try {
            Uri document = resolve(scope, handle);
            if (document == null || state(session) != 2) return null;
            Uri changed = null;
            if (newName == null) {
                if (!DocumentsContract.deleteDocument(resolver(scope), document)) return null;
            } else {
                changed = DocumentsContract.renameDocument(resolver(scope), document, newName);
                if (changed == null) return null;
            }
            synchronized (LOCK) {
                if (active != scope) return null;
                // Child handles may have become invalid after moving a directory.
                Uri root = scope.handles.get("root");
                scope.handles.clear();
                scope.handles.put("root", root);
            }
            return newName == null ? "deleted" : issue(scope, changed);
        } catch (Exception unavailable) { return null; }
        finally { done(scope); }
    }

    /** One stream per session. Writing an existing file truncates it; explicit destructive UI required. */
    public static boolean openTransfer(long session, String handle, boolean write) {
        Scope scope = acquire(session, false);
        if (scope == null) return false;
        Closeable io = null;
        try {
            Uri doc = resolve(scope, handle);
            if (doc == null || "root".equals(handle) || state(session) != 2) return false;
            io = write ? resolver(scope).openOutputStream(doc, "wt") : resolver(scope).openInputStream(doc);
            if (io == null || state(session) != 2) return false;
            synchronized (LOCK) {
                if (active != scope) return false;
                scope.transfer = io;
                io = null;
                return true;
            }
        } catch (Exception unavailable) { return false; }
        finally { close(io); done(scope); }
    }

    /** Nonempty chunk, empty at EOF, null on error. */
    public static byte[] readChunk(long session) {
        Scope scope = acquire(session, true);
        if (scope == null) return null;
        try {
            Closeable io = scope.transfer;
            if (!(io instanceof InputStream)) return null;
            byte[] bytes = new byte[CHUNK];
            int count = ((InputStream) io).read(bytes);
            if (state(session) != 2) return null;
            return count == bytes.length ? bytes : java.util.Arrays.copyOf(bytes, Math.max(count, 0));
        } catch (Exception unavailable) { return null; }
        finally { done(scope); }
    }

    public static boolean writeChunk(long session, byte[] bytes) {
        if (bytes == null || bytes.length == 0 || bytes.length > CHUNK) return false;
        Scope scope = acquire(session, true);
        if (scope == null) return false;
        try {
            Closeable io = scope.transfer;
            if (!(io instanceof OutputStream)) return false;
            ((OutputStream) io).write(bytes);
            return state(session) == 2;
        } catch (Exception unavailable) { return false; }
        finally { done(scope); }
    }

    /** Caller must check this before announcing completion. Providers need not support rollback. */
    public static boolean endTransfer(long session) {
        Scope scope = acquire(session, true);
        if (scope == null) return false;
        try {
            Closeable io;
            synchronized (LOCK) { io = scope.transfer; }
            if (io == null) return false;
            io.close();
            return state(session) == 2;
        } catch (Exception unavailable) { return false; }
        finally {
            synchronized (LOCK) { scope.transfer = null; }
            done(scope);
        }
    }
}
