package com.slimybirch.blackquest;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.WindowManager;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.util.Arrays;
import java.util.function.Consumer;

// Takes the disc image the player picks with Android's file picker: read where it lies when it has a path (DiscChoice),
// else (a cloud drive, no all files access) copied into the folder the game is read from. The copy is written as .part and renamed at the end: the game looks for
// any .iso there every second and would open a half written one.
public final class GameImporter {
    public static final int REQUEST = 0x8A11;
    private static final String TAG = "BlackImport";
    private static final byte[] MAGIC = "MICROSOFT*XBOX*MEDIA".getBytes();
    // where the volume descriptor sits: the game partition alone, redump, XGD3, XGD1 video offsets
    private static final long[] PARTITIONS = {0, 0x18300000L, 0xFD90000L, 0x2080000L};
    private static final int BUFFER = 4 << 20;

    private final Activity activity;
    private final Handler main = new Handler(Looper.getMainLooper());
    private volatile boolean cancelled;

    public GameImporter(Activity activity) {
        this.activity = activity;
    }

    // the picker; any file type, since phones rarely know a type for .iso
    public boolean pick() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*");
        try {
            activity.startActivityForResult(i, REQUEST);
            return true;
        } catch (ActivityNotFoundException e) {
            message("Choose the disc", "This device has no file picker to choose the disc image with.", null);
            return false;
        }
    }

    // the picked file remembered where it is, or copied into dir; done runs on the main thread with true once it's set
    public void choose(Uri uri, File dir, Consumer<Boolean> done) {
        new Thread(() -> {
            File f = DiscChoice.resolve(activity, uri);
            Boolean image = null;
            if (f != null) {
                try (FileInputStream in = new FileInputStream(f)) {
                    image = isXboxImage(in.getChannel());
                } catch (java.io.IOException e) {
                    Log.i(TAG, f + " cannot be read: " + e);
                }
            }
            Boolean ok = image;
            main.post(() -> {
                if (activity.isFinishing() || activity.isDestroyed()) return;
                if (ok == null) {
                    copy(uri, dir, done);
                } else if (!ok) {
                    message("Choose the disc", f.getName() + " is not an Xbox disc image.", () -> done.accept(false));
                } else if (!DiscChoice.save(activity, f)) {
                    message("Choose the disc", "The choice could not be saved.", () -> done.accept(false));
                } else {
                    Log.i(TAG, "disc: " + f);
                    done.accept(true);
                }
            });
        }, "DiscChoice").start();
    }

    // the picked file into dir; done runs on the main thread with true once the image is in place
    private void copy(Uri uri, File dir, Consumer<Boolean> done) {
        String name = displayName(uri);
        long size = size(uri);
        if (name == null || !name.toLowerCase().endsWith(".iso")) {
            message("Choose the disc", "Choose the game's disc image, a file ending in .iso.", () -> done.accept(false));
            return;
        }
        dir.mkdirs();
        if (size > 0 && dir.getUsableSpace() < size + (64L << 20)) {
            message("Not enough space", String.format("The disc image needs %.1f GB free, there are %.1f GB.",
                    size / 1e9, dir.getUsableSpace() / 1e9), () -> done.accept(false));
            return;
        }

        ProgressBar bar = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        bar.setIndeterminate(size <= 0);
        TextView text = new TextView(activity);
        text.setText("Starting…");
        LinearLayout box = new LinearLayout(activity);
        box.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(20 * activity.getResources().getDisplayMetrics().density);
        box.setPadding(pad, pad / 2, pad, 0);
        box.addView(bar);
        box.addView(text);
        cancelled = false;
        AlertDialog progress = new AlertDialog.Builder(activity)
                .setTitle("Importing " + name)
                .setView(box)
                .setCancelable(false)
                .setNegativeButton("Cancel", (d, w) -> cancelled = true)
                .show();
        progress.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        File part = new File(dir, name + ".part");
        File iso = new File(dir, name);
        new Thread(() -> {
            String error = null;
            try (ParcelFileDescriptor pfd = activity.getContentResolver().openFileDescriptor(uri, "r");
                 FileInputStream in = new FileInputStream(pfd.getFileDescriptor());
                 FileChannel src = in.getChannel()) {
                if (isXboxImage(src) == Boolean.FALSE) {
                    error = name + " is not an Xbox disc image.";
                } else {
                    try (FileOutputStream out = new FileOutputStream(part); FileChannel dst = out.getChannel()) {
                        ByteBuffer buf = ByteBuffer.allocateDirect(BUFFER);
                        long copied = 0, shown = 0;
                        while (!cancelled && src.read(buf) > 0) {
                            buf.flip();
                            while (buf.hasRemaining()) copied += dst.write(buf);
                            buf.clear();
                            if (copied - shown >= (16L << 20)) {
                                shown = copied;
                                long c = copied;
                                main.post(() -> show(bar, text, c, size));
                            }
                        }
                        out.getFD().sync();
                        if (!cancelled && size > 0 && copied != size) error = "The copy stopped early.";
                    }
                }
            } catch (Exception e) {
                Log.w(TAG, "import failed", e);
                error = "The copy failed: " + e.getMessage();
            }
            boolean ok = error == null && !cancelled && part.renameTo(iso);
            if (!ok) {
                part.delete();
                if (error == null && !cancelled) error = "The image could not be put in place.";
            }
            String why = error;
            main.post(() -> {
                progress.dismiss();
                if (ok) {
                    Log.i(TAG, "imported " + iso);
                    message("Game imported", name + " is in place. The game starts in a moment.", () -> done.accept(true));
                } else if (why != null) {
                    message("Import failed", why, () -> done.accept(false));
                } else {
                    done.accept(false);  // cancelled
                }
            });
        }, "GameImport").start();
    }

    private static void show(ProgressBar bar, TextView text, long copied, long size) {
        if (size > 0) {
            bar.setProgress((int) (copied * 1000 / size));
            text.setText(String.format("%.2f of %.2f GB", copied / 1e9, size / 1e9));
        } else {
            text.setText(String.format("%.2f GB", copied / 1e9));
        }
    }

    // null when the file cannot be read out of order (some cloud drives stream it): copied unchecked then, the game
    // tells of a wrong image itself. Positional reads leave the channel at the start for the copy.
    private static Boolean isXboxImage(FileChannel ch) {
        ByteBuffer b = ByteBuffer.allocate(MAGIC.length);
        try {
            for (long part : PARTITIONS) {
                b.clear();
                if (ch.read(b, part + 32 * 2048) == MAGIC.length && Arrays.equals(b.array(), MAGIC)) return true;
            }
            return false;
        } catch (Exception e) {
            Log.i(TAG, "image not checked, no seeking: " + e);
            return null;
        }
    }

    private String displayName(Uri uri) {
        try (Cursor c = activity.getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) return new File(c.getString(0)).getName();
        } catch (Exception e) {
            // fall back on the path
        }
        String last = uri.getLastPathSegment();
        return last == null ? null : new File(last).getName();
    }

    private long size(Uri uri) {
        try (Cursor c = activity.getContentResolver().query(uri, new String[] {OpenableColumns.SIZE}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) return c.getLong(0);
        } catch (Exception e) {
            // unknown: the progress has no end then
        }
        return -1;
    }

    private void message(String title, String text, Runnable after) {
        new AlertDialog.Builder(activity)
                .setTitle(title)
                .setMessage(text)
                .setPositiveButton("OK", null)
                .setOnDismissListener(d -> {
                    if (after != null) after.run();
                })
                .show();
    }
}
