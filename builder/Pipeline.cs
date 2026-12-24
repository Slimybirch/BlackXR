// The Builder's work, off the window's thread: the tools (fetched into toolchain\ when missing), the game's code
// built from the player's disc (build.bat), and the headset (adb: install, the disc copied to the app's folder).
// Nothing system-wide but Visual Studio's C++ build tools, whose own installer asks first.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net;
using System.Text;
using System.Threading;

namespace BlackQuestBuilder {

public sealed class Pipeline {
    public const string Package = "com.slimybirch.blackquest";
    const string kNdk = "28.2.13676358", kCmake = "3.31.6";
    const string kJdkUrl = "https://api.adoptium.net/v3/binary/latest/17/ga/windows/x64/jdk/hotspot/normal/eclipse";
    const string kSdkToolsUrl = "https://dl.google.com/android/repository/commandlinetools-win-13114758_latest.zip";
    const string kPlatformToolsUrl = "https://dl.google.com/android/repository/platform-tools-latest-windows.zip";
    const string kPythonUrl = "https://www.python.org/ftp/python/3.11.9/python-3.11.9-embed-amd64.zip";
    const string kGitUrl = "https://github.com/git-for-windows/git/releases/download/v2.47.1.windows.1/MinGit-2.47.1-64-bit.zip";
    const string kVsUrl = "https://aka.ms/vs/17/release/vs_BuildTools.exe";

    public readonly string Root;  // the BlackQuest folder (where build.bat is)
    public string ToolsDir;       // where downloaded tools go (the player's choice; toolchain\ by default)
    public string JdkOverride, SdkOverride;  // the player's own Java 17+ and Android SDK, when pointed to
    public bool CleanupAfter;     // the downloaded tools removed once the whole job succeeds
    public Func<string, bool> Ask = _ => true;  // a yes/no question to the player (the window's)
    readonly List<string> downloaded = new List<string>();  // this run's downloads, for the cleanup
    bool vsInstalled;
    public Action<string> Log = _ => { };
    public Action<int, string> Progress = (_, __) => { };  // percent, the stage's name
    public volatile bool Cancel;
    // what is built: the Quest's APK, or a desktop build with the tools in DesktopTools (cmake, ninja, llvm, ...)
    public enum Target { Quest, Pcvr, SteamFrame }
    public Target BuildFor = Target.Quest;
    public string DesktopTools;  // set by the desktop run: S:\tools, or the tools folder

    public Pipeline(string root) { Root = root; ToolsDir = Path.Combine(root, "toolchain"); }

    string Toolchain => ToolsDir;
    string Sdk => !string.IsNullOrEmpty(SdkOverride) ? SdkOverride : Path.Combine(Toolchain, "android-sdk");
    string Jdk => !string.IsNullOrEmpty(JdkOverride) ? JdkOverride : Path.Combine(Toolchain, "jdk17");
    public bool HdRedo;  // an update's: the headset's HD textures replaced without asking
    public string HdOut => Path.Combine(Root, "out", "textures_hd");
    public string Adb => Path.Combine(Sdk, "platform-tools", "adb.exe");
    public string Apk => Path.Combine(Root, "app", "build", "outputs", "apk", "release", "app-release.apk");

    // ---- the whole job: tools, build, then the headset when one is picked
    public bool Run(string iso, string hdPack, string device) {
        try {
            if (BuildFor != Target.Quest) return RunDesktop(iso, hdPack);
            Progress(2, "Checking the tools");
            if (!Tools()) return false;
            Progress(15, "Reading the disc");
            if (!PrepareDisc(iso)) return false;
            if (!Build(iso)) return false;
            bool hd = !string.IsNullOrEmpty(hdPack);
            if (hd) {
                Progress(86, "Converting the HD textures");
                string map = Path.Combine(Root, "tools", "hd_map.txt");
                if (HdPack.Convert(hdPack, map, HdOut, 1024, Log, () => Cancel) < 0) return false;
            }
            bool ok = true;
            if (string.IsNullOrEmpty(device)) {
                Progress(100, "Built");
                Log("Built: " + Apk);
            } else {
                ok = Install(device, iso, hd);
            }
            if (ok && CleanupAfter) Cleanup();
            return ok;
        } catch (Exception e) {
            Log("Stopped: " + e.Message);
            return false;
        }
    }

    // ---- tools
    // what's missing, and about how much it takes (download, then on disk)
    List<string> Missing(out double gb) {
        var list = new List<string>();
        gb = 0;
        if (!File.Exists(Path.Combine(Jdk, "lib", "jvm.cfg"))) { list.Add("Java 17 (0.2 GB, 0.3 GB on disk)"); gb += 0.3; }
        if (!SdkReady()) { list.Add("the Android SDK, NDK and CMake (1.2 GB, 3.5 GB on disk)"); gb += 3.5; }
        if (FindOnPath("python.exe") == null && !File.Exists(Path.Combine(Toolchain, "python", "python.exe"))) { list.Add("Python (0.01 GB)"); gb += 0.03; }
        if (FindOnPath("git.exe") == null && !File.Exists(Path.Combine(Toolchain, "git", "cmd", "git.exe"))) { list.Add("git (0.05 GB, 0.3 GB on disk)"); gb += 0.3; }
        if (!Prebuilt() && !HasVsCpp()) { list.Add("Visual Studio's C++ build tools (2 GB, 6 GB on disk; Windows asks to allow them)"); gb += 6; }
        return list;
    }

    bool SdkReady() =>
        Directory.Exists(Path.Combine(Sdk, "platforms", "android-34")) &&
        File.Exists(Path.Combine(Sdk, "ndk", kNdk, "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin", "clang-cl.exe")) &&
        File.Exists(Path.Combine(Sdk, "cmake", kCmake, "bin", "cmake.exe")) &&
        Directory.Exists(Path.Combine(Sdk, "build-tools", "34.0.0")) && File.Exists(Adb);

    bool Tools() {
        ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
        Directory.CreateDirectory(Toolchain);
        var missing = Missing(out double gb);
        if (missing.Count > 0) {
            string text = "The Builder will download these into\n" + Toolchain + "\n\n- " + string.Join("\n- ", missing) +
                          "\n\nAbout " + gb.ToString("0.0") + " GB in all, plus about 8 GB for the build itself in the BlackQuest folder." +
                          (CleanupAfter ? "\n\nThey are removed again once the build and install succeed." : "") +
                          "\n\nGo ahead?";
            if (!Ask(text)) { Log("Stopped: the tools weren't downloaded."); return false; }
        }
        // Java 17 (Gradle's)
        if (!File.Exists(Path.Combine(Jdk, "lib", "jvm.cfg"))) {
            Log("Java 17: downloading (Eclipse Temurin)...");
            if (!FetchZip(kJdkUrl, Path.Combine(Toolchain, "jdk17"), true)) return false;
            downloaded.Add(Path.Combine(Toolchain, "jdk17"));
        }
        // the Android SDK's parts
        string sdkmanager = Path.Combine(Sdk, "cmdline-tools", "latest", "bin", "sdkmanager.bat");
        if (!SdkReady()) {
            if (string.IsNullOrEmpty(SdkOverride)) downloaded.Add(Sdk);
            if (!File.Exists(sdkmanager)) {
                Log("Android SDK tools: downloading...");
                string tmp = Path.Combine(Toolchain, "cmdline-tools-tmp");
                if (!FetchZip(kSdkToolsUrl, tmp, false)) return false;
                string dest = Path.Combine(Sdk, "cmdline-tools", "latest");
                Directory.CreateDirectory(Path.GetDirectoryName(dest));
                if (Directory.Exists(dest)) Directory.Delete(dest, true);
                Directory.Move(Path.Combine(tmp, "cmdline-tools"), dest);
                Directory.Delete(tmp, true);
            }
            Log("Android SDK: installing platform 34, build tools, the NDK and CMake (a few GB, once)...");
            var env = JavaEnv();
            // (the licences: Google's Android SDK terms, accepted by building, as Android Studio asks)
            if (Exec(sdkmanager, "--sdk_root=\"" + Sdk + "\" --licenses", Root, env, "y\ny\ny\ny\ny\ny\ny\ny\ny\ny\n") != 0) return false;
            if (Exec(sdkmanager, "--sdk_root=\"" + Sdk + "\" \"platforms;android-34\" \"build-tools;34.0.0\" \"platform-tools\" \"ndk;" + kNdk +
                     "\" \"cmake;" + kCmake + "\"", Root, env, null) != 0) return false;
        }
        // Python (the disc's reader, the stocks' generator)
        if (FindOnPath("python.exe") == null && !File.Exists(Path.Combine(Toolchain, "python", "python.exe"))) {
            Log("Python: downloading (embeddable)...");
            if (!FetchZip(kPythonUrl, Path.Combine(Toolchain, "python"), false)) return false;
            downloaded.Add(Path.Combine(Toolchain, "python"));
        }
        // git (the build fetches the recompiler's runtime and SDL)
        if (FindOnPath("git.exe") == null && !File.Exists(Path.Combine(Toolchain, "git", "cmd", "git.exe"))) {
            Log("git: downloading (MinGit)...");
            if (!FetchZip(kGitUrl, Path.Combine(Toolchain, "git"), false)) return false;
            downloaded.Add(Path.Combine(Toolchain, "git"));
        }
        // Visual Studio's C++ tools (the recompiler is a Windows program); its installer asks for permission itself
        if (!Prebuilt() && !HasVsCpp()) {
            Log("Visual Studio C++ Build Tools: not found. Downloading its installer; Windows will ask to allow it.");
            string vs = Path.Combine(Toolchain, "vs_BuildTools.exe");
            if (!Download(kVsUrl, vs)) return false;
            Log("Installing the C++ build tools (about 20 minutes, once)...");
            // (into the tools folder, so the cleanup can take them out again)
            if (Exec(vs, "--installPath \"" + Path.Combine(Toolchain, "vs") + "\" --passive --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --add Microsoft.VisualStudio.Component.VC.Llvm.Clang --includeRecommended",
                     Root, null, null, true) is int code && code != 0 && code != 3010) {
                Log("The build tools' installer ended with code " + code + ".");
                return false;
            }
            if (!HasVsCpp()) { Log("The C++ build tools still aren't found."); return false; }
            vsInstalled = true;
        }
        Log("Tools ready.");
        return true;
    }

    // the tools this run downloaded, removed (the APK and the build stay; adb goes with the SDK)
    void Cleanup() {
        Progress(99, "Removing the downloaded tools");
        if (vsInstalled) {
            string vs = Path.Combine(Toolchain, "vs_BuildTools.exe");
            Log("Uninstalling the C++ build tools...");
            Exec(vs, "uninstall --installPath \"" + Path.Combine(Toolchain, "vs") + "\" --passive --wait --norestart", Root, null, null, true);
        }
        foreach (string d in downloaded) {
            try { if (Directory.Exists(d)) Directory.Delete(d, true); Log("Removed " + d); } catch (Exception e) { Log("Couldn't remove " + d + ": " + e.Message); }
        }
        Progress(100, "Done, the downloaded tools removed");
    }

    // the release's recompiler, prebuilt (tools\bin): no Visual Studio then
    bool Prebuilt() =>
        File.Exists(Path.Combine(Root, "tools", "bin", "xbe_recomp.exe")) && File.Exists(Path.Combine(Root, "tools", "bin", "xbe_symbols.exe"));

    bool HasVsCpp() {
        string vswhere = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Microsoft Visual Studio", "Installer", "vswhere.exe");
        if (!File.Exists(vswhere)) return false;
        var sb = new StringBuilder();
        Exec(vswhere, "-latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath", Root, null, null, false, sb, true);
        return sb.ToString().Trim().Length > 0;
    }

    // ---- the disc: a new one means its xbe is taken again
    bool PrepareDisc(string iso) {
        if (string.IsNullOrEmpty(iso) || !File.Exists(iso)) { Log("Pick the game's disc image (.iso) first."); return false; }
        string xbe = Path.Combine(Root, "assets", "default.xbe");
        string mark = Path.Combine(Root, "assets", "disc.txt");
        string stamp = iso + "|" + new FileInfo(iso).Length;
        if (!File.Exists(mark) || File.ReadAllText(mark) != stamp) {
            if (File.Exists(xbe)) File.Delete(xbe);
            Directory.CreateDirectory(Path.Combine(Root, "assets"));
            File.WriteAllText(mark, stamp);
        }
        return true;
    }

    // ---- the build: build.bat, its stages as progress
    bool Build(string iso) {
        var env = JavaEnv();
        env["ANDROID_HOME"] = Sdk;
        env["BLACK_BUILDER"] = "1";
        env["BLACK_ISO"] = iso;
        env["CI"] = "1";  // (no pause at the end)
        var extra = new List<string>();
        if (File.Exists(Path.Combine(Toolchain, "python", "python.exe"))) extra.Add(Path.Combine(Toolchain, "python"));
        if (File.Exists(Path.Combine(Toolchain, "git", "cmd", "git.exe"))) extra.Add(Path.Combine(Toolchain, "git", "cmd"));
        if (extra.Count > 0) env["PATH"] = string.Join(";", extra) + ";" + Environment.GetEnvironmentVariable("PATH");
        Progress(18, "Building (the first time: 30 to 90 minutes)");
        var shown = new HashSet<int>();  // (each stage once: Gradle prints many tasks)
        Action<int, string> step = (pc, what) => { if (shown.Add(pc)) Progress(pc, what); };
        int code = Exec(Environment.GetEnvironmentVariable("ComSpec") ?? "cmd.exe", "/c \"\"" + Path.Combine(Root, "build.bat") + "\"\"", Root, env, null, false, null, false, line => {
            if (line.Contains("[1/5]")) step(20, "Checking the build tools");
            else if (line.Contains("[2/5]")) step(25, "Taking the game from the disc");
            else if (line.Contains("[3/5]")) step(30, "Building the recompiler");
            else if (line.Contains("[4/5]")) step(38, "Recompiling the game");
            else if (line.Contains("[5/5]")) step(45, "Building the APK (the first time: 30 to 90 minutes)");
            else if (line.Contains("> Task :app:")) step(80, "Packing the APK");
        });
        if (code != 0 || !File.Exists(Apk)) { Log("The build failed: the lines above say why."); return false; }
        Progress(85, "Built");
        return true;
    }

    // ---- the headset
    // a shell command's output on the headset
    string Shell(string device, string cmd) {
        var sb = new StringBuilder();
        Exec(Adb, "-s " + device + " shell \"" + cmd + "\"", Root, null, null, false, sb, true);
        return sb.ToString().Trim();
    }

    public bool Install(string device, string iso, bool hd = false) {
        if (!File.Exists(Adb) && !EnsureAdb()) return false;
        if (!File.Exists(Apk)) { Log("No APK built yet."); return false; }
        Progress(88, "Installing on the headset");
        var sb = new StringBuilder();
        if (Exec(Adb, "-s " + device + " install -r \"" + Apk + "\"", Root, null, null, false, sb) != 0 || !sb.ToString().Contains("Success")) {
            if (sb.ToString().Contains("offline") || sb.ToString().Contains("not found"))
                Log("The headset isn't answering (asleep, or its Wi-Fi debugging dropped): put it on to wake it, press Refresh, and try again.");
            if (sb.ToString().Contains("INSTALL_FAILED_UPDATE_INCOMPATIBLE"))
                Log("The headset has Black XR signed by another PC. Uninstall it there first (your saves go with it).");
            Log("The install failed.");
            return false;
        }
        Log("Installed.");
        // the disc: looked for on the headset first (the app's own folder, then the shared Black folder)
        if (!string.IsNullOrEmpty(iso) && File.Exists(iso)) {
            string files = "/sdcard/Android/data/" + Package + "/files";
            string dir = files + "/assets";
            string remote = dir + "/" + Path.GetFileName(iso).Replace(" ", "_");
            long size = new FileInfo(iso).Length;
            // (folders adb makes are the shell user's, closed to the app: opened to it, or the game finds no disc)
            Shell(device, "mkdir -p " + dir + " && chmod 777 " + files + " " + dir + " 2>/dev/null");
            string own = Shell(device, "for f in " + dir + "/*.iso; do [ -f \\\"$f\\\" ] && stat -c '%s %n' \\\"$f\\\"; done");
            string shared = Shell(device, "for f in /storage/emulated/0/Black/*.iso; do [ -f \\\"$f\\\" ] && stat -c '%s %n' \\\"$f\\\"; done");
            bool ownSame = own.Split('\n').Any(l => l.StartsWith(size + " "));
            bool sharedSame = shared.Split('\n').Any(l => l.StartsWith(size + " "));
            bool copy;
            if (ownSame) {
                Log("The disc is in the app's folder on the headset already.");
                copy = false;
            } else if (own.Trim().Length > 0) {
                copy = Ask("The headset has a different disc image in Black XR's folder:\n" + own.Trim() + "\n\nReplace it with " + Path.GetFileName(iso) + "?");
                if (copy) Shell(device, "rm -f " + dir + "/*.iso");
            } else if (sharedSame) {
                copy = Ask("The disc is on the headset already, in its Black folder (Black XR reads it there once you allow its storage access when it starts).\n\nCopy it into BlackQuest's own folder as well (1.7 GB more, no permission needed)?");
            } else {
                copy = true;
            }
            if (copy) {
                Progress(92, "Copying the disc to the headset (a few minutes)");
                if (Exec(Adb, "-s " + device + " push \"" + iso + "\" " + remote, Root, null, null) != 0) { Log("Copying the disc failed."); return false; }
            }
            Shell(device, "chmod 666 " + dir + "/*.iso 2>/dev/null");
        }
        // the HD textures: textures_hd beside the settings (the loader lists it at start)
        if (hd && Directory.Exists(HdOut) && Directory.EnumerateFiles(HdOut, "*.ktx2").Any()) {
            string remoteHd = "/sdcard/Android/data/" + Package + "/files/textures_hd";
            string count = Shell(device, "ls " + remoteHd + " 2>/dev/null | wc -l");
            bool push = true;
            if (int.TryParse(count, out int n) && n > 0) {
                push = HdRedo || Ask("The headset has " + n + " HD textures already.\n\nReplace them with this build's?");
                if (push) Shell(device, "rm -rf " + remoteHd);
            }
            if (push) {
                Progress(96, "Copying the HD textures to the headset");
                // adb's push into the app's folder fails its own chown there (the Quest's storage refuses it), so it goes
                // to the shell's /data/local/tmp first and the headset's cp (no chown) puts it in place, opened to the app
                const string stage = "/data/local/tmp/bq_textures_hd";
                Shell(device, "rm -rf " + stage);
                if (Exec(Adb, "-s " + device + " push \"" + HdOut + "\" " + stage, Root, null, null) != 0) { Log("Copying the HD textures failed."); return false; }
                string done = Shell(device, "rm -rf " + remoteHd + "; mkdir -p " + remoteHd + " && cp " + stage + "/* " + remoteHd +
                                            "/ && chmod 777 " + remoteHd + " && chmod 666 " + remoteHd + "/* && rm -rf " + stage + " && echo ok");
                if (!done.EndsWith("ok")) { Log("Putting the HD textures in place failed: " + done); return false; }
                Log("HD textures on the headset: turn them on in VR SETTINGS, GRAPHICS, TEXTURES: HD PACK.");
            }
        }
        Progress(100, "Done: start Black XR on the headset (Library, Unknown Sources)");
        return true;
    }

    public bool EnsureAdb() {
        if (File.Exists(Adb)) return true;
        ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
        Log("adb: downloading Android platform tools...");
        Directory.CreateDirectory(Toolchain);  // (a first start asks for it before any build made the folder: no headset listed)
        string tmp = Path.Combine(Toolchain, "platform-tools-tmp");
        if (!FetchZip(kPlatformToolsUrl, tmp, false)) return false;
        Directory.CreateDirectory(Sdk);
        string dest = Path.Combine(Sdk, "platform-tools");
        if (Directory.Exists(dest)) Directory.Delete(dest, true);
        Directory.Move(Path.Combine(tmp, "platform-tools"), dest);
        Directory.Delete(tmp, true);
        return File.Exists(Adb);
    }

    // the headsets adb sees: serial and a readable name
    public List<KeyValuePair<string, string>> Devices() {
        var list = new List<KeyValuePair<string, string>>();
        if (!File.Exists(Adb)) return list;
        var sb = new StringBuilder();
        Exec(Adb, "devices -l", Root, null, null, false, sb, true);
        foreach (string raw in sb.ToString().Split('\n')) {
            string line = raw.Trim();
            if (line.Length == 0 || line.StartsWith("List of") || line.StartsWith("*")) continue;
            string[] parts = line.Split(new[] { ' ', '\t' }, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length < 2) continue;
            string serial = parts[0], state = parts[1];
            string model = parts.FirstOrDefault(p => p.StartsWith("model:"))?.Substring(6).Replace('_', ' ') ?? "device";
            string how = serial.Contains(":") || serial.Contains("._adb-tls") ? "Wi-Fi" : "USB";
            string name = state == "device" ? model + " (" + how + ")"
                        : state == "unauthorized" ? model + " (" + how + ": allow USB debugging in the headset)"
                        : model + " (" + state + ")";
            list.Add(new KeyValuePair<string, string>(serial, name));
        }
        return list;
    }

    public string Connect(string address) {
        if (!File.Exists(Adb) && !EnsureAdb()) return "adb isn't available";
        if (!address.Contains(":")) address += ":5555";
        var sb = new StringBuilder();
        Exec(Adb, "connect " + address, Root, null, null, false, sb, true);
        return sb.ToString().Trim();
    }

    // ---- the desktop builds: PCVR (Windows, build-win) and Steam Frame standalone (Linux arm64, build-steamframe).
    // The game is recompiled as for the Quest (build.bat's steps 2 to 4), then built with the desktop tools into
    // dist\pcvr or dist\steamframe. The tools are the player's tools folder's, fetched into it when missing (each
    // archive checked by its sha256); a developer's S:\tools is taken as it is when it has them all
    public string DistDir => Path.Combine(Root, "dist", BuildFor == Target.SteamFrame ? "steamframe" : "pcvr");
    const string kDevTools = @"S:\tools";
    string Cmake => Path.Combine(DesktopTools, "cmake", "bin", "cmake.exe");
    string Llvm => Path.Combine(DesktopTools, "llvm", "bin");
    string Mingw => Path.Combine(DesktopTools, "llvm-mingw");
    string Sysroot => Path.Combine(DesktopTools, "steamrt-arm64");
    string VulkanSdk => Path.Combine(DesktopTools, "vulkan");
    // the OpenXR SDK: a cmake\ of its own (built from source), or the Khronos release zip's OpenXRConfig.cmake at its top
    string OpenXrDir => File.Exists(Path.Combine(DesktopTools, "openxr", "cmake", "OpenXRConfig.cmake"))
        ? Path.Combine(DesktopTools, "openxr", "cmake") : Path.Combine(DesktopTools, "openxr");
    static readonly string VsInstaller = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Microsoft Visual Studio", "Installer");
    bool UseMingw;  // pcvr without Visual Studio: llvm-mingw's clang and its own runtime

    // where the desktop game keeps its files: SDL's pref path (native/main.cpp ExeDir), textures_hd in it
    public static string PcvrDataDir => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "slimybirch", "blackxr");

    enum Unpack { Zip, ZipStrip, TarStrip, Sysroot, VulkanHeaders }
    sealed class DesktopTool {
        public string Name, Dir, Url, Sha256, Size; public Unpack How; public double DiskGb;
        public Func<string, bool> Present;  // given the tools folder
    }

    // the archives (update the url and its sha256 together; an empty sha256 is not checked)
    const string kCmakeUrl = "https://github.com/Kitware/CMake/releases/download/v4.5.1/cmake-4.5.1-windows-x86_64.zip";
    const string kCmakeSha = "bfe6eadb245dc8213e0d3feea316b520cb2aae92f5667ffd76059ba6b05c430c";
    const string kNinjaUrl = "https://github.com/ninja-build/ninja/releases/download/v1.13.2/ninja-win.zip";
    const string kNinjaSha = "07fc8261b42b20e71d1720b39068c2e14ffcee6396b76fb7a795fb460b78dc65";
    const string kLlvmUrl = "https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.7/clang+llvm-23.1.7-x86_64-pc-windows-msvc.tar.zst";
    const string kLlvmSha = "525654af41500b4ead89a02f1657d23fc1351ffb3950a936155fd19bf77c5322";
    // (zstd's release, for the LLVM archive when Windows' tar has no zstd)
    const string kZstdUrl = "https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-v1.5.7-win64.zip";
    const string kZstdSha = "acb4e8111511749dc7a3ebedca9b04190e37a17afeb73f55d4425dbf0b90fad9";
    const string kMingwUrl = "https://github.com/mstorsjo/llvm-mingw/releases/download/20261202/llvm-mingw-20261202-ucrt-x86_64.zip";
    const string kMingwSha = "89853ceeae5863c9e69b13576d0da910b586aff5b250a3a4c2951cd71b497158";
    const string kOpenXrUrl = "https://github.com/KhronosGroup/OpenXR-SDK-Source/releases/download/release-1.1.65/openxr_loader_windows-1.1.65.zip";
    const string kOpenXrSha = "859d7de35b7a968112db770b09ed8bddeed3cb16fd8ae070643a857676bea6fd";
    // (a tag's source archive, which GitHub doesn't promise byte for byte: not checked)
    const string kVulkanHeadersUrl = "https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.363.0.zip";
    const string kSteamRtUrl = "https://repo.steampowered.com/steamrt4/images/4.0.20261209.273066/com.valvesoftware.SteamRuntime.Sdk-arm64-steamrt4-sysroot.tar.gz";
    const string kSteamRtSha = "945cb4a6c6b94d5c56c057c9ba6c4fbca55b201d4437a3d06ab7563c67d1549a";

    List<DesktopTool> DesktopNeeds(Target t) {
        var list = new List<DesktopTool> {
            new DesktopTool { Name = "CMake", Dir = "cmake", Url = kCmakeUrl, Sha256 = kCmakeSha, Size = "53 MB", DiskGb = 0.2, How = Unpack.ZipStrip,
                              Present = d => File.Exists(Path.Combine(d, "cmake", "bin", "cmake.exe")) },
            new DesktopTool { Name = "Ninja", Dir = "ninja", Url = kNinjaUrl, Sha256 = kNinjaSha, Size = "1 MB", DiskGb = 0.01, How = Unpack.Zip,
                              Present = d => File.Exists(Path.Combine(d, "ninja", "ninja.exe")) },
            new DesktopTool { Name = "LLVM (clang, lld)", Dir = "llvm", Url = kLlvmUrl, Sha256 = kLlvmSha, Size = "262 MB", DiskGb = 2.5, How = Unpack.TarStrip,
                              Present = d => File.Exists(Path.Combine(d, "llvm", "bin", "clang++.exe")) && File.Exists(Path.Combine(d, "llvm", "bin", "llvm-dlltool.exe")) },
        };
        if (t == Target.Pcvr) {
            list.Add(new DesktopTool { Name = "the OpenXR loader", Dir = "openxr", Url = kOpenXrUrl, Sha256 = kOpenXrSha, Size = "30 MB", DiskGb = 0.1, How = Unpack.Zip,
                                       Present = d => File.Exists(Path.Combine(d, "openxr", "cmake", "OpenXRConfig.cmake")) || File.Exists(Path.Combine(d, "openxr", "OpenXRConfig.cmake")) });
            // (the headers, and vulkan-1.lib made from them with llvm-dlltool: no Vulkan SDK installer)
            list.Add(new DesktopTool { Name = "the Vulkan headers", Dir = "vulkan", Url = kVulkanHeadersUrl, Sha256 = "", Size = "3 MB", DiskGb = 0.03, How = Unpack.VulkanHeaders,
                                       Present = d => File.Exists(Path.Combine(d, "vulkan", "Include", "vulkan", "vulkan.h")) && File.Exists(Path.Combine(d, "vulkan", "Lib", "vulkan-1.lib")) });
            // Windows' C and C++ libraries: Visual Studio's when it is installed, else llvm-mingw's (its own sysroot)
            if (!HasVsCpp())
                list.Add(new DesktopTool { Name = "llvm-mingw (Windows' C and C++ libraries, in place of Visual Studio)", Dir = "llvm-mingw", Url = kMingwUrl, Sha256 = kMingwSha,
                                           Size = "181 MB", DiskGb = 1.0, How = Unpack.ZipStrip,
                                           Present = d => File.Exists(Path.Combine(d, "llvm-mingw", "bin", "x86_64-w64-mingw32-clang++.exe")) });
        } else {
            list.Add(new DesktopTool { Name = "the Steam Runtime 4 arm64 sysroot", Dir = "steamrt-arm64", Url = kSteamRtUrl, Sha256 = kSteamRtSha, Size = "740 MB", DiskGb = 3.5,
                                       How = Unpack.Sysroot,
                                       Present = d => File.Exists(Path.Combine(d, "steamrt-arm64", "usr", "lib", "aarch64-linux-gnu", "libopenxr_loader.so.1")) });
        }
        return list;
    }

    bool RunDesktop(string iso, string hdPack) {
        Progress(2, "Checking the desktop tools");
        if (!DesktopTools_()) return false;
        Progress(15, "Reading the disc");
        if (!PrepareDisc(iso)) return false;
        if (!FreshXbe(iso)) return false;
        if (!Recompile(iso)) return false;
        if (!(BuildFor == Target.Pcvr ? BuildPcvr() : BuildSteamFrame())) return false;
        if (!DeployIso(iso)) return false;
        DiscGrips(iso);
        if (!string.IsNullOrEmpty(hdPack)) {
            Progress(92, "Converting the HD textures");
            string map = Path.Combine(Root, "tools", "hd_map.txt");
            if (HdPack.Convert(hdPack, map, HdOut, 1024, Log, () => Cancel) < 0) return false;
            // pcvr: straight into the game's own folder on this PC; steam frame: beside the build, BlackXR.sh puts
            // them in the game's folder on the Frame at its first start
            string dest = BuildFor == Target.Pcvr ? Path.Combine(PcvrDataDir, "textures_hd") : Path.Combine(DistDir, "textures_hd");
            Directory.CreateDirectory(dest);
            foreach (string f in Directory.EnumerateFiles(HdOut, "*.ktx2").Concat(Directory.EnumerateFiles(HdOut, "*.txt")))
                File.Copy(f, Path.Combine(dest, Path.GetFileName(f)), true);
            Log("HD textures: " + dest + " (turn them on in VR SETTINGS, GRAPHICS, TEXTURES: HD PACK)");
        }
        Progress(100, "Built: " + DistDir);
        Log("Built: " + DistDir);
        if (CleanupAfter) Cleanup();
        return true;
    }

    // the xbe taken again when the disc is newer than it; the same bytes keep the old file (and its time), so a
    // fresh copy of the same disc doesn't recompile the whole game
    bool FreshXbe(string iso) {
        string xbe = Path.Combine(Root, "assets", "default.xbe");
        if (!File.Exists(xbe) || File.GetLastWriteTimeUtc(xbe) >= File.GetLastWriteTimeUtc(iso)) return true;
        Progress(18, "Taking the game from the disc");
        string tmp = Path.Combine(Root, "assets", "default.xbe.new");
        if (Exec(Python, "-I tools\\xdvdfs.py \"" + iso + "\" default.xbe \"" + tmp + "\"", Root, null, null) != 0 || !File.Exists(tmp)) {
            Log("Taking default.xbe from the disc failed.");
            return false;
        }
        if (File.ReadAllBytes(tmp).SequenceEqual(File.ReadAllBytes(xbe))) {
            File.Delete(tmp);
            return true;
        }
        File.Delete(xbe);
        File.Move(tmp, xbe);
        Log("A different default.xbe on this disc: the game is recompiled.");
        return true;
    }

    // the disc where the desktop game looks (game_files.cpp: any *.iso in ExeDir, SDL's pref path), under its own
    // name: pcvr straight into %APPDATA%\slimybirch\blackxr; steam frame beside the build, BlackXR.sh copies it on
    static bool CopyIfNewer(string from, string to) {
        var a = new FileInfo(from);
        var b = new FileInfo(to);
        if (b.Exists && b.Length == a.Length && b.LastWriteTimeUtc >= a.LastWriteTimeUtc) return false;
        Directory.CreateDirectory(Path.GetDirectoryName(to));
        File.Copy(from, to, true);
        File.SetLastWriteTimeUtc(to, a.LastWriteTimeUtc);
        return true;
    }

    // the off hand's grips from the disc's own animations (vr_gun.cpp LoadDiscGrips: vr_grips_disc.bin in the game's
    // folder), as the headset build's GripExtractor makes them; tools/animgrips.py is its twin. pcvr: straight into
    // the game's folder; steam frame: beside the build, BlackXR.sh copies it on. A failure only logs: the game stands
    void DiscGrips(string iso) {
        string dir = BuildFor == Target.Pcvr ? PcvrDataDir : DistDir;
        string dest = Path.Combine(dir, "vr_grips_disc.bin");
        Progress(91, "Reading the guns' animations from the disc");
        Directory.CreateDirectory(dir);
        if (Exec(Python, "-I tools\\animgrips.py \"" + iso + "\" \"" + dest + "\"", Root, null, null) != 0 || !File.Exists(dest))
            Log("Reading the grips from the disc's animations failed: the hands learn them in play instead.");
        else {
            Log("Grips from the disc's animations: " + dest);
            // pcvr: a copy beside BlackXR.exe too (the game falls back to its own folder, as it does for the disc)
            if (BuildFor == Target.Pcvr) File.Copy(dest, Path.Combine(DistDir, "vr_grips_disc.bin"), true);
        }
    }

    bool DeployIso(string iso) {
        string dir = BuildFor == Target.Pcvr ? PcvrDataDir : DistDir;
        string dest = Path.Combine(dir, Path.GetFileName(iso));
        Progress(90, "Copying the disc (" + dir + ")");
        try {
            Log(CopyIfNewer(iso, dest) ? "Disc: copied to " + dest : "Disc: " + dest + " is up to date.");
        } catch (Exception e) {
            Log("Copying the disc to " + dest + " failed: " + e.Message);
            return false;
        }
        return true;
    }

    // the tools: S:\tools when it has them all, else the tools folder, with what it lacks fetched (asked first)
    bool DesktopTools_() {
        ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
        var needs = DesktopNeeds(BuildFor);
        if (Directory.Exists(kDevTools) && needs.All(n => n.Present(kDevTools)) && (BuildFor != Target.Pcvr || HasVsCpp())) {
            DesktopTools = kDevTools;
        } else {
            DesktopTools = Toolchain;
            Directory.CreateDirectory(Toolchain);
            var missing = needs.Where(n => !n.Present(Toolchain)).ToList();
            bool python = FindOnPath("python.exe") == null && !File.Exists(Path.Combine(Toolchain, "python", "python.exe"));
            bool git = FindOnPath("git.exe") == null && !File.Exists(Path.Combine(Toolchain, "git", "cmd", "git.exe"));
            if (!PreflightDesktop(missing)) return false;
            if (missing.Count > 0 || python || git) {
                var lines = missing.Select(n => n.Name + " (" + n.Size + ", " + n.DiskGb.ToString("0.0") + " GB on disk)").ToList();
                if (python) lines.Add("Python (0.01 GB)");
                if (git) lines.Add("git (0.05 GB, 0.3 GB on disk)");
                double gb = missing.Sum(n => n.DiskGb) + (python ? 0.03 : 0) + (git ? 0.3 : 0);
                string text = "The Builder will download these into\n" + Toolchain + "\n\n- " + string.Join("\n- ", lines) +
                              "\n\nAbout " + gb.ToString("0.0") + " GB in all, plus about 8 GB for the build itself." +
                              (CleanupAfter ? "\n\nThey are removed again once the build succeeds." : "") + "\n\nGo ahead?";
                if (!Ask(text)) { Log("Stopped: the tools weren't downloaded."); return false; }
            }
            if (python) {
                Log("Python: downloading (embeddable)...");
                if (!FetchZip(kPythonUrl, Path.Combine(Toolchain, "python"), false)) return false;
                downloaded.Add(Path.Combine(Toolchain, "python"));
            }
            if (git) {
                Log("git: downloading (MinGit)...");
                if (!FetchZip(kGitUrl, Path.Combine(Toolchain, "git"), false)) return false;
                downloaded.Add(Path.Combine(Toolchain, "git"));
            }
            // llvm before the vulkan headers: its llvm-dlltool makes vulkan-1.lib
            int i = 0;
            foreach (var n in missing.OrderBy(n => n.How == Unpack.VulkanHeaders ? 1 : 0)) {
                if (!FetchTool(n, 3 + 12 * i / missing.Count, 3 + 12 * (i + 1) / missing.Count)) return false;
                i++;
            }
        }
        UseMingw = BuildFor == Target.Pcvr && !HasVsCpp() && File.Exists(Path.Combine(Mingw, "bin", "x86_64-w64-mingw32-clang++.exe"));
        Log("Desktop tools: " + DesktopTools + (UseMingw ? " (llvm-mingw: no Visual Studio)" : ""));
        return true;
    }

    // what in this PC could stop the tools from being fetched and unpacked, said before anything is downloaded: the
    // ones that can't work stop the build with the reason, the ones that often don't are only warned of
    bool PreflightDesktop(List<DesktopTool> missing) {
        if (!Environment.Is64BitOperatingSystem) { Log("Stopped: the desktop tools are 64-bit programs and this Windows is 32-bit."); return false; }
        string folder = Toolchain;
        if (folder.Any(c => c > 127)) Log("Warning: the tools folder's path has non-English letters (" + folder + "): some build tools can't open such paths. If the build fails, use a plain folder such as C:\\BlackXR.");
        if (folder.IndexOf("OneDrive", StringComparison.OrdinalIgnoreCase) >= 0 || folder.IndexOf("Dropbox", StringComparison.OrdinalIgnoreCase) >= 0 ||
            folder.IndexOf("Google Drive", StringComparison.OrdinalIgnoreCase) >= 0)
            Log("Warning: the tools folder is in a cloud-synced folder (" + folder + "): syncing can lock files while they are unpacked. If the build fails, use a folder such as C:\\BlackXR.");
        if (folder.Length > 60) Log("Warning: the tools folder's path is long (" + folder.Length + " letters): Windows stops at 260 for a file's whole path, and the tools' folders are deep. If the build fails, use a shorter folder.");
        try {
            var drive = new DriveInfo(Path.GetPathRoot(Path.GetFullPath(folder)));
            if (missing.Count > 0) {
                double need = missing.Sum(n => n.DiskGb) + 8, have = drive.AvailableFreeSpace / 1073741824.0;
                if (have < need) { Log("Stopped: the tools and the build need about " + need.ToString("0") + " GB on " + drive.Name + " and it has " + have.ToString("0.0") + " GB free."); return false; }
            }
            if (!drive.DriveFormat.Equals("NTFS", StringComparison.OrdinalIgnoreCase)) {
                string m = drive.Name + " is " + drive.DriveFormat + ", not NTFS: the Steam Runtime's folder links (junctions) need NTFS, and large builds are slow on other formats.";
                if (BuildFor == Target.SteamFrame) { Log("Stopped: " + m + " Pick a tools folder on an NTFS drive."); return false; }
                Log("Warning: " + m);
            }
        } catch (Exception e) { Log("(couldn't check the drive: " + e.Message + ")"); }
        return true;
    }

    // after a tool failed to unpack: what usually fixes it
    void UnpackAdvice(DesktopTool t) {
        Log("What to try: use a short plain folder for the tools (such as C:\\BlackXR, not inside OneDrive), delete " +
            Path.Combine(Toolchain, t.Dir) + " and " + Path.Combine(Toolchain, t.Dir + ".download") + ", pause the antivirus while the build runs, then build again. " +
            "Or install the tool yourself and choose it with \"My own tools...\".");
    }

    // one tool: downloaded beside the tools, checked, unpacked into its folder (the bar runs from..to)
    bool FetchTool(DesktopTool t, int from, int to) {
        string dest = Path.Combine(Toolchain, t.Dir);
        string archive = Path.Combine(Toolchain, t.Dir + ".download");
        Progress(from, "Downloading " + t.Name + " (" + t.Size + ")");
        Log(t.Name + ": downloading " + t.Url);
        int mid = from + (to - from) * 3 / 4;
        if (!Download(t.Url, archive, pc => Progress(from + (mid - from) * pc / 100, "Downloading " + t.Name + " (" + pc + "%)"))) return false;
        if (t.Sha256.Length > 0) {
            string sha = Sha256Of(archive);
            if (!sha.Equals(t.Sha256, StringComparison.OrdinalIgnoreCase)) {
                Log(t.Name + ": the download's sha256 is " + sha + ", not " + t.Sha256 + ": not used.");
                File.Delete(archive);
                return false;
            }
        }
        Progress(mid, "Unpacking " + t.Name);
        Log(t.Name + ": unpacking into " + dest + "...");
        downloaded.Add(dest);
        bool ok;
        try {
            switch (t.How) {
                case Unpack.Zip: ok = UnzipTo(archive, dest, false); break;
                case Unpack.ZipStrip: ok = UnzipTo(archive, dest, true); break;
                case Unpack.TarStrip: ok = UntarTo(archive, dest); break;
                case Unpack.Sysroot: ok = UnpackSysroot(archive, dest); break;
                default: ok = MakeVulkanSdk(archive, dest); break;
            }
        } catch (Exception e) {
            Log(t.Name + ": unpacking failed: " + e.Message);
            ok = false;
        }
        try { File.Delete(archive); } catch { }
        if (ok && !t.Present(Toolchain)) { Log(t.Name + ": unpacked, but not where it should be."); ok = false; }
        if (!ok) UnpackAdvice(t);
        Progress(to, ok ? t.Name + " ready" : "Unpacking " + t.Name + " failed");
        return ok;
    }

    static string Sha256Of(string file) {
        using (var sha = System.Security.Cryptography.SHA256.Create())
        using (var f = File.OpenRead(file))
            return string.Concat(sha.ComputeHash(f).Select(b => b.ToString("x2")));
    }

    // a zip into dest (strip: its single top folder taken off), as FetchZip does with a file already here
    static bool UnzipTo(string zip, string dest, bool strip) {
        string tmp = dest + "-unzip";
        if (Directory.Exists(tmp)) Directory.Delete(tmp, true);
        ZipFile.ExtractToDirectory(zip, tmp);
        return PlaceUnpacked(tmp, dest, strip);
    }

    static bool PlaceUnpacked(string tmp, string dest, bool strip) {
        if (Directory.Exists(dest)) Directory.Delete(dest, true);
        string[] top = Directory.GetDirectories(tmp);
        if (strip && top.Length == 1 && Directory.GetFiles(tmp).Length == 0) {
            Directory.Move(top[0], dest);
            Directory.Delete(tmp, true);
        } else {
            Directory.Move(tmp, dest);
        }
        return true;
    }

    // a .tar.zst / .tar.xz: by Windows' own tar when it can read it (newer Windows 10 and 11 can; older ones lack zstd),
    // else (or when it fails) by zstd.exe, a small download, and the Builder's own tar reader: nothing of the system's
    bool UntarTo(string archive, string dest) {
        string tar = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "tar.exe");
        string why = TarCannotZstd(tar);
        if (why == null) {
            string tmp = dest + "-untar";
            if (Directory.Exists(tmp)) Directory.Delete(tmp, true);
            Directory.CreateDirectory(tmp);
            var sb = new StringBuilder();
            if (Exec(tar, "-xf \"" + archive + "\" -C \"" + tmp + "\"", Root, null, null, false, sb, true) == 0) return PlaceUnpacked(tmp, dest, true);
            Log("Windows' tar couldn't unpack " + archive + ": " + sb.ToString().Trim());
            try { Directory.Delete(tmp, true); } catch { }
        } else {
            Log("Windows' tar can't be used for this archive (" + why + ").");
        }
        Log("Trying zstd.exe and the Builder's own unpacker instead...");
        return UntarWithZstd(archive, dest);
    }

    // null when tar.exe is here and its libarchive has zstd; else what is missing
    string TarCannotZstd(string tar) {
        if (!File.Exists(tar)) return "no tar.exe in " + Path.GetDirectoryName(tar);
        var sb = new StringBuilder();
        try { Exec(tar, "--version", Root, null, null, false, sb, true); } catch (Exception e) { return "tar.exe doesn't run: " + e.Message; }
        string v = sb.ToString().Trim();
        Log("tar: " + v);
        return v.IndexOf("zstd", StringComparison.OrdinalIgnoreCase) >= 0 ? null : "its libarchive has no zstd";
    }

    // zstd.exe (the official release, checked by its sha256) decompresses to the Builder's tar reader, no temp file
    bool UntarWithZstd(string archive, string dest) {
        string zdir = Path.Combine(Toolchain, "zstd");
        string exe = Path.Combine(zdir, "zstd.exe");
        if (!File.Exists(exe)) {
            string zip = Path.Combine(Toolchain, "zstd.download");
            Log("zstd: downloading " + kZstdUrl);
            if (!Download(kZstdUrl, zip)) return false;
            string sha = Sha256Of(zip);
            if (!sha.Equals(kZstdSha, StringComparison.OrdinalIgnoreCase)) {
                Log("zstd: the download's sha256 is " + sha + ", not " + kZstdSha + ": not used.");
                try { File.Delete(zip); } catch { }
                return false;
            }
            downloaded.Add(zdir);
            UnzipTo(zip, zdir, true);
            try { File.Delete(zip); } catch { }
            if (!File.Exists(exe)) { Log("zstd: zstd.exe isn't in the download."); return false; }
        }
        // (--long=31: a window as large as the archive may have used)
        var psi = new ProcessStartInfo(exe, "-d -c -q --long=31 \"" + archive + "\"") {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true, WorkingDirectory = Root };
        using (var p = Process.Start(psi)) {
            var err = new StringBuilder();
            p.ErrorDataReceived += (s, e) => { if (e.Data != null) err.AppendLine(e.Data); };
            p.BeginErrorReadLine();
            bool ok;
            try { ok = UnpackTar(p.StandardOutput.BaseStream, dest, true, "LLVM"); }
            catch (Exception e) { Log("The unpacker stopped: " + e.Message); ok = false; }
            if (!ok) { try { p.Kill(); } catch { } }
            p.WaitForExit();
            if (ok && p.ExitCode != 0) { Log("zstd.exe failed (" + p.ExitCode + "): " + err.ToString().Trim()); ok = false; }
            return ok;
        }
    }

    // the Vulkan headers, and vulkan-1.lib for them: the loader's functions (the prototypes in vulkan_core.h and
    // vulkan_win32.h) as an import library by llvm-dlltool, the way the Vulkan SDK lays them out (Include, Lib)
    bool MakeVulkanSdk(string zip, string dest) {
        string src = dest + "-headers";
        UnzipTo(zip, src, true);
        if (Directory.Exists(dest)) Directory.Delete(dest, true);
        Directory.CreateDirectory(Path.Combine(dest, "Lib"));
        Directory.Move(Path.Combine(src, "include"), Path.Combine(dest, "Include"));
        Directory.Delete(src, true);
        var names = new SortedSet<string>(StringComparer.Ordinal);
        var proto = new System.Text.RegularExpressions.Regex(@"VKAPI_ATTR\s+\w+\s+VKAPI_CALL\s+(vk\w+)\s*\(");
        foreach (string h in new[] { "vulkan_core.h", "vulkan_win32.h" })
            foreach (System.Text.RegularExpressions.Match m in proto.Matches(File.ReadAllText(Path.Combine(dest, "Include", "vulkan", h))))
                names.Add(m.Groups[1].Value);
        string def = Path.Combine(dest, "Lib", "vulkan-1.def");
        File.WriteAllText(def, "LIBRARY vulkan-1.dll\r\nEXPORTS\r\n" + string.Join("\r\n", names) + "\r\n");
        string dlltool = Path.Combine(Toolchain, "llvm", "bin", "llvm-dlltool.exe");
        if (Exec(dlltool, "-m i386:x86-64 -d \"" + def + "\" -l \"" + Path.Combine(dest, "Lib", "vulkan-1.lib") + "\" -D vulkan-1.dll", Root, null, null) != 0) {
            Log("llvm-dlltool couldn't make vulkan-1.lib.");
            return false;
        }
        return true;
    }

    // the Steam Runtime's sysroot (a Linux tar.gz) on Windows: files as they are, links to files as copies of them,
    // links to folders as junctions; names Windows can't hold (a ':', two names but for case) left out, as the build
    // needs none of them. Then include\ beside usr\: clang takes the GCC it finds through lib\ (a junction to usr\lib)
    // and looks for the C++ headers at lib\gcc\...\..\..\..\..\include
    bool UnpackSysroot(string archive, string dest) {
        using (var f = File.OpenRead(archive))
        using (var gz = new GZipStream(f, CompressionMode.Decompress))
            return UnpackTar(gz, dest, false, "Sysroot");
    }

    // the same for any tar stream (LLVM's .tar.zst arrives here through zstd.exe when Windows' tar can't read it);
    // strip: the archive's one top folder taken off
    bool UnpackTar(Stream tar, string dest, bool strip, string what) {
        if (Directory.Exists(dest)) Directory.Delete(dest, true);
        Directory.CreateDirectory(dest);
        var seen = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var links = new List<Tuple<string, string, bool>>();  // name, target, hard
        int skipped = 0, failed = 0;
        string Win(string p) => Path.Combine(dest, p.Replace('/', '\\'));
        bool Ok(string name) {
            if (name.IndexOfAny("<>:\"|?*\\".ToCharArray()) >= 0 || name.Any(c => c < 32)) return false;
            if (name.Split('/').Any(part => part.EndsWith(".") || part.EndsWith(" "))) return false;
            if (seen.TryGetValue(name, out string had) && had != name) return false;
            seen[name] = name;
            return true;
        }
        string Top(string n) { if (!strip) return n; int sl = n.IndexOf('/'); return sl < 0 ? "" : n.Substring(sl + 1); }
        {
            foreach (var e in TarEntries(tar)) {
                string name = Top(TarName(e.Name));
                if (name.Length == 0) { e.Skip(); continue; }
                if (!Ok(name)) { skipped++; e.Skip(); continue; }
                try {
                    if (e.Type == '5') { Directory.CreateDirectory(Win(name)); e.Skip(); }
                    else if (e.Type == '0' || e.Type == '\0' || e.Type == '7') {
                        Directory.CreateDirectory(Path.GetDirectoryName(Win(name)));
                        using (var o = File.Create(Win(name))) e.CopyTo(o);
                    } else if (e.Type == '2') { links.Add(Tuple.Create(name, e.Link, false)); e.Skip(); }
                    else if (e.Type == '1') { links.Add(Tuple.Create(name, Top(TarName(e.Link)), true)); e.Skip(); }
                    else e.Skip();
                } catch (Exception) { failed++; e.Skip(); }
                if (Cancel) return false;
            }
        }
        // the links, a few passes for links to links
        string Resolve(string name, string target, bool hard) {
            if (hard) return Norm(target);
            if (target.StartsWith("/")) return Norm(target.TrimStart('/'));
            int slash = name.LastIndexOf('/');
            return Norm((slash >= 0 ? name.Substring(0, slash + 1) : "") + target);
        }
        var pending = links;
        for (int pass = 0; pass < 10 && pending.Count > 0; pass++) {
            var left = new List<Tuple<string, string, bool>>();
            foreach (var l in pending) {
                string p = Win(l.Item1);
                if (File.Exists(p) || Directory.Exists(p)) continue;
                string t = Resolve(l.Item1, l.Item2, l.Item3);
                if (t == null || t.StartsWith("..")) { left.Add(l); continue; }
                string tp = Win(t);
                try {
                    Directory.CreateDirectory(Path.GetDirectoryName(p));
                    if (Directory.Exists(tp)) Junction(tp, p);
                    else if (File.Exists(tp)) File.Copy(tp, p);
                    else left.Add(l);
                } catch (Exception) { failed++; }
            }
            if (left.Count == pending.Count) break;
            pending = left;
        }
        if (!strip && !Directory.Exists(Path.Combine(dest, "include"))) Junction(Path.Combine(dest, "usr", "include"), Path.Combine(dest, "include"));
        Log(what + ": " + skipped + " names Windows can't hold left out, " + pending.Count + " links to nothing, " + failed + " not written.");
        return true;
    }

    // "a/./b/../c" as "a/c"; null when it climbs out
    static string Norm(string p) {
        var parts = new List<string>();
        foreach (string s in p.Split('/')) {
            if (s.Length == 0 || s == ".") continue;
            if (s == "..") { if (parts.Count == 0) return null; parts.RemoveAt(parts.Count - 1); } else parts.Add(s);
        }
        return string.Join("/", parts);
    }

    static string TarName(string n) {
        if (n.StartsWith("./")) n = n.Substring(2);
        n = n.TrimStart('/');
        return Norm(n) ?? "";
    }

    void Junction(string target, string link) {
        // (mklink /J needs no administrator, unlike a symbolic link)
        Exec(Environment.GetEnvironmentVariable("ComSpec") ?? "cmd.exe", "/c mklink /J \"" + link + "\" \"" + target + "\"", Root, null, null, false, null, true);
    }

    // a tar stream's entries (ustar, with GNU long names and pax paths)
    sealed class TarEntry {
        public string Name, Link; public char Type; public long Size; public Stream From; long read;
        public void CopyTo(Stream o) {
            var buf = new byte[1 << 16];
            while (read < Size) {
                int n = From.Read(buf, 0, (int)Math.Min(buf.Length, Size - read));
                if (n <= 0) throw new EndOfStreamException();
                o.Write(buf, 0, n);
                read += n;
            }
            Pad();
        }
        public void Skip() { CopyTo(Stream.Null); }
        bool padded;
        void Pad() {
            if (padded) return;
            padded = true;
            long pad = (512 - Size % 512) % 512;
            ReadExactly(From, new byte[pad]);
        }
    }

    static void ReadExactly(Stream s, byte[] b) {
        for (int at = 0; at < b.Length;) {
            int n = s.Read(b, at, b.Length - at);
            if (n <= 0) throw new EndOfStreamException();
            at += n;
        }
    }

    static IEnumerable<TarEntry> TarEntries(Stream s) {
        var h = new byte[512];
        string longName = null, longLink = null, paxPath = null, paxLink = null;
        for (;;) {
            try { ReadExactly(s, h); } catch (EndOfStreamException) { yield break; }
            if (h.All(b => b == 0)) yield break;
            string Str(int at, int len) { int end = Array.IndexOf(h, (byte)0, at, len); return Encoding.UTF8.GetString(h, at, (end < 0 ? at + len : end) - at); }
            long size;
            if ((h[124] & 0x80) != 0) { size = 0; for (int i = 125; i < 136; i++) size = (size << 8) | h[i]; }
            else size = Convert.ToInt64(Str(124, 12).Trim(' ', '\0').PadLeft(1, '0'), 8);
            char type = (char)h[156];
            string name = Str(0, 100), link = Str(157, 100);
            if (Str(257, 5) == "ustar") { string prefix = Str(345, 155); if (prefix.Length > 0) name = prefix + "/" + name; }
            var e = new TarEntry { Name = name, Link = link, Type = type, Size = size, From = s };
            if (type == 'L' || type == 'K' || type == 'x') {
                var ms = new MemoryStream();
                e.CopyTo(ms);
                string text = Encoding.UTF8.GetString(ms.ToArray());
                if (type == 'L') longName = text.TrimEnd('\0');
                else if (type == 'K') longLink = text.TrimEnd('\0');
                else {
                    // pax: "<len> key=value\n" records
                    foreach (string rec in text.Split('\n')) {
                        int sp = rec.IndexOf(' '), eq = rec.IndexOf('=');
                        if (sp < 0 || eq < sp) continue;
                        string key = rec.Substring(sp + 1, eq - sp - 1), value = rec.Substring(eq + 1);
                        if (key == "path") paxPath = value; else if (key == "linkpath") paxLink = value;
                    }
                }
                continue;
            }
            if (type == 'g') { e.Skip(); continue; }
            e.Name = paxPath ?? longName ?? e.Name;
            e.Link = paxLink ?? longLink ?? e.Link;
            longName = longLink = paxPath = paxLink = null;
            yield return e;
            e.Skip();  // (whatever the caller left unread; nothing when it read it all)
        }
    }

    string Python => FindOnPath("python.exe") ?? Path.Combine(Toolchain, "python", "python.exe");

    // build.bat's [2/5] to [4/5]: the xbe from the disc, the recompiler's symbols, the recompile; skipped while
    // generated\game is newer than both the xbe and config\game.toml (a recompile touches every partition)
    bool Recompile(string iso) {
        string xbe = Path.Combine(Root, "assets", "default.xbe"), toml = Path.Combine(Root, "config", "game.toml");
        if (!File.Exists(xbe)) {
            Progress(20, "Taking the game from the disc");
            Directory.CreateDirectory(Path.Combine(Root, "assets"));
            if (Exec(Python, "-I tools\\xdvdfs.py \"" + iso + "\" default.xbe assets\\default.xbe", Root, null, null) != 0) { Log("Taking default.xbe from the disc failed."); return false; }
        }
        string mapping = Path.Combine(Root, "generated", "game", "x86_func_mapping.cpp");
        if (File.Exists(mapping) && File.GetLastWriteTimeUtc(mapping) > File.GetLastWriteTimeUtc(xbe) &&
            File.GetLastWriteTimeUtc(mapping) > File.GetLastWriteTimeUtc(toml)) {
            Log("The recompiled game is up to date.");
            return true;
        }
        string sdk = new[] { Path.Combine(Root, "sdk"), Path.Combine(Root, "ref", "XboxXBE-Recomp"), Path.Combine(Root, "..", "XboxXBE-Recomp") }
            .FirstOrDefault(d => File.Exists(Path.Combine(d, "cmake", "XbeRecomp.cmake")));
        string gitExe = FindOnPath("git.exe") ?? Path.Combine(Toolchain, "git", "cmd", "git.exe");
        if (sdk == null) {
            Log("The recompiler's runtime: fetching (git)...");
            sdk = Path.Combine(Root, "sdk");
            if (Exec(gitExe, "clone -q https://github.com/TGP482/XboxXBE-Recomp.git sdk", Root, null, null) != 0 ||
                Exec(gitExe, "-C sdk checkout -q 99078b119b5d5e0d1d6afb1390e29437c0c984c0", Root, null, null) != 0) return false;
        }
        string bin = new[] { Path.Combine(Root, "tools", "bin"), Path.Combine(Root, "out", "build", "android-tools") }
            .FirstOrDefault(d => File.Exists(Path.Combine(d, "xbe_recomp.exe")) && File.Exists(Path.Combine(d, "xbe_symbols.exe")));
        if (bin == null) { Log("No recompiler (tools\\bin or out\\build\\android-tools): use a release, or build the Quest APK once."); return false; }
        if (!File.ReadAllLines(toml).Any(l => l.StartsWith("[symbols]"))) {
            Progress(30, "Finding the game's library functions");
            if (Exec(Path.Combine(bin, "xbe_symbols.exe"), "assets\\default.xbe \"" + Path.Combine(sdk, "xdk") + "\" --out config\\game.toml", Root, null, null) != 0) return false;
        }
        Progress(38, "Recompiling the game");
        if (Exec(Path.Combine(bin, "xbe_recomp.exe"), "config\\game.toml --xdk \"" + Path.Combine(sdk, "xdk") + "\"", Root, null, null, false, null, true) != 0) {
            Log("The recompile failed.");
            return false;
        }
        return true;
    }

    Dictionary<string, string> DesktopEnv() {
        string t = DesktopTools;
        var path = new List<string>();
        if (UseMingw) path.Add(Path.Combine(Mingw, "bin"));
        path.AddRange(new[] { Path.Combine(t, "cmake", "bin"), Path.Combine(t, "ninja"), Llvm, VsInstaller });
        if (File.Exists(Path.Combine(Toolchain, "python", "python.exe"))) path.Add(Path.Combine(Toolchain, "python"));
        if (File.Exists(Path.Combine(Toolchain, "git", "cmd", "git.exe"))) path.Add(Path.Combine(Toolchain, "git", "cmd"));
        return new Dictionary<string, string> {
            // (vswhere on PATH: clang finds Visual Studio's headers and libraries through it)
            ["PATH"] = string.Join(";", path) + ";" + Environment.GetEnvironmentVariable("PATH"),
            ["VULKAN_SDK"] = VulkanSdk,
            ["OpenXR_DIR"] = OpenXrDir,
            ["STEAMRT_ARM64_SYSROOT"] = Sysroot,
        };
    }

    // configured once (the cache keeps its choices; a changed flag would rebuild every partition), then built
    bool CmakeBuild(string dir, string configure, string what) {
        var env = DesktopEnv();
        string build = Path.Combine(Root, dir);
        string generated = Path.Combine(Root, "generated", "game").Replace('\\', '/');
        string xbe = Path.Combine(Root, "assets", "default.xbe").Replace('\\', '/');
        // (a configure that failed leaves a cache but no build.ninja: "ninja: build.ninja not found". start it over)
        if (File.Exists(Path.Combine(build, "CMakeCache.txt")) && !File.Exists(Path.Combine(build, "build.ninja"))) {
            Log("The last configure of " + what + " didn't finish: starting it over.");
            File.Delete(Path.Combine(build, "CMakeCache.txt"));
        }
        if (!File.Exists(Path.Combine(build, "build.ninja"))) {
            Progress(40, "Configuring " + what);
            if (Exec(Cmake, "-S . -B " + dir + " -G Ninja -DCMAKE_BUILD_TYPE=Release " + configure +
                            " \"-DXBE_GENERATED=" + generated + "\" \"-DXBE_IMAGE=" + xbe + "\"", Root, env, null) != 0) {
                Log("Configuring " + what + " failed.");
                return false;
            }
        }
        Progress(45, "Building " + what + " (the first time: 30 to 90 minutes)");
        var step = new System.Text.RegularExpressions.Regex(@"^\[(\d+)/(\d+)\]");
        int last = -1;
        int code = Exec(Cmake, "--build " + dir + " -j", Root, env, null, false, null, false, line => {
            var m = step.Match(line);
            if (!m.Success) return;
            int pc = 45 + 45 * int.Parse(m.Groups[1].Value) / Math.Max(1, int.Parse(m.Groups[2].Value));
            if (pc != last) { last = pc; Progress(pc, "Building " + what + " (" + m.Value + ")"); }
        });
        if (code != 0) { Log("The build failed: the lines above say why."); return false; }
        return true;
    }

    // co-op's room codes: the add-on and epic's library (the release zip's prebuilt\eos, built by the maintainer with
    // epic's sdk) beside the game, which loads them at run time; without them ROOM CODE says it isn't in this build
    void CopyRoomCodes(string target) {
        string dir = Path.Combine(Root, "prebuilt", "eos", target);
        if (!Directory.Exists(dir)) { Log("Room codes: not in this build (no prebuilt\\eos\\" + target + "); DIRECT IP works."); return; }
        foreach (string f in Directory.EnumerateFiles(dir)) File.Copy(f, Path.Combine(DistDir, Path.GetFileName(f)), true);
    }

    static void FreshDir(string d) {
        // (the game updating itself from the headset has this folder as its working one: emptied, not removed)
        try {
            if (Directory.Exists(d)) Directory.Delete(d, true);
        } catch (IOException) {
            foreach (string f in Directory.EnumerateFiles(d)) File.Delete(f);
            foreach (string s in Directory.EnumerateDirectories(d)) Directory.Delete(s, true);
        }
        Directory.CreateDirectory(d);
    }

    static string Slash(string p) => p.Replace('\\', '/');

    bool BuildPcvr() {
        string compilers = UseMingw
            ? "\"-DCMAKE_C_COMPILER=" + Slash(Path.Combine(Mingw, "bin", "x86_64-w64-mingw32-clang.exe")) + "\" \"-DCMAKE_CXX_COMPILER=" + Slash(Path.Combine(Mingw, "bin", "x86_64-w64-mingw32-clang++.exe")) + "\""
            : "\"-DCMAKE_C_COMPILER=" + Slash(Path.Combine(Llvm, "clang.exe")) + "\" \"-DCMAKE_CXX_COMPILER=" + Slash(Path.Combine(Llvm, "clang++.exe")) + "\"";
        if (!CmakeBuild("build-win", compilers + " -DBUILD_TARGET=pcvr", "PCVR")) return false;
        string build = Path.Combine(Root, "build-win");
        string exe = Path.Combine(build, "BlackXR.exe");
        if (!File.Exists(exe)) { Log("No BlackXR.exe was built."); return false; }
        FreshDir(DistDir);
        File.Copy(exe, Path.Combine(DistDir, "BlackXR.exe"));
        foreach (string dll in Directory.EnumerateFiles(build, "*.dll")) File.Copy(dll, Path.Combine(DistDir, Path.GetFileName(dll)));
        // the apk's own assets (skins/, vr/ icons): the exe opens them relative to the working folder (its own when double-clicked)
        string apkAssets = Path.Combine(Root, "app", "src", "main", "assets");
        if (Directory.Exists(apkAssets))
            foreach (string f in Directory.EnumerateFiles(apkAssets, "*", SearchOption.AllDirectories)) {
                string to = Path.Combine(DistDir, f.Substring(apkAssets.Length + 1));
                Directory.CreateDirectory(Path.GetDirectoryName(to));
                File.Copy(f, to, true);
            }
        // the release zip's loader is a dll (a source-built one is linked in)
        string oxr = Path.Combine(DesktopTools, "openxr", "x64", "bin", "openxr_loader.dll");
        if (File.Exists(oxr)) File.Copy(oxr, Path.Combine(DistDir, "openxr_loader.dll"), true);
        CopyRoomCodes("win64");
        if (UseMingw) {
            // llvm-mingw's c++ runtime (libc++, libunwind, winpthreads) beside the exe
            string rt = Path.Combine(Mingw, "x86_64-w64-mingw32", "bin");
            if (Directory.Exists(rt)) foreach (string dll in Directory.EnumerateFiles(rt, "*.dll")) File.Copy(dll, Path.Combine(DistDir, Path.GetFileName(dll)), true);
        } else {
            // Visual Studio's C++ runtime beside the exe (app-local), so the player needs no redistributable installed
            var sb = new StringBuilder();
            Exec(Path.Combine(VsInstaller, "vswhere.exe"), "-latest -products * -property installationPath", Root, null, null, false, sb, true);
            string redist = Path.Combine(sb.ToString().Trim(), "VC", "Redist", "MSVC");
            string crt = Directory.Exists(redist)
                ? Directory.EnumerateDirectories(redist).OrderByDescending(d => d)
                      .SelectMany(d => Directory.Exists(Path.Combine(d, "x64")) ? Directory.EnumerateDirectories(Path.Combine(d, "x64"), "Microsoft.VC*.CRT") : Enumerable.Empty<string>())
                      .FirstOrDefault()
                : null;
            if (crt != null) foreach (string dll in Directory.EnumerateFiles(crt, "*.dll")) File.Copy(dll, Path.Combine(DistDir, Path.GetFileName(dll)), true);
            else Log("Visual Studio's C++ runtime wasn't found to copy: the player needs the VC++ redistributable.");
        }
        Log("PCVR: " + Path.Combine(DistDir, "BlackXR.exe"));
        return true;
    }

    bool BuildSteamFrame() {
        string compilers = "\"-DCMAKE_C_COMPILER=" + Slash(Path.Combine(Llvm, "clang.exe")) + "\" \"-DCMAKE_CXX_COMPILER=" + Slash(Path.Combine(Llvm, "clang++.exe")) + "\"";
        if (!CmakeBuild("build-steamframe", "\"-DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-linux.cmake\" " + compilers + " -DBUILD_TARGET=steamframe", "Steam Frame")) return false;
        string build = Path.Combine(Root, "build-steamframe");
        string bin = Path.Combine(build, "BlackXR");
        if (!File.Exists(bin)) { Log("No BlackXR was built."); return false; }
        // (the disc copied there before is kept: 1.7 GB not copied again)
        Directory.CreateDirectory(DistDir);
        foreach (string f in Directory.EnumerateFiles(DistDir).Where(f => !f.EndsWith(".iso", StringComparison.OrdinalIgnoreCase))) File.Delete(f);
        foreach (string d in Directory.EnumerateDirectories(DistDir)) Directory.Delete(d, true);
        File.Copy(bin, Path.Combine(DistDir, "BlackXR"));
        // sdl built here, by its soname (libSDL3.so.0) as well as its full name
        foreach (string so in Directory.EnumerateFiles(build, "libSDL3.so*")) File.Copy(so, Path.Combine(DistDir, Path.GetFileName(so)), true);
        CopyRoomCodes("linux-arm64");
        string full = Directory.EnumerateFiles(build, "libSDL3.so.0.*").FirstOrDefault();
        if (full != null) File.Copy(full, Path.Combine(DistDir, "libSDL3.so.0"), true);
        // the openxr loader from the sysroot (glibc, libstdc++, zlib and the vulkan loader are the Steam Runtime's own)
        string lib = Path.Combine(Sysroot, "usr", "lib", "aarch64-linux-gnu");
        File.Copy(Path.Combine(lib, "libopenxr_loader.so.1"), Path.Combine(DistDir, "libopenxr_loader.so.1"), true);
        // the launcher: these libraries beside it first (windows keeps no exec bit: it sets it), and the disc and the
        // HD textures put where the game looks for them (SDL's pref path: $XDG_DATA_HOME or ~/.local/share,
        // slimybirch/blackxr), each only when missing there or newer (cp -u)
        File.WriteAllText(Path.Combine(DistDir, "BlackXR.sh"),
            "#!/bin/sh\nhere=\"$(cd \"$(dirname \"$0\")\" && pwd)\"\nchmod +x \"$here/BlackXR\" 2>/dev/null\n" +
            "data=\"${XDG_DATA_HOME:-$HOME/.local/share}/slimybirch/blackxr\"\nmkdir -p \"$data\"\n" +
            "for f in \"$here\"/*.iso \"$here/vr_grips_disc.bin\"; do\n  [ -f \"$f\" ] && cp -u \"$f\" \"$data/\"\ndone\n" +
            "if [ -d \"$here/textures_hd\" ]; then\n" +
            "  mkdir -p \"$data/textures_hd\" && cp -u \"$here\"/textures_hd/*.ktx2 \"$here\"/textures_hd/*.txt \"$data/textures_hd/\" 2>/dev/null\nfi\n" +
            "export LD_LIBRARY_PATH=\"$here${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}\"\nexec \"$here/BlackXR\" \"$@\"\n", new UTF8Encoding(false));
        Log("Steam Frame: " + DistDir + " (start it with BlackXR.sh)");
        return true;
    }

    // ---- helpers
    Dictionary<string, string> JavaEnv() {
        var env = new Dictionary<string, string>();
        if (File.Exists(Path.Combine(Jdk, "lib", "jvm.cfg"))) env["JAVA_HOME"] = Jdk;
        return env;
    }

    static string FindOnPath(string exe) {
        foreach (string dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(';')) {
            try {
                string p = Path.Combine(dir.Trim(), exe);
                if (File.Exists(p) && !p.Contains("WindowsApps")) return p;  // (not the Store's python stub)
            } catch { }
        }
        return null;
    }

    bool Download(string url, string file, Action<int> percent = null) {
        try {
            using (var wc = new WebClient()) {
                wc.Headers.Add("User-Agent", "BlackQuestBuilder");
                int last = -1;
                wc.DownloadProgressChanged += (s, e) => {
                    if (e.ProgressPercentage / 10 != last) { last = e.ProgressPercentage / 10; Log("  " + e.ProgressPercentage + "%"); }
                    percent?.Invoke(e.ProgressPercentage);
                    if (Cancel) wc.CancelAsync();
                };
                var done = new ManualResetEvent(false);
                Exception err = null;
                wc.DownloadFileCompleted += (s, e) => { err = e.Error ?? (e.Cancelled ? new Exception("cancelled") : null); done.Set(); };
                wc.DownloadFileAsync(new Uri(url), file);
                done.WaitOne();
                if (err != null) { Log("Download failed: " + err.Message); return false; }
            }
            return true;
        } catch (Exception e) {
            Log("Download failed: " + e.Message);
            return false;
        }
    }

    // a zip into dest; strip: its single top folder taken off (the JDK's)
    bool FetchZip(string url, string dest, bool strip) {
        string zip = Path.Combine(Toolchain, "download.zip");
        if (!Download(url, zip)) return false;
        string tmp = dest + "-unzip";
        if (Directory.Exists(tmp)) Directory.Delete(tmp, true);
        try { ZipFile.ExtractToDirectory(zip, tmp); }
        catch (Exception e) { Log("Unpacking " + Path.GetFileName(dest) + " failed: " + e.Message + " (a shorter tools folder, not in OneDrive, usually fixes it)"); return false; }
        File.Delete(zip);
        if (Directory.Exists(dest)) Directory.Delete(dest, true);
        string[] top = Directory.GetDirectories(tmp);
        if (strip && top.Length == 1 && Directory.GetFiles(tmp).Length == 0) {
            Directory.Move(top[0], dest);
            Directory.Delete(tmp, true);
        } else {
            Directory.Move(tmp, dest);
        }
        return true;
    }

    // a program, its output to the log (or into sb); stdin: text fed to it; elevated: its own window, as the VS
    // installer needs; quiet: nothing logged
    int Exec(string exe, string args, string dir, Dictionary<string, string> env, string stdin, bool elevated = false,
             StringBuilder sb = null, bool quiet = false, Action<string> onLine = null) {
        var psi = new ProcessStartInfo(exe, args) { WorkingDirectory = dir };
        if (elevated) {
            psi.UseShellExecute = true;
        } else {
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.RedirectStandardOutput = true;
            psi.RedirectStandardError = true;
            psi.RedirectStandardInput = stdin != null;
            psi.StandardOutputEncoding = Encoding.UTF8;
            if (env != null) foreach (var kv in env) psi.EnvironmentVariables[kv.Key] = kv.Value;
        }
        using (var p = Process.Start(psi)) {
            if (!elevated) {
                DataReceivedEventHandler h = (s, e) => {
                    if (e.Data == null) return;
                    if (sb != null) sb.AppendLine(e.Data);
                    if (!quiet) Log(e.Data);
                    onLine?.Invoke(e.Data);
                };
                p.OutputDataReceived += h;
                p.ErrorDataReceived += h;
                p.BeginOutputReadLine();
                p.BeginErrorReadLine();
                if (stdin != null) { p.StandardInput.Write(stdin); p.StandardInput.Close(); }
            }
            while (!p.WaitForExit(500)) {
                if (Cancel) { try { p.Kill(); } catch { } return -1; }
            }
            p.WaitForExit();
            return p.ExitCode;
        }
    }
}

}  // namespace BlackQuestBuilder
