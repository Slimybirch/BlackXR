package com.slimybirch.blackquest.ondevice;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TreeMap;

// the build's last step (user 2026-12-09: silent, after the compile): the off hand's grips from the game's own
// animations on the player's disc, with no game run. tools/animgrips.py is the same in Python, its reference (checked
// against the grips the game itself showed on the headset: NOTES 2026-12-09). Each gun's .db holds its skeleton and its
// clips; the clips' packed streams are decoded as the game's FUN_000959A0 does, posed frame by frame, and a grip taken
// where the animation carries a magazine or works a slide or handle with the left hand on it (the longest such run,
// its middle frame). Written to the game's folder as vr_grips_disc.bin (vr_gun.cpp's grips file: 16-byte key, its
// RackGrip), which the game prefers to the grips it learns while playing. Any failure only logs: the build stands.
// To take it out: this file, its call after the link in GameBuilder, and LoadDiscGrips in vr_gun.cpp
final class GripExtractor {
    interface Log {
        void say(String s);
    }

    // ---------------------------------------------------------------- the guns (vr_reload.cpp kParts, vr_gun.cpp RigOf)
    // code: magazine row, its middle; rack row (-1 none), its point; the left hand's first and last rows
    private static final Object[][] GUNS = {
        {"AK1", 81, new double[] {0, -0.054, 0.127}, 84, new double[] {0.031, 0.065, 0.132}, 18, 63},
        {"PST", 114, new double[] {0, -0.022, -0.057}, 117, new double[] {0, 0.080, -0.094}, 18, 63},
        {"GK1", 117, new double[] {0, -0.012, -0.047}, 120, new double[] {0, 0.074, -0.090}, 18, 63},
        {"ASR", 78, new double[] {0, -0.055, 0.075}, 81, new double[] {0.025, 0.076, 0.100}, 18, 63},
        {"M16", 78, new double[] {0, -0.010, 0.077}, 84, new double[] {0, 0.110, -0.100}, 18, 63},
        {"BNS", 78, new double[] {0, -0.012, 0.078}, 84, new double[] {0, 0.110, -0.100}, 18, 63},
        {"MP1", 78, new double[] {0, -0.032, 0.094}, 84, new double[] {0.030, 0.097, 0.208}, 18, 63},
        {"P90", 78, new double[] {0, 0.067, -0.164}, 81, new double[] {0.025, 0.028, 0.102}, 18, 63},
        {"SMG", 114, new double[] {0, -0.070, -0.028}, 117, new double[] {0.029, 0.051, 0.029}, 18, 60},
        {"SM3", 111, new double[] {0, -0.038, -0.025}, 117, new double[] {0.0365, 0.0736, 0}, 18, 63},
        {"SNR", 81, new double[] {0, -0.002, 0.092}, 84, new double[] {0.025, 0.045, 0.120}, 18, 63},
        {"HVY", 99, new double[] {0.025, 0.035, 0.128}, 114, new double[] {0.035, 0.077, 0.082}, 15, 60},
    };
    private static final double[] PALM = {0.117, -0.003, 0.204};  // kRig[0].palm (the mesh)

    // where the game is read from (Places.gameFolders): the chosen image itself, an .iso in the folders, or the disc's files loose; the grips' file
    static void run(List<File> folders, File out, Log log) {
        long t0 = System.currentTimeMillis();
        try {
            Disc disc = Disc.find(folders);
            if (disc == null) {
                log.say("grips: no disc image or loose levels/ found, none taken");
                return;
            }
            Map<String, Grip> grips = new TreeMap<>();
            for (Object[] g : GUNS) {
                String code = (String) g[0];
                byte[] b = disc.gunFile(code.toLowerCase(Locale.US));
                if (b == null) {
                    log.say("grips: " + code + ": no file");
                    continue;
                }
                try {
                    gripsOf(g, b, grips, log);
                } catch (Exception e) {
                    log.say("grips: " + code + ": failed (" + e + ")");
                }
                if (code.equals("HVY")) {
                    try {
                        m249Of(b, grips, log);
                    } catch (Exception e) {
                        log.say("grips: HVY m249: failed (" + e + ")");
                    }
                }
            }
            File tmp = new File(out.getPath() + ".part");
            write(tmp, grips);
            if (!tmp.renameTo(out)) throw new IOException("cannot move " + tmp + " to " + out);
            log.say(String.format(Locale.US, "step grips: %d from the disc's animations in %.1f s (%s)", grips.size(),
                    (System.currentTimeMillis() - t0) / 1000.0, out));
        } catch (Exception e) {
            log.say("grips: failed (" + e + "), the game learns them while playing instead");
        }
    }

    // ---------------------------------------------------------------- the disc
    static final class Disc {
        private File iso;
        private long base;
        private final Map<String, long[]> files = new HashMap<>();
        private File loose;

        static Disc find(List<File> folders) {
            for (File d : folders) {
                File[] list = d.isFile() ? new File[] {d} : d.listFiles();
                if (list == null) continue;
                for (File f : list) {
                    if (f == d || f.isFile() && f.getName().toLowerCase(Locale.US).endsWith(".iso")) {
                        try {
                            Disc x = new Disc();
                            x.open(f);
                            return x;
                        } catch (IOException e) {
                            // not a disc image: the next
                        }
                    }
                }
                if (new File(d, "levels").isDirectory()) {
                    Disc x = new Disc();
                    x.loose = d;
                    return x;
                }
            }
            return null;
        }

        private static final byte[] MAGIC = "MICROSOFT*XBOX*MEDIA".getBytes(StandardCharsets.US_ASCII);

        private void open(File f) throws IOException {
            try (RandomAccessFile r = new RandomAccessFile(f, "r")) {
                byte[] head = new byte[28];
                base = -1;
                for (long part : new long[] {0, 0x18300000L, 0xFD90000L, 0x2080000L}) {
                    if (part + 32 * 2048 + 28 > r.length()) continue;
                    r.seek(part + 32 * 2048);
                    r.readFully(head);
                    boolean ok = true;
                    for (int i = 0; i < MAGIC.length; i++) ok &= head[i] == MAGIC[i];
                    if (ok) {
                        base = part;
                        break;
                    }
                }
                if (base < 0) throw new IOException("not an Xbox disc image");
                ByteBuffer hb = ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN);
                walk(r, hb.getInt(20) & 0xFFFFFFFFL, hb.getInt(24) & 0xFFFFFFFFL, "", 0);
            }
            iso = f;
        }

        private void walk(RandomAccessFile r, long sector, long size, String path, int depth) throws IOException {
            if (depth > 16 || size <= 0 || size > (16 << 20)) return;
            byte[] t = new byte[(int) size];
            r.seek(base + sector * 2048);
            r.readFully(t);
            ByteBuffer b = ByteBuffer.wrap(t).order(ByteOrder.LITTLE_ENDIAN);
            List<Integer> todo = new ArrayList<>();
            todo.add(0);
            java.util.Set<Integer> seen = new java.util.HashSet<>();
            while (!todo.isEmpty()) {
                int off = todo.remove(todo.size() - 1);
                if (!seen.add(off) || off * 4 + 14 > t.length) continue;
                int left = b.getShort(off * 4) & 0xFFFF, right = b.getShort(off * 4 + 2) & 0xFFFF;
                if (left == 0xFFFF) continue;
                long sec = b.getInt(off * 4 + 4) & 0xFFFFFFFFL, sz = b.getInt(off * 4 + 8) & 0xFFFFFFFFL;
                int attr = b.get(off * 4 + 12) & 0xFF, nl = b.get(off * 4 + 13) & 0xFF;
                if (off * 4 + 14 + nl > t.length) continue;
                String name = new String(t, off * 4 + 14, nl, StandardCharsets.ISO_8859_1).toLowerCase(Locale.US);
                String full = path + "/" + name;
                if ((attr & 0x10) != 0) {
                    // only the way to the guns' files is read: levels/<level>/fpguns
                    if (depth == 0 ? name.equals("levels") : depth == 1 || name.equals("fpguns"))
                        walk(r, sec, sz, full, depth + 1);
                } else {
                    files.put(full, new long[] {sec, sz});
                }
                if (left != 0) todo.add(left);
                if (right != 0) todo.add(right);
            }
        }

        // a gun's .db from any level (every level's copy of a gun is the same)
        byte[] gunFile(String code) throws IOException {
            String want = "bg1_" + code + ".db";
            if (loose != null) {
                File[] levels = new File(loose, "levels").listFiles();
                if (levels == null) return null;
                java.util.Arrays.sort(levels);
                for (File lv : levels) {
                    File[] gs = new File(lv, "fpguns").listFiles();
                    if (gs == null) continue;
                    for (File g : gs)
                        if (g.getName().toLowerCase(Locale.US).equals(want)) return java.nio.file.Files.readAllBytes(g.toPath());
                }
                return null;
            }
            String hit = null;
            for (String p : new TreeMap<>(files).keySet())
                if (p.endsWith("/fpguns/" + want)) {
                    hit = p;
                    break;
                }
            if (hit == null) return null;
            long[] at = files.get(hit);
            if (at[1] > (64 << 20)) throw new IOException(hit + " too big");
            try (RandomAccessFile r = new RandomAccessFile(iso, "r")) {
                byte[] out = new byte[(int) at[1]];
                r.seek(base + at[0] * 2048);
                r.readFully(out);
                return out;
            }
        }
    }

    // ---------------------------------------------------------------- the streams (FUN_00095850 sizes, FUN_000959A0)
    private static int u8(byte[] b, int o) { return b[o] & 0xFF; }
    private static int u32(byte[] b, int o) {
        return (b[o] & 0xFF) | (b[o + 1] & 0xFF) << 8 | (b[o + 2] & 0xFF) << 16 | (b[o + 3] & 0xFF) << 24;
    }
    private static float f32(byte[] b, int o) { return Float.intBitsToFloat(u32(b, o)); }
    private static int count(byte[] b, int o) { return u8(b, o + 1) | u8(b, o + 2) << 8; }

    static int recsize(byte[] b, int o) {
        int t = u8(b, o), n = count(b, o);
        switch (t) {
            case 2: case 10: return 0x10;
            case 3: case 11: return 0x1C;
            case 4: case 12: return 0x28;
            case 5: case 13: return 0x34;
            case 9: case 17: return 4;
            case 0: return ((4 * n + 3) & ~3) + 4;
            case 6: case 14: return ((12 * n + 3) & ~3) + 4;
            case 7: return ((3 * (n + 9)) & ~3) + 4;
            case 8: return ((6 * n + 0x1B) & ~3) + 4;
            case 15: return ((4 * n + 0x1B) & ~3) + 4;
            case 16: return ((8 * n + 0x1B) & ~3) + 4;
            case 1: {
                int p = o + 4;
                for (int i = 0; i < n; i++) p += recsize(b, p);
                return p - o;
            }
            default: throw new IllegalStateException("record kind " + t + " at " + Integer.toHexString(o));
        }
    }
    // FUN_000957F0: four floats of 24 bits (their top three bytes) in twelve
    private static double[] f24x4(byte[] b, int o) {
        double[] v = new double[4];
        for (int i = 0; i < 4; i++)
            v[i] = Float.intBitsToFloat(u8(b, o + 3 * i) << 8 | u8(b, o + 3 * i + 1) << 16 | u8(b, o + 3 * i + 2) << 24);
        return v;
    }
    private static double[] f3(byte[] b, int o) { return new double[] {f32(b, o), f32(b, o + 4), f32(b, o + 8)}; }
    private static double[] lerp(double[] a, double[] c, double f) {
        double[] o = new double[a.length];
        for (int i = 0; i < a.length; i++) o[i] = a[i] + (c[i] - a[i]) * f;
        return o;
    }
    private static double[] nlerp(double[] a, double[] c, double f) {
        double d = 0;
        for (int i = 0; i < 4; i++) d += a[i] * c[i];
        if (d < 0) {
            c = c.clone();
            for (int i = 0; i < 4; i++) c[i] = -c[i];
        }
        return lerp(a, c, f);
    }
    // the highest degree first, the constant last (FUN_00095750: a + b t)
    private static double[] horner(double[][] ps, double t) {
        double[] v = ps[0].clone();
        for (int k = 1; k < ps.length; k++)
            for (int i = 0; i < v.length; i++) v[i] = ps[k][i] + v[i] * t;
        return v;
    }
    // the record at o at frame t (its own)
    static double[] ev(byte[] b, int o, double t) {
        int typ = u8(b, o), n = count(b, o), p = o + 4;
        int i = (int) Math.floor(t);
        double f = t - i;
        switch (typ) {
            case 0: {
                double v = f32(b, p + 4 * i);
                return new double[] {f < 0.01 ? v : v + (f32(b, p + 4 * (i + 1)) - v) * f};
            }
            case 1: {
                int q = p;
                for (int c = 0; c < n; c++) {
                    int cn = count(b, q);
                    if (t <= cn - 1 || c == n - 1) return ev(b, q, t);
                    t -= cn - 1;
                    q += recsize(b, q);
                }
                throw new IllegalStateException("empty segments");
            }
            case 2: case 3: case 4: case 5: {
                double[][] ps = new double[typ - 1][];
                for (int k = 0; k < ps.length; k++) ps[k] = f3(b, p + 12 * k);
                return horner(ps, t);
            }
            case 6: {
                double[] a = f3(b, p + 12 * i);
                return f < 0.01 ? a : lerp(a, f3(b, p + 12 * (i + 1)), f);
            }
            case 7: case 8: {
                double[] base = f3(b, p), scale = f3(b, p + 12);
                int q = p + 24;
                double[] a = key3(b, q, i, typ, base, scale);
                return f < 0.01 ? a : lerp(a, key3(b, q, i + 1, typ, base, scale), f);
            }
            case 9: return new double[] {0, 0, 0};
            case 10: case 11: case 12: case 13: {
                double[][] ps = new double[typ - 9][];
                for (int k = 0; k < ps.length; k++) ps[k] = f24x4(b, p + 12 * k);
                return horner(ps, t);
            }
            case 14: {  // (the game's own stride: 16 a key to its first, 12 to its next)
                double[] a = f24x4(b, p + 16 * i);
                return f < 0.01 ? a : nlerp(a, f24x4(b, p + 16 * i + 12), f);
            }
            case 15: case 16: {
                double[] base = f24x4(b, p), scale = f24x4(b, p + 12);
                int q = p + 24;
                double[] a = key4(b, q, i, typ, base, scale);
                return f < 0.01 ? a : nlerp(a, key4(b, q, i + 1, typ, base, scale), f);
            }
            case 17: return new double[] {0, 0, 0, 1};
            default: throw new IllegalStateException("record kind " + typ);
        }
    }
    private static double[] key3(byte[] b, int q, int j, int typ, double[] base, double[] scale) {
        double[] v = new double[3];
        for (int k = 0; k < 3; k++) {
            int raw = typ == 7 ? u8(b, q + 3 * j + k) : (u8(b, q + 6 * j + 2 * k) | u8(b, q + 6 * j + 2 * k + 1) << 8);
            v[k] = base[k] + scale[k] * raw;
        }
        return v;
    }
    private static double[] key4(byte[] b, int q, int j, int typ, double[] base, double[] scale) {
        double[] v = new double[4];
        for (int k = 0; k < 4; k++) {
            int raw = typ == 15 ? u8(b, q + 4 * j + k) : (u8(b, q + 8 * j + 2 * k) | u8(b, q + 8 * j + 2 * k + 1) << 8);
            v[k] = base[k] + scale[k] * raw;
        }
        return v;
    }
    // FUN_000964C0: per track a rotation (x y z w) then a position; out: n x {q0..q3, p0..p2}
    static double[][] pose(byte[] b, int stream, int n, double t) {
        double[][] out = new double[n][7];
        int o = stream;
        for (int j = 0; j < n; j++) {
            double[] q = ev(b, o, t);
            o += recsize(b, o);
            double[] p = ev(b, o, t);
            o += recsize(b, o);
            double l = Math.sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (l == 0) l = 1;
            for (int k = 0; k < 4; k++) out[j][k] = q[k] / l;
            for (int k = 0; k < 3; k++) out[j][4 + k] = p[k];
        }
        return out;
    }
    static int tracksIn(byte[] b, int stream, int end) {
        int o = stream, n = 0;
        while (o < end && u8(b, o) != 0x5F) {
            o += recsize(b, o);
            n++;
        }
        return n / 2;
    }

    // ---------------------------------------------------------------- 4x4, p' = M p
    static double[][] mm(double[][] a, double[][] c) {
        double[][] o = new double[4][4];
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++)
                for (int k = 0; k < 4; k++) o[i][j] += a[i][k] * c[k][j];
        return o;
    }
    static double[][] inv(double[][] m) {
        double[][] o = new double[4][4];
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) o[i][j] = m[j][i];
            o[i][3] = -(m[0][i] * m[0][3] + m[1][i] * m[1][3] + m[2][i] * m[2][3]);
        }
        o[3][3] = 1;
        return o;
    }
    static double[][] qmat(double[] q) {
        double x = q[0], y = q[1], z = q[2], w = q[3];
        return new double[][] {
            {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), q[4]},
            {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w), q[5]},
            {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y), q[6]},
            {0, 0, 0, 1}};
    }
    static double[] apply(double[][] m, double[] p) {
        double[] o = new double[3];
        for (int i = 0; i < 3; i++) o[i] = m[i][0] * p[0] + m[i][1] * p[1] + m[i][2] * p[2] + m[i][3];
        return o;
    }
    static double dist(double[] a, double[] c) {
        double d = 0;
        for (int i = 0; i < 3; i++) d += (a[i] - c[i]) * (a[i] - c[i]);
        return Math.sqrt(d);
    }
    static double turn(double[][] m) {
        return Math.acos(Math.max(-1, Math.min(1, (m[0][0] + m[1][1] + m[2][2] - 1) / 2)));
    }

    // ---------------------------------------------------------------- a gun's .db
    static final class Skeleton {
        String[] names;
        double[][][] ib;   // inverse bind, p' = M p
        int[] par;
        int root = -1;
    }
    static Skeleton skeleton(byte[] b) {
        int i = indexOf(b, "World\0".getBytes(StandardCharsets.US_ASCII), 0);
        if (i < 0) throw new IllegalStateException("no skeleton");
        // just before the names, their offsets from the skeleton's block, 24 apart
        int nb = 0, last = u32(b, i - 4);
        while (u32(b, i - 4 * (nb + 1)) + 24 * nb == last) nb++;
        int base = i - u32(b, i - 4 * nb);
        Skeleton s = new Skeleton();
        s.names = new String[nb];
        s.ib = new double[nb][][];
        for (int k = 0; k < nb; k++) {
            int e = i + 24 * k, z = e;
            while (z < e + 24 && b[z] != 0) z++;
            s.names[k] = new String(b, e, z - e, StandardCharsets.ISO_8859_1);
            double[][] m = new double[4][4];
            for (int r = 0; r < 3; r++)
                for (int j = 0; j < 4; j++) m[r][j] = f32(b, base + 0x70 + 64 * k + 4 * (j * 4 + r));
            m[3][3] = 1;  // (stored with 0 there, not 1)
            s.ib[k] = m;
        }
        hierarchy(s);
        return s;
    }
    private static void hierarchy(Skeleton s) {
        Map<String, Integer> ix = new HashMap<>();
        for (int k = 0; k < s.names.length; k++) ix.put(s.names[k], k);
        s.par = new int[s.names.length];
        java.util.Arrays.fill(s.par, -1);
        String[][] links = new String[64][];
        int n = 0;
        links[n++] = new String[] {"Extra", "World"};
        links[n++] = new String[] {"Root", "World"};
        for (String sd : new String[] {"lft", "rt"}) {
            links[n++] = new String[] {"Shoulder_" + sd, "Root"};
            links[n++] = new String[] {"Elbow_" + sd, "Shoulder_" + sd};
            links[n++] = new String[] {"Wrist_" + sd, "Elbow_" + sd};
            for (String fn : new String[] {"Finger1", "Finger2", "Finger3", "Finger4", "Thumb"}) {
                links[n++] = new String[] {fn + "_Top_" + sd, "Wrist_" + sd};
                links[n++] = new String[] {fn + "_Mid_" + sd, fn + "_Top_" + sd};
                links[n++] = new String[] {fn + "_Tip_" + sd, fn + "_Mid_" + sd};
            }
        }
        links[n++] = new String[] {"Joint_wrist_twist", "Elbow_lft"};
        for (int k = 0; k < n; k++) {
            Integer c = ix.get(links[k][0]), p = ix.get(links[k][1]);
            if (c != null && p != null) s.par[c] = p;
        }
        for (int k = 0; k < s.names.length; k++)
            if (s.names[k].endsWith("_Root") && !s.names[k].equals("Root")) {
                s.root = k;
                break;
            }
        if (s.root >= 0) {
            Integer w = ix.get("Wrist_rt");
            if (w != null) s.par[s.root] = w;
            for (int k = 0; k < s.names.length; k++)
                if (s.par[k] == -1 && !s.names[k].equals("World") && k != s.root) s.par[k] = s.root;
        }
    }
    // the clips' streams: {name's index into names, stream, frames, end}
    static final class Clip {
        String name;
        int stream, frames, end;
    }
    static List<Clip> clips(byte[] b) {
        int first = indexOf(b, "FP_".getBytes(StandardCharsets.US_ASCII), 0);
        if (first < 0) throw new IllegalStateException("no clips");
        int base = first - u32(b, first - 0x10);
        int n = u32(b, base + 0x24), lst = base + u32(b, base + 0x28);
        int nd = u32(b, base + 0x2C), dl = base + u32(b, base + 0x30);
        // the data blocks: each ends where the next begins (the section's size the last's)
        int[] starts = new int[nd + 1];
        for (int i = 0; i < nd; i++) starts[i] = base + u32(b, dl + 4 * i);
        starts[nd] = base + u32(b, base);
        java.util.Arrays.sort(starts);
        List<Clip> out = new ArrayList<>();
        java.util.Set<Integer> seen = new java.util.HashSet<>();
        for (int i = 0; i < n; i++) {
            int rec = base + u32(b, lst + 4 * i);
            int no = base + u32(b, rec), z = no;
            while (z < b.length && b[z] != 0) z++;
            String name = new String(b, no, z - no, StandardCharsets.ISO_8859_1);
            List<Integer> stack = new ArrayList<>();
            stack.add(base + u32(b, rec + 4));
            int guard = 0;
            while (!stack.isEmpty() && guard++ < 256) {
                int node = stack.remove(stack.size() - 1);
                int w = u32(b, node);
                if ((w & 0xFF) == 0x16) {
                    int blk = base + u32(b, node + 0x10);
                    if (u32(b, blk + 0x1C) == 4 && seen.add(blk)) {
                        Clip c = new Clip();
                        c.name = name;
                        c.stream = blk + 0x30;
                        c.frames = u32(b, blk + 0x14);
                        c.end = starts[starts.length - 1];
                        for (int e : starts)
                            if (e > blk) {
                                c.end = e;
                                break;
                            }
                        out.add(c);
                    }
                } else if ((w & 0xFF) == 2 || (w & 0xFF) == 8) {
                    for (int c = 0; c < ((w >> 8) & 0xFF); c++) stack.add(base + u32(b, node + 0x10 + 4 * c));
                }
            }
        }
        return out;
    }
    // track -> bone: level by level, a parent's children together in its track's order; which child, by the track's
    // stored offset against the child's bind offset
    static int[] mapTracks(byte[] b, Skeleton s, int stream, int n) {
        int nb = s.names.length;
        double[][] P = pose(b, stream, n, 0);
        double[][] off = new double[nb][];
        for (int k = 0; k < nb; k++)
            if (s.par[k] >= 0) {
                double[][] L = mm(s.ib[s.par[k]], inv(s.ib[k]));
                off[k] = new double[] {L[0][3], L[1][3], L[2][3]};
            }
        List<Integer> order = new ArrayList<>();
        boolean[] done = new boolean[nb];
        int world = java.util.Arrays.asList(s.names).indexOf("World");
        order.add(world);
        done[world] = true;
        int qi = 0;
        for (int j = 1; j < n; j++) {
            while (qi < order.size() && !hasKids(s, order.get(qi), done)) qi++;
            if (qi >= order.size()) break;
            double[] pj = {P[j][4], P[j][5], P[j][6]};
            int best = -1;
            double be = 1e9;
            for (int c = 0; c < nb; c++)
                if (s.par[c] == order.get(qi) && !done[c] && dist(off[c], pj) < be) {
                    be = dist(off[c], pj);
                    best = c;
                }
            if (be > 0.004) {
                int lb = -1;
                double le = 1e9;
                for (int q = qi + 1; q < order.size(); q++)
                    for (int c = 0; c < nb; c++)
                        if (s.par[c] == order.get(q) && !done[c] && dist(off[c], pj) < le) {
                            le = dist(off[c], pj);
                            lb = c;
                        }
                if (lb >= 0 && le <= 0.004) {
                    for (int c = 0; c < nb; c++)
                        if (s.par[c] == order.get(qi)) done[c] = true;  // (this parent's left: untracked)
                    best = lb;
                }
            }
            order.add(best);
            done[best] = true;
        }
        int[] o = new int[order.size()];
        for (int i = 0; i < o.length; i++) o[i] = order.get(i);
        return o;
    }
    private static boolean hasKids(Skeleton s, int p, boolean[] done) {
        for (int c = 0; c < s.names.length; c++)
            if (s.par[c] == p && !done[c]) return true;
        return false;
    }

    // ---------------------------------------------------------------- the grips
    static final class Grip {
        double dist;
        int[] rows;
        double[][][] rel;
    }
    private static final class Held {
        int t;
        double d, moved;
        int[] rows;
        double[][][] rel;
    }
    // a part held: the frames the animation carries it (off the gun) with the hand on it (the palm on the part still
    // within 6 mm, a turn of 6 degrees, frame to frame): the longest run, its middle frame
    static void gripsOf(Object[] g, byte[] b, Map<String, Grip> out, Log log) {
        String code = (String) g[0];
        int magRow = (Integer) g[1], rackRow = (Integer) g[3], hand = (Integer) g[5], hi = (Integer) g[6];
        double[] mid = (double[]) g[2], rpt = (double[]) g[4];
        Skeleton s = skeleton(b);
        List<Clip> cl = clips(b);
        Map<Integer, Integer> counts = new HashMap<>();
        for (Clip c : cl) {
            try {
                counts.merge(tracksIn(b, c.stream, c.end), 1, Integer::sum);
            } catch (Exception e) {
                // read for the common count below
            }
        }
        int n = 0, most = -1;
        for (Map.Entry<Integer, Integer> e : counts.entrySet())
            if (e.getValue() > most) {
                most = e.getValue();
                n = e.getKey();
            }
        Clip ref = cl.get(0);
        for (Clip c : cl)
            if (c.name.endsWith("_S_001")) {
                ref = c;
                break;
            }
        int[] tracks = mapTracks(b, s, ref.stream, n);
        int nb = s.names.length;
        double[][] off = new double[nb][];
        for (int k = 0; k < nb; k++)
            if (s.par[k] >= 0) {
                double[][] L = mm(s.ib[s.par[k]], inv(s.ib[k]));
                off[k] = new double[] {L[0][3], L[1][3], L[2][3]};
            }
        List<int[]> rigid = new ArrayList<>();
        for (int j = 0; j < tracks.length; j++)
            if (s.names[tracks[j]].contains("_Mid_") || s.names[tracks[j]].contains("_Tip_")) rigid.add(new int[] {j, tracks[j]});
        String[] parts = {"mag", "rack"};
        int[] prow = {magRow, rackRow};
        double[][] ppt = {mid, rpt};
        double[] need = {0.02, 0.012}, reach = {0.12, 0.09};
        Map<String, List<Held>> best = new HashMap<>();
        Map<String, String> bestClip = new HashMap<>();
        int used = 0, skipped = 0;
        for (Clip c : cl) {
            double[][][] Ps = new double[c.frames][][];
            try {
                for (int t = 0; t < c.frames; t++) Ps[t] = pose(b, c.stream, n, t);
            } catch (Exception e) {
                skipped++;
                continue;
            }
            // this skeleton's streams: the finger joints' rigid offsets where the bind has them
            double[] errs = new double[rigid.size()];
            for (int r = 0; r < errs.length; r++) {
                int j = rigid.get(r)[0], k = rigid.get(r)[1];
                errs[r] = dist(off[k], new double[] {Ps[0][j][4], Ps[0][j][5], Ps[0][j][6]});
            }
            java.util.Arrays.sort(errs);
            if (errs.length == 0 || errs[errs.length / 2] > 0.002) {
                skipped++;
                continue;
            }
            used++;
            Map<String, double[][]> prevRel = new HashMap<>();
            Map<String, List<Held>> cur = new HashMap<>();
            for (String part : parts) cur.put(part, new ArrayList<>());
            for (int t = 0; t < c.frames; t++) {
                double[][][] W = new double[nb][][], S = new double[nb][][];
                for (int j = 0; j < tracks.length; j++) {
                    int k = tracks[j];
                    double[][] L = qmat(Ps[t][j]);
                    W[k] = s.par[k] >= 0 && W[s.par[k]] != null ? mm(W[s.par[k]], L) : L;
                    S[k] = mm(W[k], s.ib[k]);
                }
                int hb = hand / 3;
                if (s.root < 0 || S[s.root] == null || hb >= nb || S[hb] == null) continue;
                for (int x = 0; x < 2; x++) {
                    boolean held = false;
                    int pb = prow[x] / 3;
                    if (prow[x] >= 0 && pb < nb && S[pb] != null) {
                        double[] on = apply(S[pb], ppt[x]), rest = apply(S[s.root], ppt[x]);
                        double[][] iv = inv(S[pb]), hrel = mm(iv, S[hb]);
                        double[] pp = apply(hrel, PALM);
                        double moved = dist(on, rest), d = dist(pp, ppt[x]);
                        if (moved >= need[x] && d < reach[x]) {
                            double[][] pr = prevRel.get(parts[x]);
                            if (pr != null)
                                held = dist(pp, apply(pr, PALM)) < 0.006 && turn(mm(inv(pr), hrel)) < Math.toRadians(6);
                            prevRel.put(parts[x], hrel);
                            if (held) {
                                Held h = new Held();
                                h.t = t;
                                h.d = d;
                                h.moved = moved;
                                List<Integer> rows = new ArrayList<>();
                                for (int r = hand; r <= hi; r += 3)
                                    if (r / 3 < nb && S[r / 3] != null) rows.add(r);
                                h.rows = new int[rows.size()];
                                h.rel = new double[rows.size()][][];
                                for (int r = 0; r < rows.size(); r++) {
                                    h.rows[r] = rows.get(r);
                                    h.rel[r] = mm(iv, S[rows.get(r) / 3]);
                                }
                                cur.get(parts[x]).add(h);
                            }
                        } else {
                            prevRel.remove(parts[x]);
                        }
                    }
                    if (!held) endRun(cur, parts[x], best, bestClip, c.name);
                }
            }
            for (String part : parts) endRun(cur, part, best, bestClip, c.name);
        }
        log.say(String.format(Locale.US, "grips: %s: %d clips read, %d skipped", code, used, skipped));
        for (String part : parts) {
            List<Held> run = best.get(part);
            if (run == null) {
                log.say("grips: " + code + " " + part + ": none held");
                continue;
            }
            Held h = run.get(run.size() / 2);
            Grip gr = new Grip();
            gr.dist = h.d;
            gr.rows = h.rows;
            gr.rel = h.rel;
            out.put(code + ":" + part, gr);
            log.say(String.format(Locale.US, "grips: %s %s: %s frames %d-%d, frame %d, palm %.1f cm from it, it %.1f cm out",
                    code, part, bestClip.get(part), run.get(0).t, run.get(run.size() - 1).t, h.t, h.d * 100, h.moved * 100));
        }
    }
    // a run ends: kept if the longest yet (ties: the palm nearer)
    private static void endRun(Map<String, List<Held>> cur, String part, Map<String, List<Held>> best,
                               Map<String, String> bestClip, String clip) {
        List<Held> run = cur.get(part);
        if (run.isEmpty()) return;
        List<Held> was = best.get(part);
        if (was == null || run.size() > was.size() || (run.size() == was.size() && minD(run) < minD(was))) {
            best.put(part, new ArrayList<>(run));
            bestClip.put(part, clip);
        }
        run.clear();
    }
    private static double minD(List<Held> r) {
        double m = 1e9;
        for (Held h : r) m = Math.min(m, h.d);
        return m;
    }

    // ---------------------------------------------------------------- the M249's reload by hand (animgrips.py m249_of)
    // its reload (_S_101) works the box (row 99), the top cover on its front hinge (93, the feed tray's clip 96 its
    // child), the belt's four rounds (102-111, the box's children) laid on the tray; its draw (_S_102) racks the handle
    // (114). Written: the left hand's grip on each ("HVY:mag", "rack", "cover", "coverdn", "belt": its dist the round's
    // row) and the parts' poses frame by frame for the runtime to scrub by the hand ("cvup", "cvdn": the cover from the
    // root, shut to open; "bt102" .. "bt111": each round from the box), a frame's number in a pose's row
    private static final int M_ROOT = 90, M_COVER = 93, M_BOX = 99, M_SLIDE = 114, M_HAND = 15, M_HI = 60;
    private static final int[] M_ROUNDS = {102, 105, 108, 111};
    private static final double[] M_MID = {0.025, 0.035, 0.128}, M_RACK = {0.035, 0.077, 0.082};

    private static double[][][][] m249Frames(byte[] b, Skeleton s, int[] tracks, int n, Clip c) {
        int nb = s.names.length;
        double[][][][] out = new double[c.frames][][][];
        for (int t = 0; t < c.frames; t++) {
            double[][] P = pose(b, c.stream, n, t);
            double[][][] W = new double[nb][][], S = new double[nb][][];
            for (int j = 0; j < tracks.length; j++) {
                int k = tracks[j];
                double[][] L = qmat(P[j]);
                W[k] = s.par[k] >= 0 && W[s.par[k]] != null ? mm(W[s.par[k]], L) : L;
                S[k] = mm(W[k], s.ib[k]);
            }
            out[t] = S;
        }
        return out;
    }
    private static Grip m249Grip(double[][][] S, int part, double dist) {
        double[][] iv = inv(S[part]);
        List<Integer> rows = new ArrayList<>();
        for (int r = M_HAND; r <= M_HI; r += 3)
            if (r / 3 < S.length && S[r / 3] != null) rows.add(r);
        Grip g = new Grip();
        g.dist = dist;
        g.rows = new int[rows.size()];
        g.rel = new double[rows.size()][][];
        for (int i = 0; i < rows.size(); i++) {
            g.rows[i] = rows.get(i);
            g.rel[i] = mm(iv, S[rows.get(i) / 3]);
        }
        return g;
    }
    private static double[] m249Palm(double[][][] S, int part) { return apply(mm(inv(S[part]), S[M_HAND / 3]), PALM); }
    private static List<Integer> m249Thin(List<Integer> run) {  // at most 24 (Python's round: half to even)
        if (run.size() <= 24) return run;
        List<Integer> o = new ArrayList<>();
        for (int i = 0; i < 24; i++) o.add(run.get((int) Math.rint(i * (run.size() - 1) / 23.0)));
        return o;
    }
    private static Grip m249Curve(List<Integer> run, double[][][] rel) {
        Grip g = new Grip();
        g.dist = run.get(run.size() - 1);
        g.rows = new int[run.size()];
        g.rel = new double[run.size()][][];
        for (int i = 0; i < run.size(); i++) {
            g.rows[i] = run.get(i);
            g.rel[i] = rel[run.get(i)];
        }
        return g;
    }
    private static double m249Off(double[][][][] rel, int[] rk, int t, int u) {
        double m = 0;
        for (int k : rk)
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 4; j++) m = Math.max(m, Math.abs(rel[t][k][i][j] - rel[u][k][i][j]));
        return m;
    }
    static void m249Of(byte[] b, Map<String, Grip> out, Log log) {
        Skeleton s = skeleton(b);
        Map<String, Integer> ix = new HashMap<>();
        for (int k = 0; k < s.names.length; k++) ix.put(s.names[k], k);
        for (int k = 0; k < s.names.length; k++)
            if (s.names[k].startsWith("Heavy_Bullet") && ix.containsKey("Heavy_Magazine")) s.par[k] = ix.get("Heavy_Magazine");
        if (ix.containsKey("Heavy_Clip") && ix.containsKey("Heavy_Case")) s.par[ix.get("Heavy_Clip")] = ix.get("Heavy_Case");
        List<Clip> cl = clips(b);
        Map<Integer, Integer> counts = new HashMap<>();
        for (Clip c : cl) {
            try {
                counts.merge(tracksIn(b, c.stream, c.end), 1, Integer::sum);
            } catch (Exception e) {
                // read for the common count below
            }
        }
        int n = 0, most = -1;
        for (Map.Entry<Integer, Integer> e : counts.entrySet())
            if (e.getValue() > most) {
                most = e.getValue();
                n = e.getKey();
            }
        Clip ref = cl.get(0), rl = null, dr = null;
        for (Clip c : cl)
            if (c.name.endsWith("_S_001")) {
                ref = c;
                break;
            }
        for (Clip c : cl) {
            if (rl == null && c.name.endsWith("_S_101")) rl = c;
            if (dr == null && c.name.endsWith("_S_102")) dr = c;
        }
        int[] tracks = mapTracks(b, s, ref.stream, n);
        int R = M_ROOT / 3, C = M_COVER / 3, X = M_BOX / 3;
        if (rl == null) {
            log.say("grips: HVY m249: no reload clip");
            return;
        }
        double[][][][] F = m249Frames(b, s, tracks, n, rl);
        int nf = F.length;
        // the cover: its turn from the root each frame; up from shut to its first top, down from its last top
        double[] ang = new double[nf];
        double mx = 0;
        for (int t = 0; t < nf; t++) {
            ang[t] = turn(mm(inv(F[t][R]), F[t][C]));
            mx = Math.max(mx, ang[t]);
        }
        double lim = Math.toRadians(1);
        int firstMove = -1, lastMove = -1;
        for (int t = 0; t < nf; t++)
            if (ang[t] > lim) {
                if (firstMove < 0) firstMove = t;
                lastMove = t;
            }
        if (firstMove >= 0) {
            int a0 = Math.max(firstMove - 1, 0), top = a0;
            while (top + 1 < nf && (ang[top + 1] > ang[top] || ang[top] < 0.9 * mx)) top++;
            int z = Math.min(lastMove + 1, nf - 1), sd = z;
            while (sd > 0 && ang[sd - 1] > ang[sd]) sd--;
            List<Integer> up = new ArrayList<>(), dn = new ArrayList<>();
            for (int t = a0; t <= top; t++) up.add(t);
            for (int t = z; t >= sd; t--) dn.add(t);
            double[][][] coverRel = new double[nf][][];
            for (int t = 0; t < nf; t++) coverRel[t] = mm(inv(F[t][R]), F[t][C]);
            out.put("HVY:cvup", m249Curve(m249Thin(up), coverRel));
            out.put("HVY:cvdn", m249Curve(m249Thin(dn), coverRel));
            int tu = up.get(up.size() / 2), td = dn.get(dn.size() / 2);
            out.put("HVY:cover", m249Grip(F[tu], C, tu));
            out.put("HVY:coverdn", m249Grip(F[td], C, td));
            log.say(String.format(Locale.US, "grips: HVY cover: %s frames %d-%d up to %.0f deg (grip frame %d), %d-%d down (grip frame %d)",
                    rl.name, up.get(0), up.get(up.size() - 1), Math.toDegrees(ang[up.get(up.size() - 1)]), tu,
                    dn.get(dn.size() - 1), dn.get(0), td));
        }
        // the belt: each round from the box, its last run of motion up to where it lies as at the clip's end
        List<Integer> rkl = new ArrayList<>();
        for (int r : M_ROUNDS)
            if (r / 3 < F[0].length && F[0][r / 3] != null) rkl.add(r / 3);
        int[] rk = new int[rkl.size()];
        for (int i = 0; i < rk.length; i++) rk[i] = rkl.get(i);
        double[][][][] rel = new double[nf][F[0].length][][];
        for (int t = 0; t < nf; t++)
            for (int k : rk) rel[t][k] = mm(inv(F[t][X]), F[t][k]);
        int e = 0;
        if (rk.length > 0)
            for (int t = 0; t < nf; t++)
                if (m249Off(rel, rk, t, nf - 1) <= 0.0005) {
                    e = t;
                    break;
                }
        if (e > 0) {
            int a0 = e;
            while (a0 > 0 && m249Off(rel, rk, a0, a0 - 1) > 0.0001) a0--;
            List<Integer> run = new ArrayList<>();
            for (int t = a0; t <= e; t++) run.add(t);
            run = m249Thin(run);
            for (int k : rk) {
                double[][][] rr = new double[nf][][];
                for (int t = 0; t < nf; t++) rr[t] = rel[t][k];
                out.put("HVY:bt" + (3 * k), m249Curve(run, rr));
            }
            // the round the palm rides best (least moved on it frame to frame)
            int best = -1;
            double bs = 1e18;
            for (int k : rk) {
                double sum = 0;
                for (int i = 0; i + 1 < run.size(); i++) sum += dist(m249Palm(F[run.get(i)], k), m249Palm(F[run.get(i + 1)], k));
                if (sum < bs) {
                    bs = sum;
                    best = k;
                }
            }
            int t = run.get(run.size() / 2);
            out.put("HVY:belt", m249Grip(F[t], best, 3 * best));  // (its dist the round's row: the part it's on)
            log.say(String.format(Locale.US, "grips: HVY belt: %s frames %d-%d, the hand on row %d (grip frame %d)", rl.name,
                    run.get(0), run.get(run.size() - 1), 3 * best, t));
        }
        // the box: out 2 cm or more, the palm nearest its middle (within 12 cm)
        int bt = -1;
        double bd = 1e18, bm = 0;
        for (int t = 0; t < nf; t++) {
            double moved = dist(apply(F[t][X], M_MID), apply(F[t][R], M_MID));
            if (moved < 0.02) continue;
            double d = dist(m249Palm(F[t], X), M_MID);
            if (d < bd) {
                bd = d;
                bt = t;
                bm = moved;
            }
        }
        if (bt >= 0 && bd < 0.12) {
            out.put("HVY:mag", m249Grip(F[bt], X, bd));
            log.say(String.format(Locale.US, "grips: HVY mag: %s frame %d, palm %.1f cm from it, it %.1f cm out", rl.name, bt,
                    bd * 100, bm * 100));
        }
        // the handle: back 1.2 cm or more in the draw, the palm nearest it (within 9 cm)
        if (dr == null) return;
        double[][][][] D = m249Frames(b, s, tracks, n, dr);
        int sl = M_SLIDE / 3;
        bt = -1;
        bd = 1e18;
        for (int t = 0; t < D.length; t++) {
            if (sl >= D[t].length || D[t][sl] == null) continue;
            double moved = dist(apply(D[t][sl], M_RACK), apply(D[t][R], M_RACK));
            if (moved < 0.012) continue;
            double d = dist(m249Palm(D[t], sl), M_RACK);
            if (d < bd) {
                bd = d;
                bt = t;
                bm = moved;
            }
        }
        if (bt >= 0 && bd < 0.09) {
            out.put("HVY:rack", m249Grip(D[bt], sl, bd));
            log.say(String.format(Locale.US, "grips: HVY rack: %s frame %d, palm %.1f cm from it, it %.1f cm back", dr.name, bt,
                    bd * 100, bm * 100));
        }
    }

    // vr_gun.cpp: char key[16]; RackGrip { float dist; int n; int bone[24]; Aff rel[24] (3x4, row-major) }
    static void write(File f, Map<String, Grip> grips) throws IOException {
        ByteBuffer bb = ByteBuffer.allocate(grips.size() * (16 + 8 + 96 + 24 * 48)).order(ByteOrder.LITTLE_ENDIAN);
        for (Map.Entry<String, Grip> e : grips.entrySet()) {
            byte[] key = new byte[16];
            byte[] k = e.getKey().getBytes(StandardCharsets.US_ASCII);
            System.arraycopy(k, 0, key, 0, Math.min(15, k.length));
            bb.put(key);
            Grip g = e.getValue();
            int n = Math.min(24, g.rows.length);
            bb.putFloat((float) g.dist).putInt(n);
            for (int i = 0; i < 24; i++) bb.putInt(i < n ? g.rows[i] : 0);
            for (int i = 0; i < 24; i++)
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 4; c++) bb.putFloat(i < n ? (float) g.rel[i][r][c] : 0f);
        }
        try (FileOutputStream o = new FileOutputStream(f)) {
            o.write(bb.array(), 0, bb.position());
        }
    }

    private static int indexOf(byte[] b, byte[] w, int from) {
        outer:
        for (int i = from; i <= b.length - w.length; i++) {
            for (int j = 0; j < w.length; j++)
                if (b[i + j] != w[j]) continue outer;
            return i;
        }
        return -1;
    }

    private GripExtractor() {}
}
