package com.slimybirch.blackquest.ondevice;

import android.content.Context;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

// the game built on the headset: the player's xbe recompiled to C++ (xbe_recomp), every partition compiled (clang),
// then linked with the host the apk carries prebuilt (hostkit/libblackhost.a, the same sources and flags as the pc
// build's libmain.so) into files/game/libmain.so, which BlackActivity loads. The tools run from nativeLibraryDir
final class GameBuilder extends Job {
    // the us xbe's sha1 with its certificate's region/media patch undone (tools/xbe_sha1.py, CertSha1)
    static final String US_SHA1 = "c5bfed25449c8212d7a976f15246e87ead57713f";

    final boolean clean;
    final int jobsWanted;  // 0: one per core, fewer when memory is short

    private final File tc, build, gen, obj, libDir;

    GameBuilder(Context ctx, boolean clean, int jobs) {
        super(ctx, "game-build");
        this.clean = clean;
        this.jobsWanted = jobs;
        File files = ctx.getFilesDir();
        tc = new File(files, "tc");
        build = new File(files, "build");
        gen = new File(build, "generated/game");
        obj = new File(build, "obj");
        libDir = new File(ctx.getApplicationInfo().nativeLibraryDir);
    }

    // ---------------------------------------------------------------- the built game

    static File gameDir(Context ctx) {
        return new File(ctx.getFilesDir(), "game");
    }

    static File library(Context ctx) {
        return new File(gameDir(ctx), "libmain.so");
    }

    // the toolchain's version: a hash of assets/toolchain.zip, which holds the host kit, so a new apk with another
    // host means a new build
    static String toolchainVersion(Context ctx) {
        try (InputStream in = ctx.getAssets().open("toolchain.ver")) {
            return new String(in.readAllBytes(), StandardCharsets.UTF_8).trim();
        } catch (IOException e) {
            return "";
        }
    }

    // a libmain.so built by this apk's toolchain and host
    static boolean ready(Context ctx) {
        File stamp = new File(gameDir(ctx), "stamp");
        if (!library(ctx).isFile() || !stamp.isFile()) return false;
        try {
            return readText(stamp).split(" ")[0].equals(toolchainVersion(ctx));
        } catch (IOException e) {
            return false;
        }
    }

    // ---------------------------------------------------------------- run

    @Override
    boolean work() throws Exception {
        say("options: " + (clean ? "from scratch" : "resume") + ", jobs " + (jobsWanted > 0 ? jobsWanted : "auto"));
        if (clean) {
            status("Removing the earlier build");
            deleteTree(build);
        }
        build.mkdirs();
        long t = System.currentTimeMillis();
        status("Unpacking the compiler");
        unpack();
        say("step unpack: " + secs(System.currentTimeMillis() - t));

        t = System.currentTimeMillis();
        status("Checking the compiler runs");
        if (!checkTools()) return false;
        say("step tools: " + secs(System.currentTimeMillis() - t));

        t = System.currentTimeMillis();
        status("Finding the game (default.xbe or the disc image)");
        Xbe xbe = findXbe();
        if (xbe == null) return false;
        say("step xbe: " + secs(System.currentTimeMillis() - t));
        if (stopRequested) return false;

        t = System.currentTimeMillis();
        status("Recompiling the game's code to C++");
        if (!recompile(xbe)) return false;
        long recompMs = System.currentTimeMillis() - t;
        say("step recompile: " + secs(recompMs));
        if (stopRequested) return false;

        t = System.currentTimeMillis();
        if (!compileAll()) return false;
        long compileMs = System.currentTimeMillis() - t;
        say("step compile: " + secs(compileMs));
        if (stopRequested) return false;

        t = System.currentTimeMillis();
        status("Linking the game");
        File so = new File(build, "libmain.so");
        if (!link(so)) return false;
        long linkMs = System.currentTimeMillis() - t;
        say("step link: " + secs(linkMs));

        // in place only once whole; the stamp last, so a stop between never leaves a half game marked built
        File dir = gameDir(ctx);
        dir.mkdirs();
        new File(dir, "stamp").delete();
        File lib = library(ctx);
        lib.delete();
        if (!so.renameTo(lib)) throw new IOException("cannot move " + so + " to " + lib);
        writeText(new File(dir, "stamp"), toolchainVersion(ctx) + " " + xbe.sha + "\n");
        // the off hand's grips from the disc's animations (GripExtractor: its failure only logs, the game stands)
        status("Reading the hands' grips from the game's animations");
        File own = ctx.getExternalFilesDir(null);
        if (own != null) GripExtractor.run(Places.gameFolders(ctx), new File(own, "vr_grips_disc.bin"), this::say);
        // the sources and objects (some 200 MB) go; a rebuild recompiles in a few minutes
        deleteTree(build);
        say(String.format(Locale.US, "SUMMARY recompile %s, compile %s, link %s, total %s; %s %d KB", secs(recompMs),
                secs(compileMs), secs(linkMs), secs(recompMs + compileMs + linkMs), lib, lib.length() >> 10));
        return true;
    }

    // ---------------------------------------------------------------- toolchain

    // assets/toolchain.zip into files/tc, once per version of it
    private void unpack() throws IOException {
        String ver = toolchainVersion(ctx);
        File stampFile = new File(tc, ".ver");
        if (stampFile.exists() && readText(stampFile).trim().equals(ver)) {
            say("toolchain " + ver + " already unpacked");
            return;
        }
        deleteTree(tc);
        tc.mkdirs();
        int files = 0;
        long bytes = 0;
        byte[] buf = new byte[1 << 16];
        String root = tc.getCanonicalPath() + File.separator;
        try (ZipInputStream z = new ZipInputStream(ctx.getAssets().open("toolchain.zip"))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                File f = new File(tc, e.getName());
                if (!f.getCanonicalPath().startsWith(root)) throw new IOException("bad entry " + e.getName());
                if (e.isDirectory()) {
                    f.mkdirs();
                    continue;
                }
                f.getParentFile().mkdirs();
                try (OutputStream o = new FileOutputStream(f)) {
                    for (int n; (n = z.read(buf)) > 0; ) {
                        o.write(buf, 0, n);
                        bytes += n;
                    }
                }
                files++;
            }
        }
        writeText(stampFile, ver);
        say(String.format(Locale.US, "toolchain %s unpacked: %d files, %d MB", ver, files, bytes >> 20));
    }

    private String exe(String name) {
        return new File(libDir, "lib" + name + ".so").getPath();
    }

    private boolean checkTools() {
        File out = new File(build, "tool-check.txt");
        String[][] checks = {{exe("clang"), "--version"}, {exe("lld"), "-flavor", "gnu", "--version"}, {exe("xbe_recomp")}};
        for (String[] argv : checks) {
            Spawn.Result r = Spawn.run(argv, out);
            List<String> text = lastLines(out, 3);
            say(new File(argv[0]).getName() + " exit " + r.code + (text.isEmpty() ? "" : ": " + text.get(0)));
            if (r.code < 0 || r.code >= 126) {
                say("FAILED: cannot run " + argv[0]);
                return false;
            }
        }
        return true;
    }

    // ---------------------------------------------------------------- the xbe

    static final class Xbe {
        File file;
        String sha;
    }

    private Xbe findXbe() throws Exception {
        say("all files access: " + Places.hasAccess());
        List<File> loose = new ArrayList<>(), isos = new ArrayList<>();
        File us = new File(build, "default.xbe");
        String saved = com.slimybirch.blackquest.DiscChoice.saved(ctx);
        if (saved != null) say("the player's chosen disc: " + saved);
        for (File dir : Places.gameFolders(ctx)) {
            if (dir.isFile()) {  // the chosen image, before all else
                Xbe x = fromIso(dir, us);
                if (x != null) return x;
                continue;
            }
            File[] list = dir.listFiles();
            say("looking in " + dir + (list == null ? " (not readable or missing)" : ""));
            if (list == null) continue;
            Arrays.sort(list);
            for (File f : list) {
                String n = f.getName().toLowerCase(Locale.US);
                if (n.equals("default.xbe") && f.isFile()) loose.add(f);
                else if (n.endsWith(".iso") && f.isFile()) isos.add(f);
            }
        }
        for (File f : loose) {
            Xbe x = consider(f.getName(), Files.readAllBytes(f.toPath()), us);
            if (x != null) return x;
        }
        for (File iso : isos) {
            Xbe x = fromIso(iso, us);
            if (x != null) return x;
        }
        say(loose.isEmpty() && isos.isEmpty() && com.slimybirch.blackquest.DiscChoice.get(ctx) == null
                ? "FAILED: no game found. Press Choose the disc and pick your Black .iso, or put it in /storage/emulated/0/Black, and allow all files access."
                : "FAILED: the game found is not the USA or Europe release of Black this build is for (USA sha1 " + US_SHA1 + ").");
        return null;
    }

    private Xbe fromIso(File iso, File us) throws Exception {
        File extracted = new File(build, "extracted.xbe");
        say("reading default.xbe from " + iso);
        try {
            long base = Xdvdfs.extract(iso, "default.xbe", extracted);
            say(String.format(Locale.US, "  partition at 0x%X, %d bytes", base, extracted.length()));
            return consider(iso.getName(), Files.readAllBytes(extracted.toPath()), us);
        } catch (IOException e) {
            say("  " + e.getMessage());
            return null;
        } finally {
            extracted.delete();
        }
    }

    // the US xbe (a Europe one converted first, as the game itself does) written to build/default.xbe, else null
    private Xbe consider(String name, byte[] data, File us) throws Exception {
        String plain = sha1(data);
        if (plain.equals(EuropePatch.EUROPE_SHA1)) {
            File patch = new File(tc, "hostkit/europe.patch");
            byte[] converted = patch.isFile() ? EuropePatch.apply(data, Files.readAllBytes(patch.toPath())) : null;
            say("  " + name + ": the Europe release" + (converted == null ? ", and this build has no europe.patch to convert it" : ", converted to the USA one"));
            if (converted == null) return null;
            data = converted;
        }
        String sha = certSha1(data);
        boolean match = sha.equals(US_SHA1);
        say("  " + name + ": sha1 (cert patch undone) " + sha + (match ? " MATCH" : " another release"));
        if (!match) return null;
        try (FileOutputStream o = new FileOutputStream(us)) {
            o.write(data);
        }
        Xbe x = new Xbe();
        x.file = us;
        x.sha = sha;
        return x;
    }

    static String sha1(byte[] d) throws Exception {
        StringBuilder sb = new StringBuilder();
        for (byte b : MessageDigest.getInstance("SHA-1").digest(d)) sb.append(String.format("%02x", b & 0xFF));
        return sb.toString();
    }

    // the sha1 with the certificate's allowed media and region set back to the us release's, as CertSha1 does
    static String certSha1(byte[] xbe) throws Exception {
        byte[] d = xbe;
        if (d.length >= 0x11C && d[0] == 'X' && d[1] == 'B' && d[2] == 'E' && d[3] == 'H') {
            long base = le32(d, 0x104), cert = le32(d, 0x118), off = cert - base;
            if (cert >= base && off + 0xA4 <= d.length) {
                d = d.clone();
                put32(d, (int) off + 0x9C, 0x202);
                put32(d, (int) off + 0xA0, 1);
            }
        }
        return sha1(d);
    }

    private static long le32(byte[] d, int o) {
        return (d[o] & 0xFFL) | (d[o + 1] & 0xFFL) << 8 | (d[o + 2] & 0xFFL) << 16 | (d[o + 3] & 0xFFL) << 24;
    }

    private static void put32(byte[] d, int o, int v) {
        for (int i = 0; i < 4; i++) d[o + i] = (byte) (v >> (8 * i));
    }

    // ---------------------------------------------------------------- recompile

    private int partitions() throws IOException {
        Matcher m = Pattern.compile("(?m)^partitions\\s*=\\s*(\\d+)").matcher(readText(new File(tc, "config/game.toml")));
        if (!m.find()) throw new IOException("no partitions in game.toml");
        return Integer.parseInt(m.group(1));
    }

    private boolean recompile(Xbe xbe) throws Exception {
        File done = new File(gen, ".done");
        if (done.exists() && readText(done).trim().equals(xbe.sha) && new File(gen, "x86_func_mapping.cpp").exists()) {
            say("recompiled code already there (resume)");
        } else {
            gen.mkdirs();
            File out = new File(build, "recomp.txt");
            Spawn.Result r = Spawn.run(new String[] {exe("xbe_recomp"), new File(tc, "config/game.toml").getPath(),
                    xbe.file.getPath(), gen.getPath(), "--xdk", new File(tc, "sdk/xdk").getPath()}, out);
            for (String line : lastLines(out, 20)) say("  | " + line);
            say(String.format(Locale.US, "xbe_recomp: exit %d, %s, peak %d MB", r.code, secs(r.wallMs), r.rssKb / 1024));
            if (r.code != 0) {
                say("FAILED: xbe_recomp exit " + r.code);
                return false;
            }
            writeText(done, xbe.sha);
        }
        // the host was compiled against the pc's image_symbols.h: the addresses must be the same
        byte[] mine = Files.readAllBytes(new File(gen, "image_symbols.h").toPath());
        byte[] host = Files.readAllBytes(new File(tc, "hostkit/image_symbols.h").toPath());
        if (!sha1(norm(mine)).equals(sha1(norm(host)))) {
            say("FAILED: the recompiler's image_symbols.h differs from the one the app's host was built with");
            return false;
        }
        return true;
    }

    // line ends aside (the pc's copy went through windows)
    private static byte[] norm(byte[] b) {
        return new String(b, StandardCharsets.UTF_8).replace("\r\n", "\n").getBytes(StandardCharsets.UTF_8);
    }

    // ---------------------------------------------------------------- compile

    private int pickJobs() {
        if (jobsWanted > 0) return jobsWanted;
        int cores = Runtime.getRuntime().availableProcessors();
        // each clang peaked at 432 MB on the quest 3 (with -g; less without): a margin for the rest of the system
        int byMem = (int) Math.max(1, (memKb("MemAvailable") / 1024 - 1024) / 600);
        return Math.max(1, Math.min(cores, byMem));
    }

    // the root CMakeLists.txt's flags for the generated sources in a release build, but -g: the apk's libmain.so is
    // stripped anyway, and debug info costs a third of the compile
    List<String> compileArgs(File src, File o) {
        File sys = new File(tc, "sysroot"), res = new File(tc, "clang/19");
        List<String> a = new ArrayList<>(Arrays.asList(exe("clang"), "--driver-mode=g++", "-no-canonical-prefixes",
                "--target=aarch64-none-linux-android29", "--sysroot=" + sys, "-resource-dir=" + res,
                "-I" + new File(tc, "compat"), "-I" + new File(tc, "sdk/harness/compat"),
                "-I" + new File(tc, "sdk/runtime"), "-I" + gen,
                "-DANDROID", "-fdata-sections", "-ffunction-sections", "-funwind-tables", "-fstack-protector-strong",
                "-D_FORTIFY_SOURCE=2", "-Wformat", "-Werror=format-security", "-O2", "-DNDEBUG", "-std=gnu++20",
                "-fPIC", "-fno-strict-aliasing", "-fsigned-char", "-pthread", "-O2", "-w", "-fno-strict-aliasing",
                "-fsigned-char", "-c", src.getPath(), "-o", o.getPath()));
        return a;
    }

    private boolean compileAll() throws Exception {
        obj.mkdirs();
        int parts = partitions();
        List<File> sources = new ArrayList<>();
        sources.add(new File(gen, "x86_func_mapping.cpp"));
        for (int i = 0; i < parts; i++) sources.add(new File(gen, "x86_recomp." + i + ".cpp"));
        for (File s : sources)
            if (!s.exists()) throw new IOException("missing " + s);
        // biggest first, so the long ones don't end up alone at the end
        sources.sort((x, y) -> Long.compare(y.length(), x.length()));
        List<File> todo = new ArrayList<>();
        for (File s : sources) {
            File o = objFor(s);
            if (!(o.exists() && o.lastModified() >= s.lastModified())) todo.add(s);
        }
        int jobs = pickJobs();
        unit = "files compiled";
        progressTotal = sources.size();
        progressDone = sources.size() - todo.size();
        say(String.format(Locale.US, "compile: %d sources, %d already built, %d jobs", sources.size(),
                sources.size() - todo.size(), jobs));
        say("compile command (first): " + String.join(" ", compileArgs(sources.get(0), objFor(sources.get(0)))));
        status("Compiling the game (" + jobs + " at a time)");
        AtomicInteger failed = new AtomicInteger();
        AtomicLong maxRss = new AtomicLong(), cpuMs = new AtomicLong();
        ExecutorService pool = Executors.newFixedThreadPool(jobs);
        for (File s : todo) {
            pool.execute(() -> {
                if (stopRequested || failed.get() > 3) return;
                File o = objFor(s), tmp = new File(o.getPath() + ".tmp"), out = new File(obj, s.getName() + ".txt");
                Spawn.Result r = Spawn.run(compileArgs(s, tmp).toArray(new String[0]), out);
                maxRss.accumulateAndGet(r.rssKb, Math::max);
                cpuMs.addAndGet(r.userMs + r.sysMs);
                if (r.code == 0 && tmp.renameTo(o)) {
                    stepDone();
                    status = "Compiling the game: " + progressDone + " / " + progressTotal;
                    say(String.format(Locale.US, "  %-24s %7s  peak %4d MB", s.getName(), secs(r.wallMs), r.rssKb / 1024));
                } else {
                    tmp.delete();
                    if (!stopRequested) failed.incrementAndGet();
                    say(String.format(Locale.US, "  %-24s FAILED exit %d after %s, peak %d MB%s", s.getName(), r.code,
                            secs(r.wallMs), r.rssKb / 1024, r.code == 137 ? " (killed: out of memory? try fewer jobs)" : ""));
                    for (String line : lastLines(out, 30)) say("    | " + line);
                }
            });
        }
        pool.shutdown();
        while (!pool.awaitTermination(1, TimeUnit.SECONDS)) {
            if (stopRequested) Spawn.killAll();
        }
        say(String.format(Locale.US, "compile: peak per clang %d MB, cpu time %s", maxRss.get() / 1024, secs(cpuMs.get())));
        if (stopRequested) return false;
        if (failed.get() > 0) {
            say("FAILED: " + failed.get() + " file(s) did not compile");
            return false;
        }
        return true;
    }

    private File objFor(File src) {
        return new File(obj, src.getName() + ".o");
    }

    // ---------------------------------------------------------------- link

    // the line the ndk's clang driver gives the pc build's libmain.so (its CMake link flags, c++_shared), with the
    // host as a whole archive in place of its objects; SDL3, the openxr loader and libc++_shared are the apk's own
    List<String> linkArgs(File so, File[] objs) {
        File sys = new File(tc, "sysroot"), res = new File(tc, "clang/19"), kit = new File(tc, "hostkit");
        String lib = new File(sys, "usr/lib/aarch64-linux-android").getPath();
        String builtins = new File(res, "lib/linux/libclang_rt.builtins-aarch64-android.a").getPath();
        List<String> a = new ArrayList<>(Arrays.asList(exe("lld"), "-flavor", "gnu", "--sysroot=" + sys, "-EL",
                "--fix-cortex-a53-843419", "-z", "now", "-z", "relro", "-z", "max-page-size=16384", "--hash-style=gnu",
                "--eh-frame-hdr", "-m", "aarch64linux", "-shared", "-o", so.getPath(), lib + "/29/crtbegin_so.o",
                "-L" + new File(res, "lib/linux/aarch64"), "-L" + lib + "/29", "-L" + lib, "-L" + libDir,
                "-soname", "libmain.so", "--build-id=sha1", "--no-rosegment", "--no-undefined-version",
                "--fatal-warnings", "--no-undefined", "--gc-sections", "-z", "max-page-size=16384"));
        for (File o : objs) a.add(o.getPath());
        a.addAll(Arrays.asList("--whole-archive", new File(kit, "libblackhost.a").getPath(), "--no-whole-archive",
                new File(libDir, "libSDL3.so").getPath(), new File(kit, "libglslang.a").getPath(),
                new File(kit, "libglslang-default-resource-limits.a").getPath(), "-lvulkan", "-landroid", "-llog", "-lz",
                new File(libDir, "libopenxr_loader.so").getPath(), "-latomic", "-lm", "-lc++", "-lm", builtins,
                "-l:libunwind.a", "-ldl", "-lc", builtins, "-l:libunwind.a", "-ldl", lib + "/29/crtend_so.o"));
        return a;
    }

    private boolean link(File so) throws Exception {
        File[] objs = obj.listFiles((d, n) -> n.endsWith(".o"));
        if (objs == null || objs.length == 0) throw new IOException("no objects");
        Arrays.sort(objs);
        File out = new File(build, "link.txt");
        Spawn.Result r = Spawn.run(linkArgs(so, objs).toArray(new String[0]), out);
        for (String line : lastLines(out, 30)) say("  | " + line);
        say(String.format(Locale.US, "lld: exit %d, %s, peak %d MB, %d KB", r.code, secs(r.wallMs), r.rssKb / 1024,
                so.length() >> 10));
        if (r.code != 0) {
            say("FAILED: link exit " + r.code);
            return false;
        }
        return true;
    }
}
