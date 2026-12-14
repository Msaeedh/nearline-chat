package com.saeed.nearlinechat;

import android.app.Activity;
import android.app.KeyguardManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.PowerManager;
import android.os.SystemClock;
import android.os.UserManager;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.Settings;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;
import java.io.File;
import java.io.FileDescriptor;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;
import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Session-only access to mounted Android shared storage under the OS all-files grant.
 * No disk cache or permissions for app-private paths. The caller must authenticate
 * the paired device and obtain local consent before creating a session.
 */
public final class NearlineLinkedStorage {
    private static final int FIRST = 0x7800, LAST = 0x7fff;
    private static final int PAGE_LIMIT = 200, CHUNK = 64 * 1024;
    private static final long APPROVAL_MS = 54_000L, ACCESS_MS = 10 * 60_000L;
    private static final Object LOCK = new Object();
    private static int nextCode = FIRST;
    private static long highest, pending, pendingUntil;
    private static int pendingCode;
    private static boolean pendingKeepDarkDisplay;
    private static Scope active;

    private static final class Node {
        final File root, file;
        final boolean volume;
        Node(File root, File file, boolean volume) { this.root = root; this.file = file; this.volume = volume; }
    }

    private static final class Stream {
        final FileDescriptor fd;
        final Node node;
        final StructStat identity;
        final boolean upload;
        Stream(FileDescriptor fd, Node node, StructStat identity, boolean upload) {
            this.fd = fd; this.node = node; this.identity = identity; this.upload = upload;
        }
    }

    private static final class Scope {
        final long id;
        final Context context;
        final boolean keepDarkDisplay;
        volatile long expiry = now() + ACCESS_MS;
        final HashMap<String, Node> handles = new HashMap<>();
        final BroadcastReceiver displayChange = new BroadcastReceiver() {
            @Override public void onReceive(Context ignored, Intent intent) {
                final String action = intent.getAction();
                if (Intent.ACTION_SCREEN_OFF.equals(action)) {
                    if (!keepDarkDisplay || !stillAvailable(Scope.this)) revoke(id);
                } else if (Intent.ACTION_SCREEN_ON.equals(action) && !unlocked(context)) {
                    revoke(id);
                }
            }
        };
        boolean busy;
        Stream transfer, explorerWrite;
        String explorerWritePath;
        boolean explorerWriteFailed;
        Scope(long id, Context context, boolean keepDarkDisplay) {
            this.id = id;
            this.context = context.getApplicationContext();
            this.keepDarkDisplay = keepDarkDisplay;
        }
    }

    private NearlineLinkedStorage() {}
    private static long now() { return SystemClock.elapsedRealtime(); }

    public static boolean supported() { return Build.VERSION.SDK_INT >= Build.VERSION_CODES.R; }

    private static boolean granted() {
        return supported() && Environment.isExternalStorageManager();
    }

    public static boolean systemAllowed() { return granted(); }

    /** Starts a previously authorized session using already-granted OS access. */
    public static boolean activateExisting(Context context, long session, boolean keepDarkDisplay) {
        if (context == null || Looper.myLooper() != Looper.getMainLooper()) return false;
        synchronized (LOCK) {
            if (active != null || pending != 0 || session <= highest) return false;
            highest = session;
            return activateLocked(session, context, keepDarkDisplay);
        }
    }

    private static boolean unlocked(Context context) {
        KeyguardManager keyguard = context.getSystemService(KeyguardManager.class);
        PowerManager power = context.getSystemService(PowerManager.class);
        UserManager user = context.getSystemService(UserManager.class);
        return keyguard != null && power != null && user != null
            && NearlineStorageAvailability.mayStart(user.isUserUnlocked(), power.isInteractive(),
                keyguard.isKeyguardLocked() || keyguard.isDeviceLocked());
    }

    private static boolean stillAvailable(Scope scope) {
        KeyguardManager keyguard = scope.context.getSystemService(KeyguardManager.class);
        PowerManager power = scope.context.getSystemService(PowerManager.class);
        UserManager user = scope.context.getSystemService(UserManager.class);
        if (keyguard == null || power == null || user == null) return false;
        final boolean interactive = power.isInteractive();
        return NearlineStorageAvailability.mayContinue(user.isUserUnlocked(), interactive,
            interactive && (keyguard.isKeyguardLocked() || keyguard.isDeviceLocked()),
            scope.keepDarkDisplay, !interactive && scope.keepDarkDisplay
                && NearlineDeliveryService.hasVisibleForegroundNotice(scope.context));
    }

    private static boolean activateLocked(long session, Context context, boolean keepDarkDisplay) {
        if (active != null || !granted() || !unlocked(context)) return false;
        try {
            Scope scope = new Scope(session, context, keepDarkDisplay);
            IntentFilter filter = new IntentFilter(Intent.ACTION_SCREEN_OFF);
            filter.addAction(Intent.ACTION_SCREEN_ON);
            if (Build.VERSION.SDK_INT >= 33)
                scope.context.registerReceiver(scope.displayChange, filter, Context.RECEIVER_NOT_EXPORTED);
            else scope.context.registerReceiver(scope.displayChange, filter);
            active = scope;
            Handler main = new Handler(Looper.getMainLooper());
            main.postDelayed(new Runnable() {
                @Override public void run() {
                    final long remaining;
                    synchronized (LOCK) {
                        if (active != scope) return;
                        remaining = scope.expiry - now();
                    }
                    if (remaining > 0) main.postDelayed(this, remaining);
                    else state(session);
                }
            }, ACCESS_MS);
            return true;
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    /** Called on the Android UI thread only after the owner has approved the peer's request. */
    public static boolean request(Activity activity, long session, boolean keepDarkDisplay) {
        if (!supported() || Looper.myLooper() != Looper.getMainLooper() || !activity.hasWindowFocus()
                || activity.isFinishing() || !unlocked(activity)) return false;
        final int code;
        synchronized (LOCK) {
            if (pending != 0 && now() >= pendingUntil) pending = 0;
            if (active != null || pending != 0 || session <= highest) return false;
            highest = session;
            if (granted()) return activateLocked(session, activity, keepDarkDisplay);
            if (nextCode > LAST) return false;
            pending = session;
            pendingUntil = now() + APPROVAL_MS;
            pendingKeepDarkDisplay = keepDarkDisplay;
            pendingCode = code = nextCode++;
        }
        try {
            Intent settings = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.fromParts("package", activity.getPackageName(), null));
            activity.startActivityForResult(settings, code);
            return true;
        } catch (RuntimeException unavailable) {
            // Some Android builds provide only the list of apps with all-files access.
            try {
                activity.startActivityForResult(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION), code);
                return true;
            } catch (RuntimeException noSettings) {
                revoke(session);
                return false;
            }
        }
    }

    /** Android returns an unspecified result code; check the actual OS permission. */
    public static boolean handleResult(Activity activity, int code, int result, Intent data) {
        if (code < FIRST || code > LAST) return false;
        synchronized (LOCK) {
            if (pending == 0 || pendingCode != code) return true;
            final long session = pending;
            pending = 0;
            final boolean keepDarkDisplay = pendingKeepDarkDisplay;
            pendingKeepDarkDisplay = false;
            if (now() < pendingUntil) activateLocked(session, activity, keepDarkDisplay);
        }
        return true;
    }

    /** 0 absent/ended; 1 waiting for Settings; 2 approved. */
    public static int state(long session) {
        final Scope scope;
        synchronized (LOCK) {
            if (pending == session && session > 0) {
                if (now() < pendingUntil) return 1;
                pending = 0;
            }
            scope = active;
        }
        if (scope == null || scope.id != session) return 0;
        if (!granted() || !stillAvailable(scope) || now() >= scope.expiry) { revoke(session); return 0; }
        synchronized (LOCK) { return active == scope ? 2 : 0; }
    }

    public static void revoke(long session) {
        final Scope scope;
        final Stream stream, explorerWrite;
        synchronized (LOCK) {
            if (pending == session) pending = 0;
            if (active == null || active.id != session) return;
            scope = active;
            active = null;
            scope.handles.clear();
            stream = scope.transfer;
            scope.transfer = null;
            explorerWrite = scope.explorerWrite;
            scope.explorerWrite = null;
            scope.explorerWritePath = null;
        }
        try { scope.context.unregisterReceiver(scope.displayChange); } catch (RuntimeException ignored) {}
        if (stream != null || explorerWrite != null) new Thread(() -> {
            if (stream != null) abortStream(stream);
            if (explorerWrite != null) abortStream(explorerWrite);
        }, "NearlineStorageRevoke").start();
    }

    private static void close(FileDescriptor fd) {
        if (fd != null) try { Os.close(fd); } catch (Exception ignored) {}
    }

    private static boolean sameFile(StructStat lhs, StructStat rhs) {
        return lhs.st_dev == rhs.st_dev && lhs.st_ino == rhs.st_ino;
    }

    private static void abortStream(Stream stream) {
        try {
            if (stream.upload && safePath(stream.node)
                    && sameFile(stream.identity, Os.lstat(stream.node.file.getPath())))
                Files.delete(stream.node.file.toPath());
        } catch (Exception ignored) {
            // Permission may have been removed or the volume ejected. Never unlink
            // an unverified replacement in an attempt to clean up a partial upload.
        } finally { close(stream.fd); }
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

    private static Node resolve(Scope scope, String handle) {
        synchronized (LOCK) { return active == scope ? scope.handles.get(handle) : null; }
    }

    private static boolean nameAllowed(String name) {
        if (name == null || name.trim().isEmpty() || name.length() > 180
                || !name.equals(name.trim()) || name.endsWith(".")) return false;
        for (int i = 0; i < name.length(); i++) {
            char c = name.charAt(i);
            if ("/\\:<>|?*\"".indexOf(c) >= 0 || Character.isISOControl(c)) return false;
        }
        return true;
    }

    private static boolean safePath(Node node) throws Exception {
        if (node == null || !node.root.isAbsolute() || !node.file.isAbsolute()) return false;
        final String root = node.root.getPath(), path = node.file.getPath();
        if (!root.startsWith("/storage/") || !node.root.getCanonicalPath().equals(root)
                || !node.file.getCanonicalPath().equals(path)
                || (!root.equals(path) && !path.startsWith(root + "/"))) return false;
        final String state = Environment.getExternalStorageState(node.root);
        if (!Environment.MEDIA_MOUNTED.equals(state) && !Environment.MEDIA_MOUNTED_READ_ONLY.equals(state)) return false;
        final String relative = root.equals(path) ? "" : path.substring(root.length() + 1);
        final String[] parts = relative.split("/");
        if (parts.length >= 2 && "Android".equalsIgnoreCase(parts[0])
                && ("data".equalsIgnoreCase(parts[1]) || "obb".equalsIgnoreCase(parts[1]))) return false;
        // A storage provider may hide a reserved item even though its containing
        // directory is visible. Individual operations also check lstat/open.
        return true;
    }

    private static StructStat lstat(Node node) throws Exception {
        if (!safePath(node)) return null;
        final StructStat info = Os.lstat(node.file.getPath());
        if (!OsConstants.S_ISDIR(info.st_mode) && (!OsConstants.S_ISREG(info.st_mode) || info.st_nlink != 1))
            return null;
        return info;
    }

    private static Node child(Node parent, String name) {
        return parent == null || !nameAllowed(name) ? null
            : new Node(parent.root, new File(parent.file, name), false);
    }

    private static JSONObject row(String handle, String name, boolean directory, long size) throws Exception {
        return new JSONObject().put("handle", handle).put("name", name).put("directory", directory).put("size", size);
    }

    private static String volumeName(StorageVolume volume, File dir) {
        if (volume.isPrimary()) return "Internal storage";
        String id = volume.getUuid();
        if (id == null) id = dir.getName();
        return nameAllowed(id) ? "Volume " + id : null;
    }

    public static byte[] list(long session, String handle, int offset) {
        if (offset != 0) return null;
        Scope scope = acquire(session, false);
        if (scope == null) return null;
        try {
            JSONArray rows = new JSONArray();
            HashMap<String, Node> next = new HashMap<>();
            int nextOffset = -1;
            if ("root".equals(handle)) {
                StorageManager storage = scope.context.getSystemService(StorageManager.class);
                if (storage == null) return null;
                ArrayList<String> seen = new ArrayList<>();
                for (StorageVolume volume : storage.getStorageVolumes()) {
                    File dir = volume.getDirectory();
                    if (dir == null || seen.contains(dir.getPath()) || !dir.canRead()) continue;
                    Node node = new Node(dir, dir, true);
                    StructStat info;
                    try { info = lstat(node); } catch (Exception inaccessible) { continue; }
                    final String label = volumeName(volume, dir);
                    if (label == null || info == null || !OsConstants.S_ISDIR(info.st_mode)) continue;
                    seen.add(dir.getPath());
                    final String key = UUID.randomUUID().toString();
                    next.put(key, node);
                    rows.put(row(key, label, true, -1));
                }
            } else {
                Node parent = resolve(scope, handle);
                StructStat info = lstat(parent);
                if (info == null || !OsConstants.S_ISDIR(info.st_mode) || !parent.file.canRead()) return null;
                // Keep only the ancestors and the current listing. A long browsing
                // session does not collect every filename the user has ever seen.
                synchronized (LOCK) {
                    if (active != scope) return null;
                    for (Map.Entry<String, Node> item : scope.handles.entrySet()) {
                        String path = item.getValue().file.getPath();
                        if (parent.file.getPath().equals(path) || parent.file.getPath().startsWith(path + "/"))
                            next.put(item.getKey(), item.getValue());
                    }
                }
                final String[] entries = parent.file.list();
                if (entries == null) return null;
                Arrays.sort(entries, String.CASE_INSENSITIVE_ORDER);
                for (String name : entries) {
                    Node item = child(parent, name);
                    StructStat itemInfo;
                    try { itemInfo = lstat(item); } catch (Exception inaccessible) { continue; }
                    if (itemInfo == null || !item.file.canRead()) continue;
                    if (rows.length() >= PAGE_LIMIT) { nextOffset = PAGE_LIMIT; break; }
                    String key = UUID.randomUUID().toString();
                    next.put(key, item);
                    boolean directory = OsConstants.S_ISDIR(itemInfo.st_mode);
                    rows.put(row(key, name, directory, directory ? -1 : itemInfo.st_size));
                }
            }
            synchronized (LOCK) {
                if (active != scope || state(session) != 2) return null;
                scope.handles.clear();
                scope.handles.putAll(next);
            }
            return new JSONObject().put("entries", rows).put("nextOffset", nextOffset)
                .toString().getBytes(StandardCharsets.UTF_8);
        } catch (Exception unavailable) { return null; }
        finally { done(scope); }
    }

    // Resolve only within Android's mounted, approved shared volumes. No absolute
    // paths or session handles are accepted from the Explorer client.
    private static ArrayList<Node> explorerVolumes(Scope scope) throws Exception {
        ArrayList<Node> nodes = new ArrayList<>();
        StorageManager manager = scope.context.getSystemService(StorageManager.class);
        if (manager == null) return nodes;
        for (StorageVolume volume : manager.getStorageVolumes()) {
            File dir = volume.getDirectory();
            if (dir == null || !dir.canRead() || volumeName(volume, dir) == null) continue;
            Node node = new Node(dir, dir, true);
            try {
                StructStat info = lstat(node);
                if (info != null && OsConstants.S_ISDIR(info.st_mode)) nodes.add(node);
            } catch (Exception unavailable) { /* detached volume */ }
        }
        return nodes;
    }

    private static String explorerVolumeId(Node node) {
        // Use the canonical volume component rather than display label.
        return node.root.getName();
    }

    private static Node explorerNode(Scope scope, String path) throws Exception {
        if (path == null || path.isEmpty() || path.length() > 4096) return null;
        final String[] parts = path.split("/", -1);
        if (parts.length > 24) return null;
        Node result = null;
        for (Node node : explorerVolumes(scope)) {
            if (explorerVolumeId(node).equals(parts[0]) && nameAllowed(parts[0])) {
                if (result != null && !result.root.equals(node.root)) return null;
                result = node;
            }
        }
        for (int i = 1; i < parts.length && result != null; ++i) result = child(result, parts[i]);
        return result;
    }

    /** Bounded path-based stat, list, and positioned reads for the Explorer bridge. */
    public static byte[] explorerQuery(long session, String path, int action, long offset, int count) {
        if (path == null || offset < 0 || action < 1 || action > 3
                || (action == 2 && offset > 100000)
                || (action == 3 && (count < 1 || count > 20 * 1024 || offset > (1L << 42))))
            return null;
        Scope scope = acquire(session, false);
        if (scope == null) return null;
        FileDescriptor fd = null;
        try {
            final boolean root = path.isEmpty();
            final Node node = root ? null : explorerNode(scope, path);
            final StructStat info = root ? null : lstat(node);
            if (!root && (info == null || !node.file.canRead())) return null;
            final boolean directory = root || OsConstants.S_ISDIR(info.st_mode);
            byte[] result;
            if (action == 1) {
                JSONObject metadata = row("", root ? "" : node.file.getName(), directory, directory ? -1 : info.st_size);
                if (root) metadata.put("createFiles", true);
                result = metadata.toString().getBytes(StandardCharsets.UTF_8);
            } else if (action == 2 && directory) {
                JSONArray rows = new JSONArray();
                int seen = 0;
                long next = -1;
                if (root) {
                    for (Node volume : explorerVolumes(scope)) {
                        String id = explorerVolumeId(volume);
                        if (!nameAllowed(id) || seen++ < offset) continue;
                        if (rows.length() >= 48) { next = offset + rows.length(); break; }
                        rows.put(row("", id, true, -1));
                    }
                } else {
                    final String[] entries = node.file.list();
                    if (entries == null) return null;
                    Arrays.sort(entries);
                    for (String name : entries) {
                        Node child = child(node, name);
                        StructStat item;
                        try { item = lstat(child); } catch (Exception inaccessible) { continue; }
                        if (item == null || !child.file.canRead() || seen++ < offset) continue;
                        if (rows.length() >= 48) { next = offset + rows.length(); break; }
                        boolean folder = OsConstants.S_ISDIR(item.st_mode);
                        rows.put(row("", name, folder, folder ? -1 : item.st_size));
                    }
                }
                result = new JSONObject().put("rows", rows).put("nextOffset", next)
                    .toString().getBytes(StandardCharsets.UTF_8);
            } else if (action == 3 && !directory) {
                if (state(session) != 2) return null;
                fd = Os.open(node.file.getPath(), OsConstants.O_RDONLY | OsConstants.O_NOFOLLOW
                    | OsConstants.O_CLOEXEC | OsConstants.O_NONBLOCK, 0);
                if (!sameFile(info, Os.fstat(fd)) || !safePath(node)) return null;
                byte[] bytes = new byte[count];
                int n = Os.pread(fd, bytes, 0, count, offset);
                if (n < 0 || n > count) return null;
                result = Arrays.copyOf(bytes, n);
            } else return null;
            return state(session) == 2 ? result : null;
        } catch (Exception unavailable) {
            return null;
        } finally {
            close(fd);
            done(scope);
        }
    }

    /** New-file writes only. A stale/aborted session cannot finalize an upload. */
    public static boolean explorerMutation(long session, String path, int action, long offset, byte[] bytes) {
        final long max = 1L << 42;
        if (path == null || path.indexOf('/') < 1 || action < 4 || action > 9
                || offset < 0 || offset > max || bytes == null || bytes.length > 20 * 1024
                || (action == 5 && (bytes.length == 0 || bytes.length > max - offset))
                || (action != 5 && bytes.length != 0)) return false;
        Scope scope = acquire(session, false);
        if (scope == null) return false;
        FileDescriptor created = null;
        Stream unfinished = null;
        try {
            final Stream current;
            synchronized (LOCK) { current = scope.explorerWrite; }
            if (action == 4) {
                if (current != null) return false; // one writer per paired drive
                Node node = explorerNode(scope, path);
                if (node == null || node.volume || !safePath(node) || state(session) != 2) return false;
                created = Os.open(node.file.getPath(), OsConstants.O_WRONLY | OsConstants.O_CREAT
                    | OsConstants.O_EXCL | OsConstants.O_NOFOLLOW | OsConstants.O_CLOEXEC, 0660);
                StructStat info = Os.fstat(created);
                if (!OsConstants.S_ISREG(info.st_mode) || info.st_nlink != 1) return false;
                unfinished = new Stream(created, node, info, true);
                if (!safePath(node) || state(session) != 2) return false;
                synchronized (LOCK) {
                    if (active != scope) return false;
                    scope.explorerWrite = unfinished;
                    scope.explorerWritePath = path;
                    scope.explorerWriteFailed = false;
                    unfinished = null;
                    created = null;
                }
                return true;
            }
            if (current == null || !path.equals(scope.explorerWritePath) || state(session) != 2) return false;
            if (action == 9) {
                synchronized (LOCK) {
                    if (active != scope || scope.explorerWrite != current) return false;
                    scope.explorerWrite = null;
                    scope.explorerWritePath = null;
                    unfinished = current;
                }
                return true;
            }
            StructStat info = lstat(current.node);
            if (scope.explorerWriteFailed || info == null || !sameFile(current.identity, info)) return false;
            if (action == 5) {
                for (int position = 0; position < bytes.length;) {
                    if (state(session) != 2) return false;
                    int count = Os.pwrite(current.fd, bytes, position, bytes.length - position, offset + position);
                    if (count <= 0) throw new java.io.IOException("No write progress");
                    position += count;
                }
            } else if (action == 6) {
                Os.ftruncate(current.fd, offset);
            } else {
                Os.fsync(current.fd);
                if (action == 8) {
                    synchronized (LOCK) {
                        if (active != scope || scope.explorerWrite != current) return false;
                        scope.explorerWrite = null;
                        scope.explorerWritePath = null;
                    }
                    close(current.fd);
                }
            }
            return state(session) == 2;
        } catch (Exception unavailable) {
            synchronized (LOCK) { if (scope.explorerWrite != null) scope.explorerWriteFailed = true; }
            return false;
        } finally {
            if (unfinished != null) abortStream(unfinished);
            else close(created);
            done(scope);
        }
    }

    public static String create(long session, String parent, String name, boolean directory) {
        Scope scope = acquire(session, false);
        if (scope == null) return null;
        try {
            Node file = child(resolve(scope, parent), name);
            if (!safePath(file) || state(session) != 2) return null;
            if (directory) Os.mkdir(file.file.getPath(), 0770);
            final String key = UUID.randomUUID().toString();
            synchronized (LOCK) {
                if (active != scope) return null;
                scope.handles.put(key, file);
            }
            return key;
        } catch (Exception unavailable) { return null; }
        finally { done(scope); }
    }

    public static boolean delete(long session, String handle) {
        Scope scope = acquire(session, false);
        if (scope == null) return false;
        try {
            Node item = resolve(scope, handle);
            StructStat info = lstat(item);
            if (info == null || item.volume || state(session) != 2) return false;
            Files.delete(item.file.toPath()); // does not recurse into directories
            synchronized (LOCK) { scope.handles.remove(handle); }
            return state(session) == 2;
        } catch (Exception unavailable) { return false; }
        finally { done(scope); }
    }

    private static native int renameNoReplace(int parent, byte[] from, byte[] to, long dev, long ino);

    public static int rename(long session, String handle, String name) {
        Scope scope = acquire(session, false);
        if (scope == null) return 0;
        FileDescriptor fd = null;
        try {
            final Node item = resolve(scope, handle);
            final StructStat info = lstat(item);
            if (info == null || item.volume || !nameAllowed(name)) return 0;
            final Node parent = new Node(item.root, item.file.getParentFile(), false);
            final Node target = child(parent, name);
            // Never rename the parent of Android/data and Android/obb.
            if (parent.file.equals(item.root) && ("Android".equalsIgnoreCase(item.file.getName())
                    || "Android".equalsIgnoreCase(name))) return 0;
            final StructStat parentInfo = lstat(parent);
            if (parentInfo == null || !OsConstants.S_ISDIR(parentInfo.st_mode) || !safePath(target)) return 0;
            // The public Java SDK does not expose O_DIRECTORY. Verify the opened
            // descriptor is the same directory before passing it to renameat2.
            fd = Os.open(parent.file.getPath(), OsConstants.O_RDONLY | OsConstants.O_NONBLOCK
                         | OsConstants.O_NOFOLLOW | OsConstants.O_CLOEXEC, 0);
            final StructStat openedParent = Os.fstat(fd);
            if (!OsConstants.S_ISDIR(openedParent.st_mode) || !sameFile(parentInfo, openedParent)
                    || !safePath(item)) return 0;
            try (ParcelFileDescriptor held = ParcelFileDescriptor.dup(fd)) {
                synchronized (LOCK) {
                    if (state(session) != 2 || active != scope) return 0;
                    return renameNoReplace(held.getFd(), item.file.getName().getBytes(StandardCharsets.UTF_8),
                        name.getBytes(StandardCharsets.UTF_8), info.st_dev, info.st_ino);
                }
            }
        } catch (Exception unavailable) { return 0; }
        catch (UnsatisfiedLinkError unavailable) { return 3; }
        finally { close(fd); done(scope); }
    }

    public static boolean openTransfer(long session, String handle, boolean write) {
        Scope scope = acquire(session, false);
        if (scope == null) return false;
        FileDescriptor fd = null;
        Stream stream = null;
        try {
            final Node item = resolve(scope, handle);
            if (!safePath(item) || item.volume || state(session) != 2) return false;
            StructStat source = write ? null : lstat(item);
            if (!write && (source == null || !OsConstants.S_ISREG(source.st_mode))) return false;
            final int mode = write ? OsConstants.O_WRONLY | OsConstants.O_CREAT | OsConstants.O_EXCL : OsConstants.O_RDONLY;
            fd = Os.open(item.file.getPath(), mode | OsConstants.O_NOFOLLOW
                | OsConstants.O_CLOEXEC | OsConstants.O_NONBLOCK, 0660);
            final StructStat actual = Os.fstat(fd);
            if (!OsConstants.S_ISREG(actual.st_mode) || actual.st_nlink != 1
                    || (!write && !sameFile(source, actual))) return false;
            stream = new Stream(fd, item, actual, write);
            if (!safePath(item) || state(session) != 2) return false;
            synchronized (LOCK) {
                if (active != scope) return false;
                scope.transfer = stream;
                stream = null;
                fd = null;
                return true;
            }
        } catch (Exception unavailable) { return false; }
        finally {
            if (stream != null) abortStream(stream);
            else close(fd);
            done(scope);
        }
    }

    public static byte[] readChunk(long session) {
        Scope scope = acquire(session, true);
        if (scope == null) return null;
        try {
            final Stream transfer;
            synchronized (LOCK) { transfer = scope.transfer; }
            if (transfer == null || transfer.upload) return null;
            byte[] bytes = new byte[CHUNK];
            int count = Os.read(transfer.fd, bytes, 0, bytes.length);
            if (state(session) != 2) return null;
            if (count > 0) scope.expiry = now() + ACCESS_MS;
            return Arrays.copyOf(bytes, count);
        } catch (Exception unavailable) { return null; }
        finally { done(scope); }
    }

    public static boolean writeChunk(long session, byte[] bytes) {
        if (bytes == null || bytes.length == 0 || bytes.length > CHUNK) return false;
        Scope scope = acquire(session, true);
        if (scope == null) return false;
        try {
            final Stream transfer;
            synchronized (LOCK) { transfer = scope.transfer; }
            if (transfer == null || !transfer.upload) return false;
            for (int position = 0; position < bytes.length;) {
                if (state(session) != 2) return false;
                int count = Os.write(transfer.fd, bytes, position, bytes.length - position);
                if (count <= 0) return false;
                position += count;
            }
            if (state(session) != 2) return false;
            scope.expiry = now() + ACCESS_MS;
            return true;
        } catch (Exception unavailable) { return false; }
        finally { done(scope); }
    }

    public static boolean endTransfer(long session) {
        Scope scope = acquire(session, true);
        if (scope == null) return false;
        try {
            final Stream transfer;
            synchronized (LOCK) { transfer = scope.transfer; }
            if (transfer == null) return false;
            if (transfer.upload) Os.fsync(transfer.fd);
            synchronized (LOCK) {
                if (active != scope || scope.transfer != transfer) return false;
                scope.transfer = null;
            }
            Os.close(transfer.fd);
            return state(session) == 2;
        } catch (Exception unavailable) { return false; }
        finally { done(scope); }
    }
}
