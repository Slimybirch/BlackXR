package com.slimybirch.blackquest;

import android.Manifest;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;
import android.provider.Settings;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.widget.Toast;

import java.io.File;
import java.util.ArrayList;
import java.util.List;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

// SDL's activity running libmain.so. The game goes in the Black folder on the phone's storage
// (/storage/emulated/0/Black) or at the top of an SD card. Reading it needs all files access, a special access Android grants on a settings page
// of its own, never among the app's ordinary permissions. This asks for it and says where the game goes, each time
// the app comes back without them; the game itself waits and starts as soon as it finds the files.
// At launch it also asks GitHub for a newer release (UpdateChecker) and tells of it once nothing else is asked.
public class BlackActivity extends SDLActivity {
    static final String SHARED = "Black";
    // a Meta Quest (BlackQuest's headset): its dialogs say headset, and once the game's in VR an Android dialog isn't
    // seen, so the update notice goes to the settings panel instead (native/ui.cpp)
    static final boolean QUEST = Build.MANUFACTURER.equalsIgnoreCase("Oculus") || Build.MANUFACTURER.equalsIgnoreCase("Meta");
    private static String device() { return QUEST ? "headset" : "phone"; }
    private static native void nativeUpdateNotice(String text);

    private AlertDialog dialog;  // the one up, at most one at a time
    private boolean notNow;      // the player turned the access down this run
    private boolean resumed;
    private UpdateChecker.Release update;  // a newer release not shown yet
    private final GameImporter importer = new GameImporter(this);
    private boolean importing;  // the file picker or the copy is up: nothing else is asked meanwhile
    private boolean checking;   // a check asked from the menu is under way

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    // the on-device build (BuildConfig.ONDEVICE, -Pondevice): libmain.so is the one the headset linked, in the app's
    // files (ondevice.GameBuilder), not in the apk. Without it (started before the build is done) SDL3 alone loads
    // and the build screen takes over
    private boolean noGame;

    private File ondeviceLibrary() {
        return new File(getFilesDir(), "game/libmain.so");
    }

    @Override
    public void loadLibraries() {
        if (!BuildConfig.ONDEVICE) {
            super.loadLibraries();
            return;
        }
        System.loadLibrary("SDL3");
        File lib = ondeviceLibrary();
        noGame = !lib.isFile() || !builtByThisApk();
        if (!noGame) System.load(lib.getPath());
    }

    // the build's stamp names the toolchain (and host) it was linked with: an older one is built again after an update
    private boolean builtByThisApk() {
        try (java.io.InputStream ver = getAssets().open("toolchain.ver");
             java.io.InputStream stamp = new java.io.FileInputStream(new File(getFilesDir(), "game/stamp"))) {
            String want = new String(ver.readAllBytes(), java.nio.charset.StandardCharsets.UTF_8).trim();
            String have = new String(stamp.readAllBytes(), java.nio.charset.StandardCharsets.UTF_8).trim().split(" ")[0];
            return want.equals(have);
        } catch (java.io.IOException e) {
            return false;
        }
    }

    @Override
    protected String getMainSharedObject() {
        return BuildConfig.ONDEVICE ? ondeviceLibrary().getPath() : super.getMainSharedObject();
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (noGame) {
            startActivity(new Intent().setClassName(this, getPackageName() + ".ondevice.BuildActivity"));
            finish();
            return;
        }
        for (View v : new View[] {mSurface, mLayout})
            if (v != null) v.setOnCapturedPointerListener(BlackActivity::onCapturedPointer);
        // co-op's room codes (coop_online.cpp): epic's java side started before the game's add-on uses it. through
        // reflection: an apk built without epic's package (no out/eos) runs on, DIRECT IP only
        try {
            System.loadLibrary("EOSSDK");
            Class.forName("com.epicgames.mobile.eossdk.EOSSDK").getMethod("init", android.app.Activity.class).invoke(null, this);
        } catch (Throwable t) {
            android.util.Log.i("BLACK", "room codes: no epic online services in this apk (" + t + ")");
        }
        File own = getExternalFilesDir(null);
        if (own != null) new File(own, "assets").mkdirs();
        // every launch unless turned off: a newer release is shown once nothing else is asked
        if (UpdateChecker.startupCheck(this)) {
            UpdateChecker.check(this, false, (r, failed) -> {
                if (r == null) return;
                update = r;
                tellOfUpdate();
            });
        }
    }

    // STARTUP UPDATE CHECK in the options menu, from the game's thread
    // blackquest (user 2026-12-18, the arms): the headset's body tracking allowed (the native side asks, at most once
    // a second); not yet: the player asked once, the game going on without it meanwhile
    private static final String BODY_TRACKING = "com.oculus.permission.BODY_TRACKING";
    private volatile boolean bodyAsked = false;
    public boolean bodyTrackingAllowed() {
        if (checkSelfPermission(BODY_TRACKING) == android.content.pm.PackageManager.PERMISSION_GRANTED) return true;
        if (!bodyAsked) {
            bodyAsked = true;
            runOnUiThread(() -> {
                try {
                    requestPermissions(new String[] {BODY_TRACKING}, 0x426D);
                } catch (Exception e) {
                    android.util.Log.w("BlackXR", "body tracking permission not asked: " + e);
                }
            });
        }
        return false;
    }

    public boolean isStartupCheckEnabled() {
        return UpdateChecker.startupCheck(this);
    }

    public void setStartupCheckEnabled(boolean on) {
        UpdateChecker.setStartupCheck(this, on);
    }

    // A controller some phones' game services pass on as a virtual device (MIUI's took a DualShock 4 on a Redmi Note
    // 8 Pro): SDL sees no controller in it and drops its input. Its buttons and sticks go to the game as port 0's
    // here (native/input.cpp); a controller SDL has goes its own way as before.
    private static native void nativeLooseKey(int keyCode, boolean down);
    private static native void nativeLooseAxes(float lx, float ly, float rx, float ry, float lt, float rt, float hx,
                                               float hy);
    private static native void nativeLooseRelease();

    private static boolean loose(InputEvent e, int sources) {
        return !mBrokenLibraries && (e.getSource() & sources) != 0
                && !SDLControllerManager.isDeviceSDLJoystick(e.getDeviceId());
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent e) {
        boolean pad = KeyEvent.isGamepadButton(e.getKeyCode()) || (e.getKeyCode() >= KeyEvent.KEYCODE_DPAD_UP
                && e.getKeyCode() <= KeyEvent.KEYCODE_DPAD_RIGHT);
        if (pad && loose(e, InputDevice.SOURCE_GAMEPAD | InputDevice.SOURCE_JOYSTICK)) {
            if (e.getRepeatCount() == 0) nativeLooseKey(e.getKeyCode(), e.getAction() == KeyEvent.ACTION_DOWN);
            return true;
        }
        return super.dispatchKeyEvent(e);
    }

    @Override
    public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (loose(e, InputDevice.SOURCE_JOYSTICK) && e.getActionMasked() == MotionEvent.ACTION_MOVE) {
            // the right stick on Z and RZ, the triggers on LTRIGGER and RTRIGGER or BRAKE and GAS, as Android has them
            nativeLooseAxes(e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y),
                    e.getAxisValue(MotionEvent.AXIS_Z), e.getAxisValue(MotionEvent.AXIS_RZ),
                    Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)),
                    Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)),
                    e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y));
            return true;
        }
        return super.dispatchGenericMotionEvent(e);
    }

    // The mouse while the game holds it (SDL's relative mode, Android's pointer capture). SDL's own handler passes on
    // only moves with no button held and the wheel: clicks and the moves while firing were lost. Each sample of a
    // batch is a move of its own, as SDL's C side takes them.
    private static boolean onCapturedPointer(View view, MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_MOVE:
            case MotionEvent.ACTION_HOVER_MOVE:
                for (int h = 0; h < e.getHistorySize(); h++)
                    onNativeMouse(0, MotionEvent.ACTION_MOVE, e.getHistoricalX(h), e.getHistoricalY(h), true);
                onNativeMouse(0, MotionEvent.ACTION_MOVE, e.getX(), e.getY(), true);
                return true;
            case MotionEvent.ACTION_BUTTON_PRESS:
                onNativeMouse(e.getButtonState(), MotionEvent.ACTION_DOWN, 0, 0, true);
                return true;
            case MotionEvent.ACTION_BUTTON_RELEASE:
                onNativeMouse(e.getButtonState(), MotionEvent.ACTION_UP, 0, 0, true);
                return true;
            case MotionEvent.ACTION_SCROLL:
                onNativeMouse(0, MotionEvent.ACTION_SCROLL, e.getAxisValue(MotionEvent.AXIS_HSCROLL),
                        e.getAxisValue(MotionEvent.AXIS_VSCROLL), false);
                return true;
            default:
                // the down and up a press brings with it: the button events above carry it
                return true;
        }
    }

    // CHECK FOR UPDATES in the options menu, from the game's thread: the answer always shows, up to date or offline
    public void checkForUpdates() {
        runOnUiThread(() -> {
            if (checking) return;
            checking = true;
            Toast.makeText(this, "Checking for updates…", Toast.LENGTH_SHORT).show();
            UpdateChecker.check(this, true, (r, failed) -> {
                checking = false;
                if (r != null) {
                    update = r;
                    tellOfUpdate();
                    return;
                }
                if (isFinishing() || (dialog != null && dialog.isShowing())) return;
                String msg = failed ? "Couldn't reach GitHub. Check your internet connection and try again."
                                    : "You have the latest version (" + UpdateChecker.installedVersion(this) + ").";
                if (QUEST) {
                    nativeUpdateNotice(failed ? "UPDATE CHECK FAILED: no connection" : "UP TO DATE ("
                            + UpdateChecker.installedVersion(this) + ")");
                    return;
                }
                dialog = new AlertDialog.Builder(this)
                        .setTitle(failed ? "Update check failed" : "No update")
                        .setMessage(msg)
                        .setPositiveButton("OK", null)
                        .show();
            });
        });
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        if (!BuildConfig.ONDEVICE) com.slimybirch.blackquest.ondevice.HdBackground.start(this);
        askForGame();
        tellOfUpdate();
    }

    @Override
    protected void onPause() {
        resumed = false;
        super.onPause();
    }

    // SDL's older immersive flags don't always come back after a dialog (MIUI on Android 11 kept the status bar):
    // the bars are hidden again each time the game has the focus, a swipe shows them for a moment
    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) hideSystemBars();
        else if (!mBrokenLibraries) nativeLooseRelease();  // its ups go elsewhere while the game is not in front
    }

    @SuppressWarnings("deprecation")
    private void hideSystemBars() {
        if (Build.VERSION.SDK_INT < 30) {
            // Android 10: the older immersive flags
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                    | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
            return;
        }
        WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.hide(WindowInsets.Type.systemBars());
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
    }

    // Android 11 on has all files access, a page of its own in the settings; Android 10 the storage permission, with
    // the legacy storage the manifest asks for
    private static final boolean ALL_FILES_ACCESS = Build.VERSION.SDK_INT >= 30;
    private static final int STORAGE_REQUEST = 0x426C;
    private boolean storageAsked;  // the permission was asked for this run

    private boolean hasStorageAccess() {
        if (ALL_FILES_ACCESS) return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
                && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void askForGame() {
        if (importing || (dialog != null && dialog.isShowing())) return;
        File own = getExternalFilesDir(null);
        if (own != null && hasGame(new File(own, "assets"))) return;
        if (!hasStorageAccess()) {
            if (!notNow) askAllFilesAccess();
            return;
        }
        if (DiscChoice.get(this) != null) return;
        File shared = new File(Environment.getExternalStorageDirectory(), SHARED);
        shared.mkdirs();
        if (hasGame(shared) || hasGame(new File(shared, "assets"))) return;
        for (File card : cardFolders())
            if (hasGame(card) || hasGame(new File(card, "assets"))) return;
        tellWhereTheGameGoes();
    }

    // the Black folder on each SD card or USB stick mounted, as native/game_files.cpp looks in them
    private List<File> cardFolders() {
        List<File> out = new ArrayList<>();
        if (!ALL_FILES_ACCESS) {
            // Android 10: each card's root above the app's own folder on it, <root>/Android/data/<package>/files
            File[] own = getExternalFilesDirs(null);
            for (int i = 1; i < own.length; i++) {
                File root = own[i];
                for (int up = 0; root != null && up < 4; up++) root = root.getParentFile();
                if (root != null) out.add(new File(root, SHARED));
            }
            return out;
        }
        StorageManager sm = getSystemService(StorageManager.class);
        if (sm == null) return out;
        for (StorageVolume v : sm.getStorageVolumes()) {
            File root = v.getDirectory();
            if (v.isPrimary() || root == null || !Environment.MEDIA_MOUNTED.equals(v.getState())) continue;
            out.add(new File(root, SHARED));
        }
        return out;
    }

    // the same folders for native/game_files.cpp, from the game's thread: some phones (a Sony on Android 11) don't let
    // the app list /storage, though each card's folder opens
    public String[] cardFolderPaths() {
        List<File> cards = cardFolders();
        String[] out = new String[cards.size()];
        for (int i = 0; i < out.length; i++) out[i] = cards.get(i).getPath();
        return out;
    }

    // the newer release, once the app is in front with no other dialog up; shown once a run
    private void tellOfUpdate() {
        if (update == null || importing || !resumed || isFinishing() || (dialog != null && dialog.isShowing())) return;
        UpdateChecker.Release r = update;
        update = null;
        String installed = "";
        try {
            installed = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
        } catch (Exception e) {
            // only for the message
        }
        StringBuilder msg = new StringBuilder(r.name + " is available");
        if (!installed.isEmpty()) msg.append(" (you have ").append(installed).append(")");
        msg.append('.');
        if (!r.changes.isEmpty()) msg.append("\n\nWhat's new:\n").append(r.changes);
        // this apk is built from the player's own disc, so no ready-made one can be downloaded: the pc launcher
        // fetches the new source, rebuilds and reinstalls over this one. the on-device apk carries no game, so its
        // launcher downloads the new apk itself and rebuilds here
        if (BuildConfig.ONDEVICE)
            msg.append("\n\nTo update, quit and start BlackQuest again, then press Update on its first screen. "
                    + "Your settings and saves stay.");
        else
            msg.append("\n\nTo update, start BlackQuest Builder on your PC with the headset connected (USB or wireless) "
                    + "and press UPDATE & INSTALL: " + r.howLong() + ". It installs over this one; your settings and saves stay.");
        if (QUEST && BuildConfig.ONDEVICE) {
            nativeUpdateNotice("UPDATE AVAILABLE: " + r.name + " - quit and start BlackQuest again, then press Update");
            return;
        }
        if (QUEST) {
            // (in the headset: the panel's top line, beside the game's menus)
            nativeUpdateNotice("UPDATE AVAILABLE: " + r.name + " - start BlackQuest Builder on your PC, UPDATE & INSTALL ("
                    + r.howLong() + ")");
            return;
        }
        dialog = new AlertDialog.Builder(this)
                .setTitle("Update available")
                .setMessage(msg)
                .setPositiveButton("OK", null)
                .setNeutralButton("Skip this version", (d, w) -> UpdateChecker.skip(this, r.tag))
                .setNegativeButton("Later", null)
                .show();
    }

    private void open(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (ActivityNotFoundException e) {
            // no browser: nothing to open it with
        }
    }

    // default.xbe or a disc image in the folder
    private static boolean hasGame(File dir) {
        if (new File(dir, "default.xbe").exists()) return true;
        File[] files = dir.listFiles();
        if (files == null) return false;
        for (File f : files)
            if (f.getName().toLowerCase().endsWith(".iso")) return true;
        return false;
    }

    private void askAllFilesAccess() {
        dialog = new AlertDialog.Builder(this)
                .setTitle("Storage access")
                .setMessage("BlackQuest reads the game from the Black folder on your " + device() + "'s storage:\n\n"
                        + "/storage/emulated/0/" + SHARED + "\n\n"
                        + (QUEST ? "(or, with no access needed, from its own folder: Android/data/" + getPackageName()
                                + "/files/assets, where the PC launcher puts it)\n\n" : "")
                        + (ALL_FILES_ACCESS
                                ? "On the next screen turn on \"Allow access to manage all files\" for BlackQuest, then come back."
                                : "Allow BlackQuest to access your storage on the next screen."))
                .setCancelable(false)
                .setPositiveButton("Allow access", (d, w) -> openAccessSettings())
                .setNegativeButton("Not now", (d, w) -> notNow = true)
                .setNeutralButton("Choose file", (d, w) -> startImport())
                .setOnDismissListener(d -> tellOfUpdate())
                .show();
    }

    private void tellWhereTheGameGoes() {
        dialog = new AlertDialog.Builder(this)
                .setTitle("Game files")
                .setMessage("Copy the game into the Black folder on your " + device() + "'s storage:\n\n"
                        + "/storage/emulated/0/" + SHARED + "\n\n"
                        + (QUEST ? "or into Android/data/" + getPackageName() + "/files/assets.\n\n"
                                 : "or into a Black folder at the top of your SD card.\n\n")
                        + "Its disc image (.iso), or default.xbe with its folders. The game starts as soon as they "
                        + "are there.\n\n"
                        + "Or keep the disc image in any other folder and choose it here.")
                .setPositiveButton("OK", null)
                .setNeutralButton("Choose file", (d, w) -> startImport())
                .setOnDismissListener(d -> tellOfUpdate())
                .show();
    }

    // the disc image the player picks, read where it is, or copied where the game looks if it can't be: the Black folder with all files access, else the
    // app's own assets folder, which needs none
    private void startImport() {
        importing = importer.pick();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode != GameImporter.REQUEST) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        Uri uri = resultCode == RESULT_OK && data != null ? data.getData() : null;
        if (uri == null) {
            importing = false;  // the picker was closed: onResume asks again
            return;
        }
        File dir = hasStorageAccess()
                ? new File(Environment.getExternalStorageDirectory(), SHARED)
                : new File(getExternalFilesDir(null), "assets");
        importer.choose(uri, dir, ok -> {
            importing = false;
            if (!ok) askForGame();
            tellOfUpdate();
        });
    }

    // the app's own page of the access, or the list of every app's where a phone has no such page. Android 10 asks
    // for the storage permission, or opens the app's details once the player has turned it down for good
    private void openAccessSettings() {
        if (!ALL_FILES_ACCESS) {
            boolean ask = !storageAsked || shouldShowRequestPermissionRationale(Manifest.permission.READ_EXTERNAL_STORAGE);
            if (ask) {
                storageAsked = true;
                requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE,
                        Manifest.permission.WRITE_EXTERNAL_STORAGE}, STORAGE_REQUEST);
            } else {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
            }
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName())));
        } catch (ActivityNotFoundException e) {
            try {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            } catch (ActivityNotFoundException e2) {
                startActivity(new Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                        Uri.parse("package:" + getPackageName())));
            }
        }
    }
}
