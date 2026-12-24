package com.slimybirch.blackquest.ondevice;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

// builder/HdPack.cs's Convert, on the headset: the HD Reimagined pack (PCSX2's DDS DXT1/DXT5 and PNG) to the game's
// textures_hd/<xbox hash>.ktx2, paired by tools/hd_map.txt. The same output: the pack's own DXT blocks and mips from
// the size cap down; images without mips, and PNGs, shrunk, mipped and BC3-encoded the same way. Plain java (no
// android): ondevice/scripts/HdCompare runs it on the pc against the Builder's output
final class HdConvert {
    static final int BC1 = 133, BC3 = 137;  // VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC3_UNORM_BLOCK
    static final int CAP = 1024;            // the Builder's size cap

    // a PNG's RGBA, from android's decoder on the headset or java's on the pc
    interface ImageReader {
        byte[] read(File f, int[] size) throws IOException;  // size: {w, h}
    }

    static final class Dds {
        int w, h, format;
        final List<byte[]> levels = new ArrayList<>();
    }

    static int blocks(int n) {
        return Math.max(1, (n + 3) / 4);
    }

    private static int i32(byte[] b, int o) {
        return (b[o] & 0xFF) | (b[o + 1] & 0xFF) << 8 | (b[o + 2] & 0xFF) << 16 | (b[o + 3] & 0xFF) << 24;
    }

    private static int u16(byte[] b, int o) {
        return (b[o] & 0xFF) | (b[o + 1] & 0xFF) << 8;
    }

    static Dds readDds(byte[] b) {
        if (b.length < 128 || b[0] != 'D' || b[1] != 'D' || b[2] != 'S') return null;
        Dds d = new Dds();
        d.h = i32(b, 12);
        d.w = i32(b, 16);
        String four = new String(b, 84, 4, java.nio.charset.StandardCharsets.US_ASCII);
        if (four.equals("DXT5")) d.format = BC3;
        else if (four.equals("DXT1")) d.format = BC1;
        else return null;
        int mips = Math.max(1, i32(b, 28));
        int block = d.format == BC1 ? 8 : 16, at = 128;
        for (int l = 0; l < mips; l++) {
            int w = Math.max(1, d.w >> l), h = Math.max(1, d.h >> l);
            int n = blocks(w) * blocks(h) * block;
            if (at + n > b.length) break;
            byte[] lv = new byte[n];
            System.arraycopy(b, at, lv, 0, n);
            d.levels.add(lv);
            at += n;
        }
        return d.levels.isEmpty() ? null : d;
    }

    // a DXT level to RGBA
    static byte[] decode(byte[] blocks, int w, int h, int format) {
        byte[] px = new byte[w * h * 4];
        int bw = blocks(w), bh = blocks(h), size = format == BC1 ? 8 : 16;
        int[] pal = new int[16];
        int[] alpha = new int[8];
        for (int by = 0; by < bh; by++)
            for (int bx = 0; bx < bw; bx++) {
                int o = (by * bw + bx) * size;
                int c = format == BC3 ? o + 8 : o;
                int c0 = u16(blocks, c), c1 = u16(blocks, c + 2);
                rgb565(c0, pal, 0);
                rgb565(c1, pal, 4);
                boolean four = c0 > c1 || format == BC3;
                for (int k = 0; k < 3; k++) {
                    pal[8 + k] = (four ? (2 * pal[k] + pal[4 + k]) / 3 : (pal[k] + pal[4 + k]) / 2) & 0xFF;
                    pal[12 + k] = (four ? (pal[k] + 2 * pal[4 + k]) / 3 : 0) & 0xFF;
                }
                pal[3] = pal[7] = pal[11] = 255;
                pal[15] = four ? 255 : 0;
                long idx = i32(blocks, c + 4) & 0xFFFFFFFFL;
                long aidx = 0;
                if (format == BC3) {
                    alpha[0] = blocks[o] & 0xFF;
                    alpha[1] = blocks[o + 1] & 0xFF;
                    for (int k = 2; k < 8; k++)
                        alpha[k] = (alpha[0] > alpha[1] ? ((8 - k) * alpha[0] + (k - 1) * alpha[1]) / 7
                                : k < 6 ? ((6 - k) * alpha[0] + (k - 1) * alpha[1]) / 5 : k == 6 ? 0 : 255) & 0xFF;
                    for (int k = 0; k < 6; k++) aidx |= (long) (blocks[o + 2 + k] & 0xFF) << (8 * k);
                }
                for (int i = 0; i < 16; i++) {
                    int x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                    if (x >= w || y >= h) continue;
                    int p = (y * w + x) * 4, s = (int) ((idx >> (2 * i)) & 3) * 4;
                    px[p] = (byte) pal[s];
                    px[p + 1] = (byte) pal[s + 1];
                    px[p + 2] = (byte) pal[s + 2];
                    px[p + 3] = (byte) (format == BC3 ? alpha[(int) ((aidx >> (3 * i)) & 7)] : pal[s + 3]);
                }
            }
        return px;
    }

    static void rgb565(int c, int[] o, int at) {
        int r = c >> 11 & 31, g = c >> 5 & 63, b = c & 31;
        o[at] = r << 3 | r >> 2;
        o[at + 1] = g << 2 | g >> 4;
        o[at + 2] = b << 3 | b >> 2;
    }

    // a 2x2 box filter's half; size gets the new {w, h}
    static byte[] half(byte[] px, int w, int h, int[] size) {
        int nw = Math.max(1, w / 2), nh = Math.max(1, h / 2);
        byte[] o = new byte[nw * nh * 4];
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                int x0 = Math.min(2 * x, w - 1), x1 = Math.min(2 * x + 1, w - 1);
                int y0 = Math.min(2 * y, h - 1), y1 = Math.min(2 * y + 1, h - 1);
                for (int c = 0; c < 4; c++)
                    o[(y * nw + x) * 4 + c] = (byte) (((px[(y0 * w + x0) * 4 + c] & 0xFF) + (px[(y0 * w + x1) * 4 + c] & 0xFF)
                            + (px[(y1 * w + x0) * 4 + c] & 0xFF) + (px[(y1 * w + x1) * 4 + c] & 0xFF) + 2) / 4);
            }
        size[0] = nw;
        size[1] = nh;
        return o;
    }

    // RGBA to BC3: endpoints from the block's colour bounding box, inset; alpha from its range (as HdPack.cs)
    static byte[] encodeBc3(byte[] px, int w, int h) {
        int bw = blocks(w), bh = blocks(h);
        byte[] o = new byte[bw * bh * 16];
        int[] blk = new int[64];
        int[] pal = new int[16];
        for (int by = 0; by < bh; by++)
            for (int bx = 0; bx < bw; bx++) {
                for (int i = 0; i < 16; i++) {
                    int x = Math.min(bx * 4 + (i & 3), w - 1), y = Math.min(by * 4 + (i >> 2), h - 1);
                    for (int c = 0; c < 4; c++) blk[i * 4 + c] = px[(y * w + x) * 4 + c] & 0xFF;
                }
                int at = (by * bw + bx) * 16;
                int amin = 255, amax = 0;
                for (int i = 0; i < 16; i++) {
                    amin = Math.min(amin, blk[i * 4 + 3]);
                    amax = Math.max(amax, blk[i * 4 + 3]);
                }
                o[at] = (byte) amax;
                o[at + 1] = (byte) amin;
                long abits = 0;
                for (int i = 0; i < 16; i++) {
                    int a = blk[i * 4 + 3], code;
                    if (amax == amin) code = 0;
                    else {
                        // c#'s Math.Round: halves to even, as rint
                        int step = (int) Math.rint((amax - a) * 7.0 / (amax - amin));  // 0 = max .. 7 = min
                        code = step == 0 ? 0 : step == 7 ? 1 : step + 1;
                    }
                    abits |= (long) code << (3 * i);
                }
                for (int k = 0; k < 6; k++) o[at + 2 + k] = (byte) (abits >> (8 * k));
                int[] mn = {255, 255, 255}, mx = {0, 0, 0};
                for (int i = 0; i < 16; i++)
                    for (int c = 0; c < 3; c++) {
                        mn[c] = Math.min(mn[c], blk[i * 4 + c]);
                        mx[c] = Math.max(mx[c], blk[i * 4 + c]);
                    }
                for (int c = 0; c < 3; c++) {
                    int inset = (mx[c] - mn[c]) / 16;
                    mn[c] += inset;
                    mx[c] -= inset;
                }
                int c0 = to565(mx), c1 = to565(mn);
                if (c0 < c1) {
                    int t = c0;
                    c0 = c1;
                    c1 = t;
                }
                rgb565(c0, pal, 0);
                rgb565(c1, pal, 4);
                for (int k = 0; k < 3; k++) {
                    pal[8 + k] = ((2 * pal[k] + pal[4 + k]) / 3) & 0xFF;
                    pal[12 + k] = ((pal[k] + 2 * pal[4 + k]) / 3) & 0xFF;
                }
                long idx = 0;
                for (int i = 0; i < 16; i++) {
                    int best = 0, bd = Integer.MAX_VALUE;
                    for (int s = 0; s < 4; s++) {
                        int d = 0;
                        for (int c = 0; c < 3; c++) {
                            int e = blk[i * 4 + c] - pal[s * 4 + c];
                            d += e * e;
                        }
                        if (d < bd) {
                            bd = d;
                            best = s;
                        }
                    }
                    idx |= (long) best << (2 * i);
                }
                o[at + 8] = (byte) c0;
                o[at + 9] = (byte) (c0 >> 8);
                o[at + 10] = (byte) c1;
                o[at + 11] = (byte) (c1 >> 8);
                for (int k = 0; k < 4; k++) o[at + 12 + k] = (byte) (idx >> (8 * k));
            }
        return o;
    }

    static int to565(int[] c) {
        return ((c[0] * 31 + 127) / 255 << 11 | (c[1] * 63 + 127) / 255 << 5 | (c[2] * 31 + 127) / 255) & 0xFFFF;
    }

    // KTX2: the 80-byte header, the level index, the levels (16-aligned), no DFD (the loader doesn't read it)
    static byte[] ktx2(int format, int w, int h, List<byte[]> levels) {
        int n = levels.size(), at = 80 + 24 * n;
        long[] offs = new long[n];
        for (int i = 0; i < n; i++) {
            at = (at + 15) & ~15;
            offs[i] = at;
            at += levels.get(i).length;
        }
        byte[] b = new byte[at];
        byte[] id = {(byte) 0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, (byte) 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
        System.arraycopy(id, 0, b, 0, id.length);
        int[] head = {format, 1, w, h, 0, 0, 1, n, 0};
        for (int i = 0; i < head.length; i++) put(b, 12 + 4 * i, head[i], 4);
        for (int i = 0; i < n; i++) {
            put(b, 80 + 24 * i, offs[i], 8);
            put(b, 88 + 24 * i, levels.get(i).length, 8);
            put(b, 96 + 24 * i, levels.get(i).length, 8);
            System.arraycopy(levels.get(i), 0, b, (int) offs[i], levels.get(i).length);
        }
        return b;
    }

    private static void put(byte[] b, int o, long v, int n) {
        for (int i = 0; i < n; i++) b[o + i] = (byte) (v >> (8 * i));
    }

    // one pack image to its ktx2's bytes
    static byte[] convertOne(File src, int cap, ImageReader images) throws IOException {
        if (src.getName().toLowerCase(Locale.ROOT).endsWith(".dds")) {
            Dds d = readDds(Files.readAllBytes(src.toPath()));
            if (d == null) throw new IOException("not a DXT1/DXT5 DDS");
            // the pack's own mips from the cap down: nothing re-encoded
            int start = 0;
            while (start + 1 < d.levels.size() && Math.max(d.w >> start, d.h >> start) > cap) start++;
            int w = Math.max(1, d.w >> start), h = Math.max(1, d.h >> start);
            if (d.levels.size() - start >= 2 || (w <= 4 && h <= 4))
                return ktx2(d.format, w, h, d.levels.subList(start, d.levels.size()));
            // one level: decoded, shrunk, mipped, encoded
            return encoded(decode(d.levels.get(start), w, h, d.format), w, h, cap);
        }
        int[] size = new int[2];
        byte[] px = images.read(src, size);
        return encoded(px, size[0], size[1], cap);
    }

    static byte[] encoded(byte[] px, int w, int h, int cap) {
        int[] size = {w, h};
        while (Math.max(size[0], size[1]) > cap) px = half(px, size[0], size[1], size);
        int w0 = size[0], h0 = size[1];
        List<byte[]> levels = new ArrayList<>();
        levels.add(encodeBc3(px, size[0], size[1]));
        while (size[0] > 1 || size[1] > 1) {
            px = half(px, size[0], size[1], size);
            levels.add(encodeBc3(px, size[0], size[1]));
        }
        return ktx2(BC3, w0, h0, levels);
    }

    // the pack's images folder: <pack>/SLUS-21376/replacements, <pack>/replacements or the pack itself, with DDSs in it
    static File findReplacements(File pack) {
        for (File d : new File[] {new File(pack, "SLUS-21376/replacements"), new File(pack, "replacements"), pack}) {
            File[] dds = d.listFiles((dir, n) -> n.toLowerCase(Locale.ROOT).endsWith(".dds"));
            if (dds != null && dds.length > 0) return d;
        }
        return null;
    }

    // hd_map.txt: xbox hash -> pack file
    static List<String[]> readMap(List<String> lines) {
        List<String[]> out = new ArrayList<>();
        for (String line : lines) {
            if (line.startsWith("#") || line.trim().isEmpty()) continue;
            String[] f = line.split(" ");
            if (f.length >= 2) out.add(new String[] {f[0], f[1]});
        }
        return out;
    }

    // written beside, then renamed: a stop half way never leaves a cut-short texture the loader would take
    static void write(File out, byte[] data) throws IOException {
        File tmp = new File(out.getPath() + ".tmp");
        try (FileOutputStream o = new FileOutputStream(tmp)) {
            o.write(data);
        } catch (IOException e) {
            tmp.delete();
            throw e;
        }
        if (!tmp.renameTo(out)) {
            out.delete();
            if (!tmp.renameTo(out)) throw new IOException("cannot rename " + tmp);
        }
    }
}
