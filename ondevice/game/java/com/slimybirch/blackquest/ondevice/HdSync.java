package com.slimybirch.blackquest.ondevice;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.zip.ZipFile;

// textures_hd brought up to the app's lists (hd_map.txt, hd_fnv.txt, hd_ours.txt). Plain java, no android:
// ondevice/scripts/HdSyncTest runs it on the pc. made.txt beside the textures says what each was made from
// ("file pack_file bytes"), as a list that pairs a texture anew left the old one there (newer than the pack, so
// "already done"); its "# lists <hash>" line says which lists it was all finished for, so an app with newer ones, or a
// run cut short, is seen
final class HdSync {
    static final String MADE = "made.txt";
    private static final String LISTS = "# lists ";
    static final long SPARE = 200L << 20;  // storage left free: the game's saves and shader cache need some

    interface Host {
        void say(String line);
        void progress(int done, int total);
        boolean stopped();
    }

    final List<String> map, fnv, ours;
    final String version;

    HdSync(List<String> map, List<String> fnv, List<String> ours) throws IOException {
        this.map = map;
        this.fnv = fnv;
        this.ours = ours;
        try {
            MessageDigest d = MessageDigest.getInstance("SHA-1");
            for (List<String> l : Arrays.asList(map, fnv, ours)) d.update((String.join("\n", l) + "\n\n").getBytes(StandardCharsets.UTF_8));
            StringBuilder sb = new StringBuilder();
            for (byte b : d.digest()) sb.append(String.format("%02x", b & 0xFF));
            version = sb.substring(0, 16);
        } catch (java.security.NoSuchAlgorithmException e) {
            throw new IOException(e);
        }
    }

    // {file's stem, pack file}: ours, then (2026-12-18) portingpete's (tools/hd_fnv.txt: MIT, licenses/portingpete.txt),
    // the pack files ours doesn't convert, as pp-<name>. Never one of ours' names: theirs can't replace one
    List<String[]> pairs() {
        List<String[]> out = HdConvert.readMap(map);
        Set<String> pp = new HashSet<>();
        for (String l : fnv) {
            String[] f = l.split(" ");
            if (l.startsWith("#") || f.length < 3 || !f[1].startsWith("pp-") || !pp.add(f[1])) continue;
            out.add(new String[] {f[1].substring(0, f[1].length() - 5), f[2]});
        }
        return out;
    }

    // everything there for these lists
    boolean current(File dest) {
        return made(dest).containsKey(LISTS + version);
    }

    // converted before (by the headset, or put there by the Builder), but not for these lists
    boolean due(File dest) {
        String[] have = dest.list((d, n) -> n.endsWith(".ktx2"));
        return have != null && have.length > 0 && !current(dest);
    }

    private static Map<String, String> made(File dest) {
        Map<String, String> out = new HashMap<>();
        try {
            for (String l : Files.readAllLines(new File(dest, MADE).toPath(), StandardCharsets.UTF_8)) {
                int sp = l.indexOf(' ');
                if (l.startsWith("#")) out.put(l.trim(), "");
                else if (sp > 0) out.put(l.substring(0, sp), l.substring(sp + 1).trim());
            }
        } catch (IOException | java.io.UncheckedIOException e) {
            // (none yet, or cut short: what isn't known is looked at again)
        }
        return out;
    }

    // from: the pack's folder or its .zip. True when all that the pack has is there
    boolean run(File from, File dest, File cache, int threads, ThreadFactory factory, HdConvert.ImageReader images,
                Host host) throws IOException, InterruptedException {
        dest.mkdirs();
        // what a killed run was writing (HdConvert.write)
        File[] cut = dest.listFiles((d, n) -> n.endsWith(".ktx2.tmp"));
        if (cut != null) for (File f : cut) f.delete();
        // first, so what's done of a run cut short shows already (the loader takes the lines whose file is there)
        lines(new File(dest, "fnv.txt"), fnv);
        lines(new File(dest, "ours.txt"), ours);

        List<String[]> pairs = pairs();
        final Map<String, String> known = made(dest);
        final Map<String, String> now = new java.util.concurrent.ConcurrentHashMap<>();
        for (Map.Entry<String, String> e : known.entrySet())
            if (!e.getKey().startsWith("#")) now.put(e.getKey(), e.getValue());
        final AtomicInteger converted = new AtomicInteger(), skipped = new AtomicInteger(), same = new AtomicInteger(),
                missing = new AtomicInteger(), failed = new AtomicInteger(), done = new AtomicInteger();
        final ZipFile zip = from.isFile() ? new ZipFile(from) : null;
        final Map<String, String> inZip = zip == null ? null : HdChoice.entries(from);
        // (another pack over a finished one: cut short, it isn't finished any more)
        if (current(dest)) lines(new File(dest, MADE), entries(now));
        host.progress(0, pairs.size());
        ExecutorService pool = Executors.newFixedThreadPool(threads, factory);
        for (String[] p : pairs) {
            pool.execute(() -> {
                if (host.stopped()) return;
                String name = p[0] + ".ktx2", entry = zip == null ? null : inZip.get(p[1]);
                File src = zip == null ? new File(from, p[1]) : null, out = new File(dest, name);
                try {
                    if (zip == null ? !src.exists() : entry == null) {
                        missing.incrementAndGet();
                        return;
                    }
                    long time = zip == null ? src.lastModified() : zip.getEntry(entry).getTime();
                    String made = p[1] + " " + (zip == null ? src.length() : zip.getEntry(entry).getSize());
                    if (made.equals(known.get(name)) && out.exists() && out.lastModified() >= time) {
                        skipped.incrementAndGet();
                        return;
                    }
                    long t = System.nanoTime();
                    if (zip != null) src = HdChoice.extract(zip, entry, cache);
                    byte[] data = HdConvert.convertOne(src, HdConvert.CAP, images);
                    // made before made.txt was kept: right already, most of them
                    if (out.length() == data.length && Arrays.equals(Files.readAllBytes(out.toPath()), data)
                            && (out.lastModified() >= time || out.setLastModified(System.currentTimeMillis()))) {
                        same.incrementAndGet();
                    } else {
                        if (dest.getUsableSpace() < data.length + SPARE) throw new IOException("the storage is full");
                        HdConvert.write(out, data);
                        converted.incrementAndGet();
                    }
                    now.put(name, made);
                    long ms = (System.nanoTime() - t) / 1000000;
                    if (ms > 2000) host.say("  " + p[1] + String.format(Locale.US, ": %.1f s", ms / 1000.0));
                } catch (Throwable e) {
                    failed.incrementAndGet();
                    host.say("  " + p[1] + ": " + e);
                } finally {
                    if (zip != null && src != null) src.delete();
                    host.progress(done.incrementAndGet(), pairs.size());
                }
            });
        }
        pool.shutdown();
        while (!pool.awaitTermination(1, TimeUnit.SECONDS)) {
            // (stopped: the queued ones return at once)
        }
        if (zip != null) zip.close();
        host.say(String.format(Locale.US, "HD textures: %d converted, %d already there, %d pack images missing, %d failed",
                converted.get(), skipped.get() + same.get(), missing.get(), failed.get()));
        boolean all = !host.stopped() && failed.get() == 0;
        List<String> text = entries(now);
        if (all) text.add(0, LISTS + version);
        // last: the running game looks at the folder again when this changes (native/vulkan.cpp hd::List)
        lines(new File(dest, MADE), text);
        return all;
    }

    private static List<String> entries(Map<String, String> made) {
        List<String> out = new ArrayList<>();
        for (Map.Entry<String, String> e : new java.util.TreeMap<>(made).entrySet()) out.add(e.getKey() + " " + e.getValue());
        return out;
    }

    private static void lines(File f, List<String> l) throws IOException {
        File tmp = new File(f.getPath() + ".tmp");
        try (FileOutputStream o = new FileOutputStream(tmp)) {
            o.write((String.join("\n", l) + "\n").getBytes(StandardCharsets.UTF_8));
        }
        if (tmp.renameTo(f)) return;
        f.delete();
        if (!tmp.renameTo(f)) throw new IOException("cannot rename " + tmp);
    }
}
