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
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.zip.ZipFile;

// the HD Reimagined pack, found in a Black folder, converted into textures_hd beside the game's settings (the
// loader's folder, native/vulkan.cpp). Done files are skipped, so a stopped run goes on where it was
final class HdJob extends Job {
    HdJob(Context ctx) {
        super(ctx, "hd-textures");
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
        List<String> lines = new ArrayList<>();
        try (BufferedReader r = new BufferedReader(new InputStreamReader(ctx.getAssets().open("hd_map.txt"),
                StandardCharsets.UTF_8))) {
            for (String l; (l = r.readLine()) != null; ) lines.add(l);
        }
        List<String[]> pairs = HdConvert.readMap(lines);
        // (2026-12-18) portingpete's list (tools/hd_fnv.txt: MIT, licenses/portingpete.txt): the pack files ours
        // doesn't convert, as pp-<name>.ktx2; the loader reads fnv.txt and ours.txt beside them (copied below)
        java.util.Set<String> pp = new java.util.HashSet<>();
        for (String l : asset("hd_fnv.txt")) {
            String[] f = l.split(" ");
            if (l.startsWith("#") || f.length < 3 || !f[1].startsWith("pp-") || !pp.add(f[1])) continue;
            pairs.add(new String[] {f[1].substring(0, f[1].length() - 5), f[2]});
        }
        File dest = outDir(ctx);
        dest.mkdirs();
        unit = "textures converted";
        progressTotal = pairs.size();
        progressDone = 0;
        AtomicInteger converted = new AtomicInteger(), skipped = new AtomicInteger(), missing = new AtomicInteger(),
                failed = new AtomicInteger();
        int threads = Math.max(1, Math.min(Runtime.getRuntime().availableProcessors(),
                (int) ((memKb("MemAvailable") / 1024 - 512) / 256)));
        status("Converting " + pairs.size() + " HD textures (" + threads + " threads)");
        HdConvert.ImageReader images = HdJob::readPng;
        final ZipFile zip = dir.isFile() ? new ZipFile(dir) : null;
        final Map<String, String> inZip = zip == null ? null : HdChoice.entries(dir);
        final File cache = ctx.getCacheDir();
        ExecutorService pool = Executors.newFixedThreadPool(threads);
        for (String[] p : pairs) {
            pool.execute(() -> {
                if (stopRequested) return;
                File src = zip == null ? new File(dir, p[1]) : null, out = new File(dest, p[0] + ".ktx2");
                String entry = zip == null ? null : inZip.get(p[1]);
                try {
                    if (zip == null ? !src.exists() : entry == null) {
                        missing.incrementAndGet();
                    } else if (out.exists() && out.lastModified() >= (zip == null ? src.lastModified()
                            : zip.getEntry(entry).getTime())) {
                        skipped.incrementAndGet();
                    } else {
                        long t = System.nanoTime();
                        if (zip != null) src = HdChoice.extract(zip, entry, cache);
                        HdConvert.write(out, HdConvert.convertOne(src, HdConvert.CAP, images));
                        converted.incrementAndGet();
                        long ms = (System.nanoTime() - t) / 1000000;
                        if (ms > 2000) say("  " + p[1] + ": " + secs(ms));
                    }
                } catch (Throwable e) {
                    failed.incrementAndGet();
                    say("  " + p[1] + ": " + e);
                } finally {
                    if (zip != null && src != null) src.delete();
                }
                stepDone();
                status = "HD textures: " + progressDone + " / " + progressTotal;
            });
        }
        pool.shutdown();
        while (!pool.awaitTermination(1, TimeUnit.SECONDS)) {
            // (stopRequested: the queued ones return at once)
        }
        if (zip != null) zip.close();
        say(String.format(Locale.US, "HD textures: %d converted, %d already there, %d pack images missing, %d failed",
                converted.get(), skipped.get(), missing.get(), failed.get()));
        if (stopRequested) return false;
        for (String[] t : new String[][] {{"hd_fnv.txt", "fnv.txt"}, {"hd_ours.txt", "ours.txt"}})
            java.nio.file.Files.write(new File(dest, t[1]).toPath(), asset(t[0]), StandardCharsets.UTF_8);
        // the game turns them on in VR SETTINGS > TEXTURES > HD PACK
        return failed.get() == 0;
    }

    private List<String> asset(String name) throws IOException {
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
