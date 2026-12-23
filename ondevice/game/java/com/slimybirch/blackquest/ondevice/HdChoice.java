package com.slimybirch.blackquest.ondevice;

import android.content.Context;
import android.net.Uri;
import android.provider.DocumentsContract;

import com.slimybirch.blackquest.DiscChoice;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

// The HD pack the player chose, a folder anywhere or the .zip as downloaded (user 2026-12-23), its path kept in
// files/hd_path.txt as DiscChoice keeps the disc's. Looked in before the Black folders; gone, those are used as ever.
final class HdChoice {
    private static File file(Context ctx) {
        File own = ctx.getExternalFilesDir(null);
        return own == null ? null : new File(own, "hd_path.txt");
    }

    // what was chosen, there or not; null with none
    static File saved(Context ctx) {
        File f = file(ctx);
        if (f == null || !f.isFile()) return null;
        try {
            String s = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).trim();
            return s.isEmpty() ? null : new File(s);
        } catch (IOException e) {
            return null;
        }
    }

    // null when kept, else what to tell the player
    static String choose(Context ctx, Uri uri, boolean folder) {
        File f;
        if (folder) {
            String path;
            try {
                path = DiscChoice.pathOf(DocumentsContract.getTreeDocumentId(uri));
            } catch (Exception e) {
                path = null;
            }
            f = path == null ? null : new File(path);
        } else {
            f = DiscChoice.resolve(ctx, uri);
        }
        if (f == null || !f.canRead()) return "That place can't be read. Copy the pack to the headset's own storage first.";
        if (images(f) == null)
            return folder ? "No HD pack in that folder: choose the one with SLUS-21376 in it."
                    : "No HD pack in that file. It has to be a .zip (unpack a .rar or .7z first, then choose its folder).";
        File to = file(ctx);
        if (to == null) return "The choice couldn't be saved.";
        try (FileOutputStream o = new FileOutputStream(to)) {
            o.write((f.getPath() + "\n").getBytes(StandardCharsets.UTF_8));
        } catch (IOException e) {
            return "The choice couldn't be saved: " + e.getMessage();
        }
        return null;
    }

    // the chosen pack's images: their folder or the zip; null with none there now
    static File get(Context ctx) {
        File f = saved(ctx);
        return f == null ? null : images(f);
    }

    private static File images(File f) {
        if (f.isDirectory()) {
            File r = HdConvert.findReplacements(f);
            return r != null ? r : HdJob.search(f, 3);
        }
        return f.isFile() && !entries(f).isEmpty() ? f : null;
    }

    private static String listed = "";
    private static Map<String, String> list = Collections.emptyMap();

    // a zip's images: the pack's file name (as hd_map.txt has it) -> the entry's; read once a file (asked each second)
    static synchronized Map<String, String> entries(File zip) {
        String key = zip.getPath() + ":" + zip.length() + ":" + zip.lastModified();
        if (key.equals(listed)) return list;
        Map<String, String> out = new HashMap<>();
        boolean pack = false;
        try (ZipFile z = new ZipFile(zip)) {
            for (ZipEntry e : Collections.list(z.entries())) {
                String n = e.getName().replace('\\', '/');
                int at = n.lastIndexOf("replacements/");
                if (e.isDirectory() || at < 0) continue;
                pack |= n.toLowerCase(Locale.ROOT).endsWith(".dds");
                out.put(n.substring(at + 13), e.getName());
            }
        } catch (IOException | IllegalArgumentException e) {
            // (not a zip, or cut short)
        }
        listed = key;
        list = pack ? out : Collections.emptyMap();
        return list;
    }

    // one image out of the zip, under its own name's ending, for the converter; the caller deletes it
    static File extract(ZipFile z, String entry, File dir) throws IOException {
        File out = File.createTempFile("hdpack", entry.substring(entry.lastIndexOf('.')), dir);
        try (InputStream in = z.getInputStream(z.getEntry(entry)); FileOutputStream o = new FileOutputStream(out)) {
            byte[] b = new byte[1 << 16];
            for (int n; (n = in.read(b)) > 0; ) o.write(b, 0, n);
        } catch (IOException e) {
            out.delete();
            throw e;
        }
        return out;
    }

    private HdChoice() {}
}
