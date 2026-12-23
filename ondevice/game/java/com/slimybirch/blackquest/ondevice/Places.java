package com.slimybirch.blackquest.ondevice;

import android.content.Context;
import android.os.Build;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;

import com.slimybirch.blackquest.DiscChoice;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

// where the player's files are looked for, as native/game_files.cpp does: the shared Black folder, the Black folder on
// each SD card or USB drive, each with its assets folder, and the app's own assets folder
final class Places {
    static final String SHARED = "Black";

    static List<File> blackFolders(Context ctx) {
        List<File> out = new ArrayList<>();
        out.add(new File(Environment.getExternalStorageDirectory(), SHARED));
        StorageManager sm = ctx.getSystemService(StorageManager.class);
        if (sm != null && Build.VERSION.SDK_INT >= 30) {
            for (StorageVolume v : sm.getStorageVolumes()) {
                File root = v.getDirectory();
                if (v.isPrimary() || root == null || !Environment.MEDIA_MOUNTED.equals(v.getState())) continue;
                out.add(new File(root, SHARED));
            }
        }
        return out;
    }

    // the image the player chose (a file, first), then the folders a default.xbe or a disc image may be in
    static List<File> gameFolders(Context ctx) {
        List<File> out = new ArrayList<>();
        File chosen = DiscChoice.get(ctx);
        if (chosen != null) out.add(chosen);
        for (File b : blackFolders(ctx)) {
            out.add(b);
            out.add(new File(b, "assets"));
        }
        File own = ctx.getExternalFilesDir(null);
        if (own != null) out.add(new File(own, "assets"));
        return out;
    }

    // the disc (or a default.xbe) the game would be read from, null with none there
    static File findGame(Context ctx) {
        for (File d : gameFolders(ctx)) {
            if (d.isFile()) return d;
            File[] list = d.listFiles();
            if (list == null) continue;
            for (File f : list) {
                String n = f.getName().toLowerCase(Locale.US);
                if (f.isFile() && (n.equals("default.xbe") || n.endsWith(".iso"))) return f;
            }
        }
        return null;
    }

    static boolean hasAccess() {
        return Build.VERSION.SDK_INT < 30 || Environment.isExternalStorageManager();
    }
}
