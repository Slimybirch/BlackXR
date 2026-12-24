// pc run of the headset's HD textures' update (HdSync.java, the very code): HdSyncTest <pack's replacements folder or
// .zip> <tools> <textures_hd> [stop after n]; prints its lines and, at the end, whether it's due again
// javac -cp <android.jar> -d <tmp> ondevice/game/java/.../{HdSync,HdConvert,HdChoice,HdJob,Job,Places}.java
//   app/src/main/java/.../DiscChoice.java ondevice/scripts/{HdConvertAccess,HdSyncTest}.java
package com.slimybirch.blackquest.ondevice;

import java.awt.image.BufferedImage;
import java.io.File;
import java.nio.file.Files;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;
import javax.imageio.ImageIO;

public class HdSyncTest {
    private static List<String> read(String dir, String f) throws Exception {
        return Files.readAllLines(new File(dir, f).toPath());
    }

    public static void main(String[] a) throws Exception {
        File dest = new File(a[2]);
        HdSync s = new HdSync(read(a[1], "hd_map.txt"), read(a[1], "hd_fnv.txt"), read(a[1], "hd_ours.txt"));
        int stop = a.length > 3 ? Integer.parseInt(a[3]) : Integer.MAX_VALUE;
        AtomicInteger done = new AtomicInteger();
        System.out.println("due " + s.due(dest));
        long t = System.nanoTime();
        boolean ok = s.run(new File(a[0]), dest, new File(System.getProperty("java.io.tmpdir")), 4, Thread::new, (f, size) -> {
            BufferedImage img = ImageIO.read(f);
            int w = size[0] = img.getWidth(), h = size[1] = img.getHeight();
            byte[] px = new byte[w * h * 4];
            for (int i = 0; i < w * h; i++) {
                int c = img.getRGB(i % w, i / w);
                px[i * 4] = (byte) (c >> 16);
                px[i * 4 + 1] = (byte) (c >> 8);
                px[i * 4 + 2] = (byte) c;
                px[i * 4 + 3] = (byte) (c >>> 24);
            }
            return px;
        }, new HdSync.Host() {
            public void say(String l) { System.out.println(l); }
            public void progress(int d, int total) { done.set(d); }
            public boolean stopped() { return done.get() >= stop; }
        });
        System.out.printf("finished %b, due %b, %.1f s%n", ok, s.due(dest), (System.nanoTime() - t) / 1e9);
    }
}
