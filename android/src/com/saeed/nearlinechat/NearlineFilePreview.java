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
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.system.StructStat;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.UUID;
import java.util.regex.Pattern;

/** Grants one read-only, time-limited reference to an explicitly selected attachment. */
public final class NearlineFilePreview extends ContentProvider {
    private static final long AGE = 10 * 60 * 1000L;
    private static final int CAP = 24;
    private static final String SUFFIX = ".attachmentpreview";
    private static final Pattern HISTORY = Pattern.compile(
        "(?:in|out)-[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\\.bin",
        Pattern.CASE_INSENSITIVE);
    private static final Pattern TOKEN = Pattern.compile("[0-9a-f]{32}");
    private static final Map<String, Entry> entries = new HashMap<>();

    private static final class Entry {
        final File file;
        final String name;
        final String mime;
        final long expires = SystemClock.elapsedRealtime() + AGE;
        final long device;
        final long inode;
        Entry(File file, String name, String mime, StructStat stat) {
            this.file = file;
            this.name = name;
            this.mime = mime;
            this.device = stat.st_dev;
            this.inode = stat.st_ino;
        }
        boolean matches(StructStat stat) {
            return stat.st_dev == device && stat.st_ino == inode
                && OsConstants.S_ISREG(stat.st_mode);
        }
    }

    /** Must be called on Android's main thread. Returns true if the system chooser was launched. */
    public static boolean open(Context context, String path, String name, String mime, boolean chooseApp) {
        if (context == null || path == null || name == null || mime == null
                || Looper.myLooper() != Looper.getMainLooper() || !allowedMime(name, mime, chooseApp)) return false;
        final File file = allowedFile(context, new File(path));
        if (file == null) return false;
        final String token = UUID.randomUUID().toString().replace("-", "");
        final Entry entry;
        try {
            final StructStat stat = Os.stat(file.getPath());
            if (!OsConstants.S_ISREG(stat.st_mode)) return false;
            entry = new Entry(file, name, mime, stat);
        } catch (ErrnoException | RuntimeException ignored) {
            return false;
        }
        synchronized (entries) {
            entries.entrySet().removeIf(item -> item.getValue().expires <= SystemClock.elapsedRealtime());
            if (entries.size() >= CAP) return false;
            entries.put(token, entry);
        }
        final Uri uri = new Uri.Builder().scheme("content")
            .authority(context.getPackageName() + SUFFIX).appendPath(token).build();
        final Intent view = new Intent(Intent.ACTION_VIEW).setDataAndType(uri, mime)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        view.setClipData(ClipData.newRawUri("Nearline attachment", uri));
        final Intent chooser = Intent.createChooser(view, "Open attachment with");
        chooser.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        chooser.setClipData(view.getClipData());
        if (!(context instanceof Activity)) chooser.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        final Context app = context.getApplicationContext();
        try {
            context.startActivity(chooser);
        } catch (RuntimeException ignored) {
            synchronized (entries) { entries.remove(token); }
            return false;
        }
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            synchronized (entries) { entries.remove(token); }
            if (app != null) app.revokeUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }, AGE);
        return true;
    }

    private Entry resolve(Uri uri) {
        final Context context = getContext();
        if (context == null || uri == null || !"content".equals(uri.getScheme())
                || !(context.getPackageName() + SUFFIX).equals(uri.getAuthority())
                || uri.getPathSegments().size() != 1
                || uri.getQuery() != null || uri.getFragment() != null) return null;
        final String token = uri.getPathSegments().get(0);
        if (!TOKEN.matcher(token).matches()) return null;
        final Entry entry;
        synchronized (entries) {
            entry = entries.get(token);
            if (entry == null || entry.expires <= SystemClock.elapsedRealtime()) {
                entries.remove(token);
                return null;
            }
        }
        final File current = allowedFile(context, entry.file);
        if (!entry.file.equals(current)) return null;
        try {
            return entry.matches(Os.stat(current.getPath())) ? entry : null;
        } catch (ErrnoException | RuntimeException ignored) {
            return null;
        }
    }

    private static File allowedFile(Context context, File input) {
        try {
            final File file = input.getCanonicalFile();
            if (!file.isFile()) return null;
            final File data = context.getFilesDir().getCanonicalFile();
            final File cache = context.getCacheDir().getCanonicalFile();
            if (inside(file, data, "local-downloads")
                    || (inside(file, data, "history-v1") && HISTORY.matcher(file.getName()).matches())
                    || inside(file, cache, "open-previews")) return file;
        } catch (IOException | RuntimeException ignored) {
            // Do not surface private paths.
        }
        return null;
    }

    private static boolean inside(File file, File dir, String subdirectory) throws IOException {
        final File expected = new File(dir, subdirectory);
        return expected.equals(expected.getCanonicalFile())
            && file.getPath().startsWith(expected.getPath() + File.separator);
    }

    private static boolean allowedMime(String name, String mime, boolean chooseApp) {
        if (name.length() > 255 || name.indexOf('/') >= 0 || name.indexOf('\\') >= 0
                || name.codePoints().anyMatch(Character::isISOControl)) return false;
        final int dot = name.lastIndexOf('.');
        final String suffix = dot < 0 ? "" : name.substring(dot + 1).toLowerCase(Locale.ROOT);
        switch (suffix) {
        case "pdf": return "application/pdf".equals(mime);
        case "txt": case "log": case "md": case "markdown": case "tsv":
            return "text/plain".equals(mime);
        case "csv": return "text/csv".equals(mime) || "text/plain".equals(mime);
        case "jpg": case "jpeg": return "image/jpeg".equals(mime);
        case "png": return "image/png".equals(mime);
        case "gif": return "image/gif".equals(mime);
        case "webp": return "image/webp".equals(mime);
        case "bmp": return "image/bmp".equals(mime);
        case "tif": case "tiff": return "image/tiff".equals(mime);
        case "mp3": return "audio/mpeg".equals(mime);
        case "m4a": return "audio/mp4".equals(mime);
        case "wav": return "audio/wav".equals(mime);
        case "ogg": case "oga": case "opus": return "audio/ogg".equals(mime);
        case "flac": return "audio/flac".equals(mime);
        case "mp4": return "video/mp4".equals(mime);
        case "webm": return "video/webm".equals(mime);
        case "mov": return "video/quicktime".equals(mime);
        case "zip": return "application/zip".equals(mime);
        case "7z": return "application/x-7z-compressed".equals(mime);
        case "rar": return "application/vnd.rar".equals(mime);
        case "docx": return "application/vnd.openxmlformats-officedocument.wordprocessingml.document".equals(mime);
        case "xlsx": return "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet".equals(mime);
        case "pptx": return "application/vnd.openxmlformats-officedocument.presentationml.presentation".equals(mime);
        case "apk": case "apks": case "xapk":
            return false;
        default: return chooseApp && "application/octet-stream".equals(mime);
        }
    }

    @Override public boolean onCreate() { return true; }
    @Override public String getType(Uri uri) {
        final Entry entry = resolve(uri);
        return entry == null ? null : entry.mime;
    }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        final Entry entry = resolve(uri);
        if (entry == null || !"r".equals(mode)) throw new FileNotFoundException();
        final ParcelFileDescriptor fd = ParcelFileDescriptor.open(entry.file, ParcelFileDescriptor.MODE_READ_ONLY);
        try {
            if (entry.matches(Os.fstat(fd.getFileDescriptor()))) return fd;
        } catch (ErrnoException | RuntimeException ignored) {
            // The file disappeared or was swapped between resolve and open.
        }
        try { fd.close(); } catch (IOException ignored) {}
        throw new FileNotFoundException();
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection, String[] args, String order) {
        final String[] columns = projection != null ? projection
            : new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        final MatrixCursor result = new MatrixCursor(columns, 1);
        final Entry entry = resolve(uri);
        if (entry != null) {
            final Object[] row = new Object[columns.length];
            for (int i = 0; i < columns.length; ++i) {
                if (OpenableColumns.DISPLAY_NAME.equals(columns[i])) row[i] = entry.name;
                else if (OpenableColumns.SIZE.equals(columns[i])) row[i] = entry.file.length();
            }
            result.addRow(row);
        }
        return result;
    }

    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException(); }
    @Override public int update(Uri uri, ContentValues values, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }
    @Override public int delete(Uri uri, String selection, String[] args) { throw new UnsupportedOperationException(); }
}
