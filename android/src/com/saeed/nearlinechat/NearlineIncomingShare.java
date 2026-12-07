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
import java.util.ArrayList;
import java.nio.charset.StandardCharsets;
import java.util.HashSet;
import java.util.Locale;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

import org.json.JSONArray;
import org.json.JSONObject;

/** Copies Android-granted streams to private cache; never sends or selects a contact. */
public final class NearlineIncomingShare {
    private static final long FILE_LIMIT = 128L * 1024 * 1024;
    private static final long CACHE_LIMIT = 256L * 1024 * 1024;
    private static final long MAX_AGE = 24L * 60 * 60 * 1000;
    private static final AtomicBoolean pruneOnFirstImport = new AtomicBoolean(true);
    private static final AtomicBoolean copying = new AtomicBoolean();
    private static final AtomicReference<String> result = new AtomicReference<>();

    public static String take() {
        return result.getAndSet(null);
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
        if (!copying.compareAndSet(false, true)) return;
        if (result.get() != null) { copying.set(false); return; }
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
                    if (!allowed(app, uri) || !dedupe.add(uri)) throw new IllegalArgumentException();
                    uris.add(uri);
                }
            }
            if (uris.isEmpty()) {
                if (multi) {
                    final ArrayList<?> list = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
                    if (list == null || list.size() > 10) throw new IllegalArgumentException();
                    for (Object entry : list) {
                        if (!(entry instanceof Uri) || !allowed(app, (Uri) entry) || !dedupe.add((Uri) entry))
                            throw new IllegalArgumentException();
                        uris.add((Uri) entry);
                    }
                } else {
                    final Object stream = intent.getParcelableExtra(Intent.EXTRA_STREAM);
                    if (stream == null && "text/plain".equals(type)) {
                        CharSequence value = intent.getCharSequenceExtra(Intent.EXTRA_TEXT);
                        if (value == null && clip != null && clip.getItemCount() == 1)
                            value = clip.getItemAt(0).getText();
                        if (value == null || value.length() > 2000) throw new IllegalArgumentException();
                        final String plain = value.toString().trim();
                        if (plain.isEmpty() || plain.getBytes(StandardCharsets.UTF_8).length > 3072)
                            throw new IllegalArgumentException();
                        result.set("{\"text\":" + JSONObject.quote(plain) + "}");
                        copying.set(false);
                        return;
                    }
                    if (!(stream instanceof Uri) || !allowed(app, (Uri) stream)) throw new IllegalArgumentException();
                    uris.add((Uri) stream);
                }
            }
            if (uris.isEmpty() || (!multi && uris.size() != 1)) throw new IllegalArgumentException();
        } catch (RuntimeException badIntent) {
            result.set("unsupported");
            copying.set(false);
            return;
        } finally {
            intent.setClipData(null);
            intent.removeExtra(Intent.EXTRA_STREAM);
        }
        new Thread(() -> copy(app, uris, type), "nearline-share-import").start();
    }

    private static String displayName(Context app, Uri uri) {
        String name = null;
        try (Cursor cursor = app.getContentResolver().query(uri,
                 new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) name = cursor.getString(0);
        } catch (RuntimeException ignored) {
            // File content may still be readable when optional metadata is not.
        }
        if (name == null) return "Attachment";
        name = name.replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "_").trim();
        if (name.length() > 150) name = name.substring(0, 150);
        if (name.isEmpty() || name.equals(".") || name.equals("..")) return "Attachment";
        return name;
    }

    private static void copy(Context app, ArrayList<Uri> uris, String intentType) {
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
        final ArrayList<File> made = new ArrayList<>();
        final ArrayList<File> holders = new ArrayList<>();
        try {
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
                String type = app.getContentResolver().getType(uri);
                if (type == null) type = intentType;
                final boolean image = type != null && type.toLowerCase(Locale.ROOT).startsWith("image/");
                staged.put(new JSONObject().put("path", copy.getAbsolutePath())
                    .put("name", copy.getName()).put("size", count).put("image", image));
            }
            result.set(staged.toString());
        } catch (Exception unreadable) {
            for (File file : made) file.delete();
            for (File folder : holders) folder.delete();
            result.set(unreadable instanceof IllegalArgumentException ? "limit" : "unavailable");
        } finally {
            copying.set(false);
        }
    }

    private NearlineIncomingShare() {}
}
