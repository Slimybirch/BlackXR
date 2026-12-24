package com.slimybirch.blackquest.ondevice;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.IntentFilter;
import android.content.pm.PackageInstaller;
import android.content.res.ColorStateList;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import com.slimybirch.blackquest.BlackActivity;
import com.slimybirch.blackquest.DiscChoice;
import com.slimybirch.blackquest.GameImporter;
import com.slimybirch.blackquest.UpdateChecker;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

// the launcher of the on-device build: the game built here on first launch and after an update (the compile takes
// a few minutes), the hd pack converted when asked, then BlackActivity started. Once built it starts the game after
// a 15 s countdown, shown big at the top and on Play, which a tap stops to rebuild, convert textures or update. a newer
// release on GitHub shows an Update button (Updater: its apk downloaded and installed over this one).
// adb: am start -n com.slimybirch.blackquest/.ondevice.BuildActivity -e run clean|resume [--ei jobs N] [-e hd 1]
// (-e hd 1 alone converts the textures); --ez stay true stays on this screen
public class BuildActivity extends Activity {
    private TextView timer, updateText, access, disc, game, hd, status, readout;
    private LinearLayout working;  // the status, its bar and the readout: shown while a build, conversion or update runs
    private ProgressBar progress;
    private ScrollView scroll;
    private CheckBox withHd;
    private Button play, update, choose, chooseHd;
    private static final int REQUEST_HD_FOLDER = 7101, REQUEST_HD_ZIP = 7102;
    private final GameImporter importer = new GameImporter(this);
    private boolean choosing;      // the file picker is up, or its file being copied
    private File found;            // the disc (or default.xbe) the game would be read from
    private UpdateChecker.Release release;  // the newer release with an apk, or null
    private final Handler handler = new Handler(Looper.getMainLooper());
    private boolean autoStarted;   // the first build was started by itself this time
    private boolean startedHere;   // a game build started from this screen: play when it's done
    private boolean wasRunning, wasActive;
    // the readout's clock: since the work began, and the rate's window (its count of the total then)
    private long workStartMs, rateStartMs;
    private int rateDone, rateTotal;
    private boolean accessAsked;   // the access dialog was shown this run
    private AlertDialog accessDialog;
    private static final int COUNTDOWN = 15;
    private int countdown = -1;    // seconds to the game starting by itself, -1 none
    private int jobs;
    private boolean hdLooked, playAfterHd;  // the HD textures checked against this app's lists; the game after them

    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        int pad = dp(14);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad, pad, pad);

        TextView title = new TextView(this);
        title.setText("BlackQuest");
        title.setTextSize(24);
        root.addView(title);
        // (user 2026-12-09: the buttons were off the panel until it was resized: said first, and the whole panel scrolls)
        TextView resize = new TextView(this);
        resize.setText("RESIZE THIS WINDOW (drag its corner) or scroll to see every button");
        resize.setTextSize(18);
        resize.setTextColor(0xFFFFCC33);
        root.addView(resize);
        // what's running, at the top where it's always in view (user 2026-12-04: below the rest it was off the panel's
        // bottom, no bar seen through a build or an update): the step, a thick bar and a light readout
        working = new LinearLayout(this);
        working.setOrientation(LinearLayout.VERTICAL);
        status = new TextView(this);
        status.setTextSize(18);
        working.addView(status);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setProgressTintList(ColorStateList.valueOf(0xFF4CAF50));
        progress.setIndeterminateTintList(ColorStateList.valueOf(0xFF4CAF50));
        progress.setProgressBackgroundTintList(ColorStateList.valueOf(0x55FFFFFF));
        working.addView(progress, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(24)));
        readout = new TextView(this);
        readout.setTextSize(14);
        working.addView(readout);
        working.setVisibility(View.GONE);
        root.addView(working);
        TextView about = new TextView(this);
        about.setText("The game is built here on the headset from your own disc: allow file access, then put "
                + "Black.iso in /storage/emulated/0/Black, or keep it in any folder and press Choose the disc. The first build takes a few minutes, then the game "
                + "starts. HD textures: copy the HD Reimagined pack's folder into /storage/emulated/0/Black (now or "
                + "any time later) and convert it here, then turn it on in VR SETTINGS > TEXTURES > HD PACK.");
        root.addView(about);
        timer = new TextView(this);
        timer.setTextSize(26);
        timer.setVisibility(View.GONE);
        root.addView(timer);
        updateText = new TextView(this);
        updateText.setTextSize(15);
        updateText.setVisibility(View.GONE);

        access = new TextView(this);
        disc = new TextView(this);
        game = new TextView(this);
        hd = new TextView(this);
        for (TextView t : new TextView[] {access, disc, game, hd}) {
            t.setTextSize(15);
            root.addView(t);
        }

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        play = button("Play", v -> startGame());
        row.addView(play);
        update = button("Update", v -> startUpdate());
        update.setVisibility(View.GONE);
        row.addView(update);
        row.addView(button("Build the game", v -> startBuild(false, withHd.isChecked())));
        row.addView(button("Rebuild from scratch", v -> startBuild(true, false)));
        row.addView(button("Convert HD textures", v -> startHd()));
        row.addView(button("Stop", v -> {
            countdown = -1;
            Job.stopRequested = true;
            Spawn.killAll();
        }));
        root.addView(row);
        LinearLayout row2 = new LinearLayout(this);
        row2.setOrientation(LinearLayout.HORIZONTAL);
        row2.addView(button("File access", v -> openAccessSettings()));
        choose = button("Choose the disc", v -> chooseDisc());
        row2.addView(choose);
        chooseHd = button("Choose the HD pack", v -> chooseHdPack());
        row2.addView(chooseHd);
        row2.addView(button("Licenses", v -> showLicenses()));
        withHd = new CheckBox(this);
        withHd.setText("Also convert the HD textures (when the pack is there)");
        withHd.setChecked(true);
        row2.addView(withHd);
        root.addView(row2);

        // the rest of the panel: the update's notes, scrolled when long (user 2026-12-04: no build log shown here, the
        // bar, its count and time are enough; the log stays in files/logs)
        // (the notes at their full height in the panel's own scroll, user 2026-12-09)
        scroll = new ScrollView(this);
        root.addView(updateText);
        scroll.addView(root);
        setContentView(scroll);
        handleIntent(getIntent(), true);
        registerInstallReceiver();
        // asked every launch: the button shows only when github has a newer release with an apk
        UpdateChecker.check(this, true, (r, failed) -> {
            if (r == null || r.apk == null) return;
            release = r;
            update.setText("Update to " + r.tag);
            update.setVisibility(View.VISIBLE);
            updateText.setText(r.name + " is out (you have " + UpdateChecker.installedVersion(this) + ")"
                    + (r.changes.isEmpty() ? "" : ":\n" + r.changes)
                    + "\nUpdate downloads it and installs it over this one; the game is then built again (a few minutes), "
                    + "your settings, saves and HD textures stay.");
            updateText.setVisibility(View.VISIBLE);
        });
    }

    private final BroadcastReceiver installStatus = new BroadcastReceiver() {
        @Override
        public void onReceive(Context c, Intent i) {
            int st = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE);
            if (st == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                Intent confirm = i.getParcelableExtra(Intent.EXTRA_INTENT);
                if (confirm != null) startActivity(confirm.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                return;
            }
            // on success android stops this app to replace it, so this is mostly a failure's message
            final boolean ok = st == PackageInstaller.STATUS_SUCCESS;
            Updater.finished(c, ok, ok ? "Updated."
                    : "Update not installed: " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE));
        }
    };

    private void registerInstallReceiver() {
        IntentFilter f = new IntentFilter(Updater.ACTION);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(installStatus, f, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(installStatus, f);
    }

    @Override
    protected void onDestroy() {
        unregisterReceiver(installStatus);
        super.onDestroy();
    }

    private void startUpdate() {
        if (release == null || BuildService.running || Updater.busy) return;
        // android asks once whether this app may install apps; the player comes back and presses Update again
        if (!getPackageManager().canRequestPackageInstalls()) {
            Updater.status = "Allow BlackQuest to install apps on the next screen, then come back and press Update again.";
            startActivity(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + getPackageName())));
            return;
        }
        Job.stopRequested = false;
        Updater.start(this, release.apk, release.tag);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleIntent(intent, false);
    }

    private void handleIntent(Intent i, boolean first) {
        jobs = Math.max(0, i.getIntExtra("jobs", 0));
        String run = i.getStringExtra("run");
        boolean hdOnly = i.getStringExtra("hd") != null && run == null;
        if (run != null) startBuild(run.equals("clean"), i.getStringExtra("hd") != null);
        else if (hdOnly) startHd();
        else if (first && GameBuilder.ready(this) && !BuildService.running && !i.getBooleanExtra("stay", false))
            countdown = COUNTDOWN;
    }

    // any touch on the screen stops the countdown to the game, the log and texts too, which keep their own clicks
    @Override
    public boolean dispatchTouchEvent(android.view.MotionEvent e) {
        if (e.getActionMasked() == android.view.MotionEvent.ACTION_DOWN) countdown = -1;
        return super.dispatchTouchEvent(e);
    }

    private Button button(String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(v -> {
            countdown = -1;
            l.onClick(v);
        });
        return b;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }

    private void startBuild(boolean clean, boolean alsoHd) {
        if (BuildService.running || Updater.busy) return;
        if (!Places.hasAccess()) {
            askAccess();
            return;
        }
        Job.status = "Starting the build...";
        startedHere = true;
        startForegroundService(new Intent(this, BuildService.class)
                .putExtra(BuildService.EXTRA_GAME, true)
                .putExtra(BuildService.EXTRA_CLEAN, clean)
                .putExtra(BuildService.EXTRA_HD, alsoHd && HdJob.findPack(this) != null)
                .putExtra(BuildService.EXTRA_JOBS, jobs));
        BuildService.running = true;
    }

    private void startHd() {
        if (BuildService.running || Updater.busy) return;
        if (!Places.hasAccess()) {
            askAccess();
            return;
        }
        Job.status = "Starting the HD conversion...";
        startedHere = false;
        startForegroundService(new Intent(this, BuildService.class).putExtra(BuildService.EXTRA_HD, true));
        BuildService.running = true;
    }

    // the player's .iso, in whatever folder it is (DiscChoice)
    private void chooseDisc() {
        if (BuildService.running || Updater.busy || choosing) return;
        if (!Places.hasAccess()) {
            askAccess();
            return;
        }
        choosing = importer.pick();
    }

    // the HD texture pack wherever it is, unpacked or the .zip as downloaded (HdChoice)
    private void chooseHdPack() {
        if (BuildService.running || Updater.busy || choosing) return;
        if (!Places.hasAccess()) {
            askAccess();
            return;
        }
        countdown = -1;  // (the game doesn't start under the question)
        new AlertDialog.Builder(this).setTitle("Where is the HD texture pack?")
                .setMessage("A folder: the unpacked pack, with SLUS-21376 in it. A .zip: the pack as one file.")
                .setPositiveButton("A folder", (d, w) -> pickHd(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQUEST_HD_FOLDER))
                .setNeutralButton("A .zip file", (d, w) -> pickHd(new Intent(Intent.ACTION_OPEN_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), REQUEST_HD_ZIP))
                .setNegativeButton("Cancel", null)
                .show();
    }

    private void pickHd(Intent i, int request) {
        try {
            startActivityForResult(i, request);
            choosing = true;
        } catch (android.content.ActivityNotFoundException e) {
            new AlertDialog.Builder(this).setMessage("This headset has no file picker. Copy the pack's folder into "
                    + "/storage/emulated/0/Black instead.").setPositiveButton("OK", null).show();
        }
    }

    private void hdPicked(Uri uri, boolean folder) {
        // (off the screen's thread: a big zip's list, a card's folders)
        new Thread(() -> {
            String wrong = HdChoice.choose(this, uri, folder);
            handler.post(() -> {
                choosing = false;
                if (isFinishing() || isDestroyed()) return;
                if (wrong != null) {
                    new AlertDialog.Builder(this).setMessage(wrong).setPositiveButton("OK", null).show();
                    return;
                }
                withHd.setChecked(true);
                hd.setText(hdText());
                if (GameBuilder.ready(this)) startHd();  // (else the build converts them after itself)
            });
        }).start();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request == REQUEST_HD_FOLDER || request == REQUEST_HD_ZIP) {
            Uri at = result == RESULT_OK && data != null ? data.getData() : null;
            if (at == null) choosing = false;
            else hdPicked(at, request == REQUEST_HD_FOLDER);
            return;
        }
        if (request != GameImporter.REQUEST) {
            super.onActivityResult(request, result, data);
            return;
        }
        Uri uri = result == RESULT_OK && data != null ? data.getData() : null;
        if (uri == null) {
            choosing = false;
            return;
        }
        choosing = true;
        importer.choose(uri, Places.blackFolders(this).get(0), ok -> {
            choosing = false;
            found = Places.findGame(this);
            if (ok) autoStarted = false;  // (not built yet: the build starts by itself, from it)
        });
    }

    private String discText() {
        if (found != null) return "Disc: " + found;
        String gone = DiscChoice.saved(this);
        return gone != null ? "Disc: " + gone + " is not there any more (press Choose the disc)"
                : "Disc: none found (press Choose the disc)";
    }

    private void startGame() {
        if (choosing || BuildService.running || !GameBuilder.ready(this)) return;
        countdown = -1;
        startActivity(new Intent(this, BlackActivity.class));
        finish();
    }

    private final Runnable poll = new Runnable() {
        int ticks;

        @Override
        public void run() {
            boolean running = BuildService.running, ready = GameBuilder.ready(BuildActivity.this);
            access.setText(Places.hasAccess() ? "File access: allowed" : "File access: NOT allowed yet (tap File access)");
            boolean built = GameBuilder.library(BuildActivity.this).isFile();
            game.setText("Game: " + (ready ? "built" : built ? "this app was updated, the game needs building again"
                    : "not built yet"));
            if (ticks % 10 == 0) hd.setText(hdText());
            if (ticks % 4 == 0) found = Places.findGame(BuildActivity.this);
            disc.setText(discText());
            // without it nothing can be read: asked once a run by itself (the button stays for a later change of mind)
            if (!Places.hasAccess() && !accessAsked && !isFinishing()) askAccess();
            if (Places.hasAccess() && accessDialog != null && accessDialog.isShowing()) accessDialog.dismiss();
            boolean updating = Updater.busy;
            // (without a disc the game would only wait for one)
            if (found == null || choosing) countdown = -1;
            play.setEnabled(ready && !running && !updating && !choosing && found != null);
            choose.setEnabled(!running && !updating && !choosing);
            chooseHd.setEnabled(!running && !updating && !choosing);
            update.setEnabled(!running && !updating);
            // first launch (or after an update): the build starts by itself once the files can be read
            if (!ready && !running && !autoStarted && !choosing && found != null && Places.hasAccess()) {
                autoStarted = true;
                startBuild(false, withHd.isChecked());
                running = true;
            }
            // built, but the HD textures' run was cut short, or an update brought new ones and no build: done now, by
            // itself, once a run (HdJob.due: only where some were converted before)
            else if (ready && !running && !updating && !hdLooked && !choosing && !Job.stopRequested && Places.hasAccess()) {
                hdLooked = true;
                if (withHd.isChecked() && HdJob.due(BuildActivity.this) && HdJob.findPack(BuildActivity.this) != null) {
                    playAfterHd = countdown >= 0 || startedHere || UpdatedReceiver.playWhenBuilt;
                    UpdatedReceiver.playWhenBuilt = false;
                    countdown = -1;
                    startHd();
                    running = true;
                }
            }
            if (wasRunning && !running && playAfterHd) {
                playAfterHd = false;
                if (!Job.stopRequested && ready) countdown = COUNTDOWN;
            }
            // (a build after an update, UpdatedReceiver's, counts down too, however this screen was opened)
            if (wasRunning && !running && (startedHere || UpdatedReceiver.playWhenBuilt) && BuildService.gameOk && ready) {
                countdown = COUNTDOWN;
                UpdatedReceiver.playWhenBuilt = false;
            }
            wasRunning = running;
            if (countdown >= 0 && ticks % 2 == 0) {
                if (countdown == 0) {
                    startGame();
                    return;
                }
                timer.setText("Starting the game in " + countdown + " s - tap anywhere to stay here");
                timer.setVisibility(View.VISIBLE);
                play.setText("Play (" + countdown + ")");
                countdown--;
            } else if (countdown < 0) {
                timer.setVisibility(View.GONE);
                play.setText("Play");
            }
            if (updating || !Updater.status.isEmpty() && !running) status.setText(Updater.status);
            else status.setText(Job.status.isEmpty() ? (ready ? "Ready." : "") : Job.status);
            showWork(running, updating);
            ticks++;
            handler.postDelayed(this, 500);
        }
    };

    // the bar and its readout while something runs: the count of its total (files compiled, textures converted, MB
    // downloaded), the time so far and, once a few are done, about how long is left at the rate since it began; a
    // step with no count (unpacking, recompiling, linking, installing) runs the bar back and forth
    private void showWork(boolean running, boolean updating) {
        boolean active = running || updating;
        long now = System.currentTimeMillis();
        if (active && !wasActive) workStartMs = now;
        if (!active) rateStartMs = 0;
        wasActive = active;
        working.setVisibility(active || status.getText().length() > 0 ? View.VISIBLE : View.GONE);
        progress.setVisibility(active ? View.VISIBLE : View.GONE);
        readout.setVisibility(active ? View.VISIBLE : View.GONE);
        if (!active) return;
        int done = updating ? Updater.done : Job.progressDone, total = updating ? Updater.total : Job.progressTotal;
        String so_far = clock(now - workStartMs) + " so far";
        if (total <= 0) {
            progress.setIndeterminate(true);
            readout.setText(so_far);
            rateStartMs = 0;
            return;
        }
        progress.setIndeterminate(false);
        progress.setMax(total);
        progress.setProgress(Math.min(done, total));
        if (rateStartMs == 0 || total != rateTotal || done < rateDone) {
            rateStartMs = now;
            rateDone = done;
            rateTotal = total;
        }
        String left = "";
        if (done > rateDone && now - rateStartMs > 3000)
            left = ", about " + clock((now - rateStartMs) * (total - done) / (done - rateDone)) + " left";
        String count = updating ? String.format(Locale.US, "%.1f of %.1f MB", done / 1024f, total / 1024f)
                : done + " of " + total + (Job.unit.isEmpty() ? "" : " " + Job.unit);
        readout.setText(count + ", " + so_far + left);
    }

    private static String clock(long ms) {
        long s = Math.max(0, ms / 1000);
        return String.format(Locale.US, "%d:%02d", s / 60, s % 60);
    }

    private String hdText() {
        File pack = Places.hasAccess() ? HdJob.findPack(this) : null;
        String[] done = HdJob.outDir(this).list((d, n) -> n.endsWith(".ktx2"));
        int n = done == null ? 0 : done.length;
        return "HD textures: " + (pack == null ? "no pack found (press Choose the HD pack)" : "pack found (" + pack + ")")
                + ", " + n + " converted"
                + (pack == null && HdJob.due(this) ? ". This version has new ones: press Choose the HD pack to add them" : "");
    }

    @Override
    protected void onResume() {
        super.onResume();
        handler.post(poll);
    }

    @Override
    protected void onPause() {
        super.onPause();
        handler.removeCallbacks(poll);
    }

    private void askAccess() {
        accessAsked = true;
        if (accessDialog != null && accessDialog.isShowing()) return;
        accessDialog = new AlertDialog.Builder(this)
                .setTitle("File access")
                .setMessage("BlackQuest reads your disc (and the HD pack) from /storage/emulated/0/Black. On the next screen "
                        + "turn on \"Allow access to manage all files\" for BlackQuest, then come back here.")
                .setPositiveButton("Allow access", (d, w) -> openAccessSettings())
                .setNegativeButton("Not now", null)
                .show();
    }

    // as BlackActivity: the app's own all files access page, else the list of all apps', else its details (on the
    // quest that one opens in the system's own settings). any failure tries the next, and says so if none opens
    private void openAccessSettings() {
        if (Build.VERSION.SDK_INT < 30) {
            requestPermissions(new String[] {android.Manifest.permission.READ_EXTERNAL_STORAGE,
                    android.Manifest.permission.WRITE_EXTERNAL_STORAGE}, 1);
            return;
        }
        Uri pkg = Uri.parse("package:" + getPackageName());
        Intent[] tries = {
                new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, pkg),
                new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION),
                new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, pkg)};
        for (Intent i : tries) {
            try {
                startActivity(i);
                return;
            } catch (RuntimeException e) {
                // not there, or refused: the next
            }
        }
        Job.status = "No settings screen opened: allow BlackQuest's file access in the headset's Settings > Apps.";
    }

    // the notices of what the apk carries (assets/licenses, ondevice/stage_game.py gathers them)
    private void showLicenses() {
        StringBuilder sb = new StringBuilder();
        try {
            String[] names = getAssets().list("licenses");
            if (names != null)
                for (String n : names) {
                    try (InputStream in = getAssets().open("licenses/" + n)) {
                        sb.append("==== ").append(n).append(" ====\n\n")
                                .append(new String(in.readAllBytes(), StandardCharsets.UTF_8)).append("\n\n");
                    }
                }
        } catch (IOException e) {
            sb.append(e);
        }
        TextView t = new TextView(this);
        t.setText(sb);
        t.setTextSize(11);
        t.setTextIsSelectable(true);
        t.setPadding(dp(12), dp(12), dp(12), dp(12));
        ScrollView s = new ScrollView(this);
        s.addView(t);
        new AlertDialog.Builder(this).setTitle("Licenses").setView(s).setPositiveButton("OK", null).show();
    }
}
