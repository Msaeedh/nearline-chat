package com.saeed.nearlinechat;

import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.Locale;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import org.json.JSONArray;
import org.json.JSONObject;

/** Copies Android-granted streams to private cache; never sends or selects a contact. */
public final class NearlineIncomingShare {
    private static final long FILE_LIMIT = 128L * 1024 * 1024;
    private static final long CACHE_LIMIT = 256L * 1024 * 1024;
    private static final long MAX_AGE = 24L * 60 * 60 * 1000;
    private static final AtomicBoolean pruneOnFirstImport = new AtomicBoolean(true);
    private static final int MAX_PENDING = 4;
    private static final Object lock = new Object();
    private static final ArrayDeque<String> results = new ArrayDeque<>();
    private static final ExecutorService worker = Executors.newSingleThreadExecutor(
        work -> new Thread(work, "nearline-share-import"));
    // Includes accepted imports still copying as well as unread results.
    private static int pending;
    private static boolean overflow;

    public static String take() {
        synchronized (lock) {
            final String next = results.pollFirst();
            if (next != null) {
                --pending;
                return next;
            }
            if (pending == 0 && overflow) {
                overflow = false;
                return "busy";
            }
            return null;
        }
    }

    private static boolean reserve() {
        synchronized (lock) {
            if (pending >= MAX_PENDING || overflow) {
                overflow = true;
                return false;
            }
            ++pending;
            return true;
        }
    }

    private static void publish(String outcome) {
        synchronized (lock) {
            results.addLast(outcome);
        }
    }

    private static void publishLater(String outcome) {
        worker.execute(() -> publish(outcome));
    }

    private static boolean allowed(Context app, Uri uri) {
        if (uri == null || !"content".equals(uri.getScheme()) || uri.toString().length() > 8192) return false;
        final String authority = uri.getAuthority();
        return authority != null && !authority.equals(app.getPackageName())
            && !authority.startsWith(app.getPackageName() + ".");
    }

    static void stage(Context app, Intent intent) {
        if (app == null || intent == null) return;
        final boolean multi = Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction());
        if (!multi && !Intent.ACTION_SEND.equals(intent.getAction())) return;
        // Never restage on Activity recreation. The OS keeps its read grant
        // while this activity owns the incoming share; the worker copies it now.
        intent.setAction(null);
        if (!reserve()) {
            intent.setClipData(null);
            intent.removeExtra(Intent.EXTRA_STREAM);
            return;
        }
        final ArrayList<Uri> uris = new ArrayList<>();
        final HashSet<Uri> dedupe = new HashSet<>();
        final String type = intent.getType();
        try {
            final ClipData clip = intent.getClipData();
            if (clip != null) {
                if (clip.getItemCount() > 10) throw new IllegalArgumentException();
                for (int i = 0; i < clip.getItemCount(); ++i) {
                    final Uri uri = clip.getItemAt(i).getUri();
                    if (uri == null && !multi && clip.getItemCount() == 1 && "text/plain".equals(type)) continue;
                    if (!allowed(app, uri)) throw new IllegalArgumentException();
                    if (dedupe.add(uri)) uris.add(uri);
                }
            }
            if (uris.isEmpty()) {
                if (multi) {
                    final ArrayList<?> list = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
                    if (list == null || list.size() > 10) throw new IllegalArgumentException();
                    for (Object entry : list) {
                        if (!(entry instanceof Uri) || !allowed(app, (Uri) entry))
                            throw new IllegalArgumentException();
                        if (dedupe.add((Uri) entry)) uris.add((Uri) entry);
                    }
                } else {
                    final Object stream = intent.getParcelableExtra(Intent.EXTRA_STREAM);
                    if (stream == null && "text/plain".equals(type)) {
                        CharSequence value = intent.getCharSequenceExtra(Intent.EXTRA_TEXT);
                        if (value == null && clip != null && clip.getItemCount() == 1)
                            value = clip.getItemAt(0).getText();
                        if (value == null || value.length() > 256 * 1024) throw new IllegalArgumentException();
                        final String plain = value.toString().trim();
                        if (plain.isEmpty() || plain.getBytes(StandardCharsets.UTF_8).length > 256 * 1024)
                            throw new IllegalArgumentException();
                        publishLater("{\"text\":" + JSONObject.quote(plain) + "}");
                        return;
                    }
                    if (!(stream instanceof Uri) || !allowed(app, (Uri) stream)) throw new IllegalArgumentException();
                    uris.add((Uri) stream);
                }
            }
            if (uris.isEmpty() || (!multi && uris.size() != 1)) throw new IllegalArgumentException();
        } catch (RuntimeException badIntent) {
            publishLater("unsupported");
            return;
        } finally {
            intent.setClipData(null);
            intent.removeExtra(Intent.EXTRA_STREAM);
        }
        worker.execute(() -> publish(copy(app, uris, type)));
    }

    private static String displayName(Context app, Uri uri) {
        String name = null;
        try (Cursor cursor = app.getContentResolver().query(uri,
                 new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) name = cursor.getString(0);
        } catch (RuntimeException ignored) {
            // File content may still be readable when optional metadata is not.
        }
        return cacheName(name);
    }

    static String cacheName(String filename) {
        if (filename == null) return "Attachment";
        String name = filename.replaceAll("[\\p{Cntrl}\\p{Zl}\\p{Zp}\\\\/:*?\"<>|]", "_")
            .replaceAll("[\\p{Cf}&&[^\u200c\u200d]]", "_")
            .replaceAll("^[\\p{Zs}]+|[\\p{Zs}.]+$", "");
        if (name.isEmpty() || name.equals(".")) return "Attachment";

        // Limit UTF-8 bytes as well as Java characters (e.g. Persian names or
        // emoji can otherwise hit Android's 255-byte filesystem name limit).
        final int dot = name.lastIndexOf('.');
        final String suffix = dot > 0 && name.substring(dot).matches("\\.[a-zA-Z0-9]{1,10}")
            ? name.substring(dot) : "";
        final String stem = name.substring(0, name.length() - suffix.length());
        final StringBuilder clipped = new StringBuilder();
        int bytes = suffix.length();
        for (int i = 0; i < stem.length();) {
            final int point = stem.codePointAt(i);
            final int chars = Character.charCount(point);
            final int width = point < 0x80 ? 1 : point < 0x800 ? 2 : point < 0x10000 ? 3 : 4;
            if (clipped.length() + suffix.length() + chars > 150 || bytes + width > 240) break;
            clipped.appendCodePoint(point);
            i += chars;
            bytes += width;
        }
        name = (clipped + suffix).replaceAll("[\\p{Zs}.]+$", "");
        return name.isEmpty() ? "Attachment" : name;
    }

    private static String copy(Context app, ArrayList<Uri> uris, String intentType) {
        final ArrayList<File> made = new ArrayList<>();
        final ArrayList<File> holders = new ArrayList<>();
        try {
            return copyFiles(app, uris, intentType, made, holders);
        } catch (Exception unreadable) {
            for (File file : made) file.delete();
            for (File folder : holders) folder.delete();
            return unreadable instanceof IllegalArgumentException ? "limit" : "unavailable";
        }
    }

    private static String copyFiles(Context app, ArrayList<Uri> uris, String intentType,
                                    ArrayList<File> made, ArrayList<File> holders) throws Exception {
        final File root = new File(app.getCacheDir(), "incoming-share");
        final File[] dirs = root.listFiles();
        long occupied = 0;
        final boolean prune = pruneOnFirstImport.getAndSet(false);
        if (dirs != null) {
            final long now = System.currentTimeMillis();
            for (File folder : dirs) {
                final File[] files = folder.listFiles();
                if (files == null) continue;
                if (prune && now - folder.lastModified() > MAX_AGE) {
                    for (File f : files) f.delete();
                    folder.delete();
                } else {
                    for (File f : files) occupied += f.length();
                }
            }
        }
        if (!root.isDirectory() && !root.mkdirs()) throw new IllegalStateException();
        final JSONArray staged = new JSONArray();
        for (Uri uri : uris) {
            final File holder = new File(root, UUID.randomUUID().toString());
            if (!holder.mkdir()) throw new IllegalStateException();
            holders.add(holder);
            final File copy = new File(holder, displayName(app, uri));
            made.add(copy);
            long count = 0;
            try (InputStream input = app.getContentResolver().openInputStream(uri);
                    FileOutputStream output = new FileOutputStream(copy)) {
                if (input == null) throw new IllegalStateException();
                final byte[] buffer = new byte[64 * 1024];
                int read;
                while ((read = input.read(buffer)) != -1) {
                    if (read == 0) throw new IllegalStateException();
                    if (count + read > FILE_LIMIT || occupied + read > CACHE_LIMIT)
                        throw new IllegalArgumentException();
                    output.write(buffer, 0, read);
                    count += read;
                    occupied += read;
                }
                if (count == 0) throw new IllegalArgumentException();
            }
            String type = intentType;
            try {
                final String providerType = app.getContentResolver().getType(uri);
                if (providerType != null) type = providerType;
            } catch (RuntimeException ignored) {
                // Optional MIME metadata must not discard an otherwise readable file.
            }
            final boolean image = type != null && type.toLowerCase(Locale.ROOT).startsWith("image/");
            staged.put(new JSONObject().put("path", copy.getAbsolutePath())
                .put("name", copy.getName()).put("size", count).put("image", image));
        }
        return staged.toString();
    }

    private NearlineIncomingShare() {}
}
