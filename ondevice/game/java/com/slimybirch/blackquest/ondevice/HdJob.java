package com.slimybirch.blackquest.ondevice;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

// the HD Reimagined pack, found in a Black folder, converted into textures_hd beside the game's settings (the
// loader's folder, native/vulkan.cpp) by HdSync. Done files are skipped, so a stopped run goes on where it was
final class HdJob extends Job {
    private final boolean behind;  // the game is running: few threads, at the back

    HdJob(Context ctx) {
        this(ctx, false);
    }

    HdJob(Context ctx, boolean behind) {
        super(ctx, "hd-textures");
        this.behind = behind;
    }

    static File outDir(Context ctx) {
        return new File(ctx.getExternalFilesDir(null), "textures_hd");
    }

    // a folder of the pack's images under a Black folder, up to 3 folders down (the pack's own folder, renamed or not)
    // (the one the player chose first, HdChoice: that may be a .zip)
    static File findPack(Context ctx) {
        File chosen = HdChoice.get(ctx);
        if (chosen != null) return chosen;
        for (File black : Places.blackFolders(ctx)) {
            File hit = search(black, 3);
            if (hit != null) return hit;
        }
        return null;
    }

    static File search(File dir, int depth) {
        File[] kids = dir.listFiles(File::isDirectory);
        if (kids == null) return null;
        for (File k : kids) {
            if (k.getName().equalsIgnoreCase("SLUS-21376") || k.getName().equalsIgnoreCase("replacements")) {
                File r = HdConvert.findReplacements(k.getParentFile());
                if (r != null) return r;
            }
        }
        if (depth == 0) return null;
        for (File k : kids) {
            File r = search(k, depth - 1);
            if (r != null) return r;
        }
        return null;
    }

    @Override
    boolean work() throws Exception {
        status("Looking for the HD texture pack");
        File dir = findPack(ctx);
        if (dir == null) {
            say("FAILED: no HD Reimagined pack (a folder with SLUS-21376/replacements and its .dds files) under "
                    + Places.blackFolders(ctx) + ": press Choose the HD pack in the launcher");
            return false;
        }
        say("pack images: " + dir);
        int threads = Math.max(1, Math.min(behind ? 2 : Runtime.getRuntime().availableProcessors(),
                (int) ((memKb("MemAvailable") / 1024 - 512) / 256)));
        HdSync sync = lists(ctx);
        unit = "textures converted";
        status("Converting " + sync.pairs().size() + " HD textures (" + threads + " threads)");
        // the game turns them on in VR SETTINGS > TEXTURES > HD PACK
        return sync.run(dir, outDir(ctx), ctx.getCacheDir(), threads, r -> new Thread(() -> {
            if (behind) android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
            r.run();
        }, "hd"), HdJob::readPng, new HdSync.Host() {
            @Override
            public void say(String line) {
                HdJob.this.say(line);
            }

            @Override
            public void progress(int done, int total) {
                progressTotal = total;
                progressDone = done;
                status = "HD textures: " + done + " / " + total;
            }

            @Override
            public boolean stopped() {
                return stopRequested;
            }
        });
    }

    private static HdSync lists;  // (the app's own: they don't change while it runs)

    static synchronized HdSync lists(Context ctx) throws IOException {
        if (lists == null) lists = new HdSync(asset(ctx, "hd_map.txt"), asset(ctx, "hd_fnv.txt"), asset(ctx, "hd_ours.txt"));
        return lists;
    }

    // textures from before, and this app's lists newer than them (or their run cut short)
    static boolean due(Context ctx) {
        try {
            return lists(ctx).due(outDir(ctx));
        } catch (IOException e) {
            return false;
        }
    }

    private static List<String> asset(Context ctx, String name) throws IOException {
        List<String> out = new ArrayList<>();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(ctx.getAssets().open(name), StandardCharsets.UTF_8))) {
            for (String l; (l = r.readLine()) != null; ) out.add(l);
        }
        return out;
    }

    // RGBA as System.Drawing gives it to the pc converter: not premultiplied
    static byte[] readPng(File f, int[] size) throws IOException {
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inPremultiplied = false;
        o.inPreferredConfig = Bitmap.Config.ARGB_8888;
        o.inScaled = false;
        Bitmap b = BitmapFactory.decodeFile(f.getPath(), o);
        if (b == null) throw new IOException("cannot decode " + f.getName());
        int w = b.getWidth(), h = b.getHeight();
        int[] argb = new int[w * h];
        b.getPixels(argb, 0, w, 0, 0, w, h);
        b.recycle();
        byte[] px = new byte[w * h * 4];
        for (int i = 0; i < argb.length; i++) {
            int c = argb[i];
            px[i * 4] = (byte) (c >> 16);
            px[i * 4 + 1] = (byte) (c >> 8);
            px[i * 4 + 2] = (byte) c;
            px[i * 4 + 3] = (byte) (c >>> 24);
        }
        size[0] = w;
        size[1] = h;
        return px;
    }
}
