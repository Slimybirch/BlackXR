package com.slimybirch.blackquest;

import android.content.Context;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.system.Os;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

// The disc image the player chose with Android's file picker, read where it lies, in any folder (user 2026-12-22; the
// idea from blackVR, MIT, Daniele Pusceddu, which keeps the picker's uri). Its path is kept instead, in
// files/disc_path.txt: the launcher's build, the grips and native/game_files.cpp all open paths, and all files access
// reads any of them. It comes before the Black folders; once it's gone those are looked in as ever.
public final class DiscChoice {
    private static final String TAG = "BlackDisc";

    private static File file(Context ctx) {
        File own = ctx.getExternalFilesDir(null);
        return own == null ? null : new File(own, "disc_path.txt");
    }

    // the path chosen, there or not; null with none
    public static String saved(Context ctx) {
        File f = file(ctx);
        if (f == null || !f.isFile()) return null;
        try {
            String s = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8).trim();
            return s.isEmpty() ? null : s;
        } catch (IOException e) {
            return null;
        }
    }

    // the chosen image if it can be read now, else null
    public static File get(Context ctx) {
        String s = saved(ctx);
        if (s == null) return null;
        File f = new File(s);
        return f.isFile() && f.canRead() ? f : null;
    }

    static boolean save(Context ctx, File iso) {
        File f = file(ctx);
        if (f == null) return false;
        try (FileOutputStream o = new FileOutputStream(f)) {
            o.write((iso.getPath() + "\n").getBytes(StandardCharsets.UTF_8));
            return true;
        } catch (IOException e) {
            Log.w(TAG, "choice not saved", e);
            return false;
        }
    }

    // the picked file's own path, or null where it has none this app can read (a cloud drive, no all files access)
    public static File resolve(Context ctx, Uri uri) {
        List<String> tries = new ArrayList<>();
        long size = -1;
        try (ParcelFileDescriptor pfd = ctx.getContentResolver().openFileDescriptor(uri, "r")) {
            if (pfd == null) return null;
            size = pfd.getStatSize();
            tries.add(Os.readlink("/proc/self/fd/" + pfd.getFd()));
        } catch (Exception e) {
            Log.i(TAG, "no path from the open file: " + e);
        }
        try {
            tries.add(DocumentsContract.getDocumentId(uri));
        } catch (Exception e) {
            // not a document's uri
        }
        for (String t : tries) {
            String path = pathOf(t);
            if (path == null) continue;
            File f = new File(path);
            // the same file: a path that only looks right has another size
            if (f.isFile() && f.canRead() && (size < 0 || f.length() == size)) return f;
        }
        Log.i(TAG, "no readable path for the picked file: " + tries);
        return null;
    }

    // a path or a storage document's id as a path under /storage: "primary:Download/a.iso", "1A2B-3C4D:a.iso",
    // "raw:/storage/...", "/mnt/user/0/emulated/0/..."; null for any other
    public static String pathOf(String s) {
        if (s == null) return null;
        if (s.startsWith("raw:")) s = s.substring(4);
        if (s.startsWith("/storage/")) return s;
        for (String mnt : new String[] {"/mnt/user/0/", "/mnt/pass_through/0/"})
            if (s.startsWith(mnt)) return "/storage/" + s.substring(mnt.length());
        if (s.startsWith("/data/media/")) return "/storage/emulated/" + s.substring(12);
        int colon = s.indexOf(':');
        if (colon <= 0 || colon + 1 == s.length() || s.startsWith("/")) return null;
        String volume = s.substring(0, colon), rest = s.substring(colon + 1);
        if (volume.equals("primary")) return "/storage/emulated/0/" + rest;
        return volume.matches("[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}") ? "/storage/" + volume + "/" + rest : null;
    }

    private DiscChoice() {}
}
