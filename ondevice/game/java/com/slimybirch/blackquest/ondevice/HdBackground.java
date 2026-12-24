package com.slimybirch.blackquest.ondevice;

import android.content.Context;

// the apk with the game in it (built on a pc) has no launcher to convert after an update, so an adb install kept the
// old textures for good (user 2026-12-23): brought up to its lists behind the game, when there are some already and the
// pack is on the headset. The game takes them in when it's done (native/vulkan.cpp hd::List)
public final class HdBackground {
    private static boolean started;

    public static synchronized void start(Context c) {
        Context ctx = c.getApplicationContext();
        if (started || !Places.hasAccess()) return;
        started = true;
        new Thread(() -> {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_BACKGROUND);
            if (HdJob.due(ctx) && HdJob.findPack(ctx) != null) new HdJob(ctx, true).run();
        }, "hd").start();
    }

    private HdBackground() {}
}
