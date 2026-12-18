// BlackQuest Builder (phase 10): the player's one-button way from their disc to BlackQuest on their headset.
// It sits in the BlackQuest folder (beside build.bat) and does its work there.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows.Forms;

namespace BlackQuestBuilder {

static class Program {
    [STAThread]
    static void Main() {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        string root = FindRoot(AppDomain.CurrentDomain.BaseDirectory);
        if (root == null) {
            MessageBox.Show("Put BlackQuestBuilder.exe in the BlackQuest folder (the one with build.bat) and start it from there.",
                            "Black XR Builder");
            return;
        }
        // an update's old Builder, renamed while it ran
        try { File.Delete(Path.Combine(root, "BlackQuestBuilder.old.exe")); } catch { }
        // --match <pack> <dumps> <map>: the HD pack's map from an Xbox texture dump (a developer's step, once)
        {
            string[] a = Environment.GetCommandLineArgs();
            int m = Array.IndexOf(a, "--match");
            if (m > 0 && m + 3 < a.Length) {
                var w = new StreamWriter(a[m + 3] + ".log", false) { AutoFlush = true };
                HdPack.Match(a[m + 1], a[m + 2], a[m + 3], line => w.WriteLine(line));
                w.Close();
                Environment.Exit(0);
            }
        }
        // --convert <pack> <dest>: the HD pack's textures alone (tools\hd_map.txt and portingpete's list) into dest (tests)
        {
            string[] a = Environment.GetCommandLineArgs();
            int m = Array.IndexOf(a, "--convert");
            if (m > 0 && m + 2 < a.Length) {
                var w = new StreamWriter(Path.Combine(a[m + 2], "..", "hd-convert.log"), false) { AutoFlush = true };
                int n = HdPack.Convert(a[m + 1], Path.Combine(root, "tools", "hd_map.txt"), a[m + 2], 1024, line => w.WriteLine(line), () => false);
                w.Close();
                Environment.Exit(n < 0 ? 1 : 0);
            }
        }
        // --sheet <pack> <dumps> <map> <png> <from> <step> <count>: a review sheet of the map's pairs
        {
            string[] a = Environment.GetCommandLineArgs();
            int m = Array.IndexOf(a, "--sheet");
            if (m > 0 && m + 7 < a.Length) {
                HdPack.Sheet(a[m + 1], a[m + 2], a[m + 3], a[m + 4], int.Parse(a[m + 5]), int.Parse(a[m + 6]), int.Parse(a[m + 7]));
                Environment.Exit(0);
            }
        }
        // --build <iso> [--hd <dir>] [--device <serial>] --log <file>: the whole job with no window (tests; the exit code
        // says how it went)
        {
            string[] a = Environment.GetCommandLineArgs();
            int b = Array.IndexOf(a, "--build"), l = Array.IndexOf(a, "--log");
            int hi = Array.IndexOf(a, "--hd"), di = Array.IndexOf(a, "--device");  // (the HD pack; a headset to install on)
            string hdArg = hi > 0 && hi + 1 < a.Length ? a[hi + 1] : "", devArg = di > 0 && di + 1 < a.Length ? a[di + 1] : null;
            if (b > 0 && b + 1 < a.Length) {
                string logFile = l > 0 && l + 1 < a.Length ? a[l + 1] : Path.Combine(root, "out", "builder.log");
                var pipe = new Pipeline(root);
                var w = new StreamWriter(logFile, false) { AutoFlush = true };
                pipe.Log = line => { lock (w) w.WriteLine(line); };
                pipe.Progress = (pc, what) => { lock (w) w.WriteLine("== " + pc + "% " + what); };
                bool ok = pipe.Run(a[b + 1], hdArg, devArg);
                w.WriteLine(ok ? "== OK" : "== FAILED");
                w.Close();
                Environment.Exit(ok ? 0 : 1);
            }
        }
        // --update-build <pcvr|steamframe> --log <file> [--no-apply]: the game's own update (native/update.cpp, pcvr):
        // the release laid over the folder, then the target rebuilt from the disc the window last used, no window;
        // "== N% what" lines, then "== OK" or "== FAILED" (a new Builder carries on with --no-apply)
        {
            string[] a = Environment.GetCommandLineArgs();
            int ub = Array.IndexOf(a, "--update-build"), l = Array.IndexOf(a, "--log");
            if (ub > 0 && ub + 1 < a.Length) {
                string logFile = l > 0 && l + 1 < a.Length ? a[l + 1] : Path.Combine(root, "out", "ingame_update.log");
                string self = System.Diagnostics.Process.GetCurrentProcess().MainModule.FileName;
                var w = new StreamWriter(logFile, Array.IndexOf(a, "--no-apply") > 0) { AutoFlush = true };
                Action<string> log = line => { lock (w) w.WriteLine(line); };
                var settings = Settings.Load();
                bool hdRedo = Array.IndexOf(a, "--hd-redo") > 0;
                if (Array.IndexOf(a, "--no-apply") < 0) {
                    log("== 1% Downloading the update");
                    Release r = Updater.Check(root, out string err);
                    if (r == null) log(err ?? "No newer release to apply.");
                    else {
                        if (!Updater.Apply(root, r, log, out bool changed)) { log("== FAILED"); w.Close(); Environment.Exit(1); }
                        hdRedo = r.HdRedo;
                        if (changed) {
                            // the new Builder builds: its code may differ
                            w.Close();
                            var p = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(self,
                                "--update-build " + a[ub + 1] + " --log \"" + logFile + "\" --no-apply" + (hdRedo ? " --hd-redo" : "")) { UseShellExecute = false, WorkingDirectory = root });
                            p.WaitForExit();
                            Environment.Exit(p.ExitCode);
                        }
                    }
                }
                // (user 2026-12-18: "couldn't find the disc" with Black.iso beside the game) the disc: the one the game
                // loaded (--iso), else the window's last, else where the game looks (BLACK_ISO, its folder and data
                // folder, the repo's root); kept as the window's for next time
                int ii = Array.IndexOf(a, "--iso");
                string disc = ii > 0 && ii + 1 < a.Length && File.Exists(a[ii + 1]) ? a[ii + 1] : null;
                if (disc == null && !string.IsNullOrEmpty(settings.Iso) && File.Exists(settings.Iso)) disc = settings.Iso;
                if (disc == null) {
                    var places = new List<string>();
                    string env = Environment.GetEnvironmentVariable("BLACK_ISO");
                    if (!string.IsNullOrEmpty(env)) {
                        if (File.Exists(env)) places.Add(env);
                        else if (Directory.Exists(env)) places.AddRange(Directory.GetFiles(env, "*.iso"));
                    }
                    foreach (string d in new[] { Path.Combine(root, "dist", "pcvr"), Pipeline.PcvrDataDir, root })
                        if (Directory.Exists(d)) places.AddRange(Directory.GetFiles(d, "*.iso"));
                    disc = places.FirstOrDefault();
                }
                if (disc != null && disc != settings.Iso) {
                    log("The disc: " + disc);
                    settings.Iso = disc;
                    settings.Save();
                }
                if (disc == null) {
                    log("No disc found: put Black.iso beside BlackXR.exe, or run the Builder once on this PC.");
                    log("== FAILED");
                    w.Close();
                    Environment.Exit(1);
                }
                var pipe = new Pipeline(root) { BuildFor = a[ub + 1] == "steamframe" ? Pipeline.Target.SteamFrame : Pipeline.Target.Pcvr, HdRedo = hdRedo };
                pipe.Log = log;
                pipe.Progress = (pc, what) => log("== " + Math.Max(2, pc) + "% " + what);
                bool ok = pipe.Run(settings.Iso, hdRedo ? settings.HdPack : "", null);
                log(ok ? "== OK" : "== FAILED");
                w.Close();
                Environment.Exit(ok ? 0 : 1);
            }
        }
        // --contact <dumps> <map> <prefix>: contact sheets of the textures the upscaler would take, numbered (sorting)
        {
            string[] a = Environment.GetCommandLineArgs();
            int c = Array.IndexOf(a, "--contact");
            if (c > 0 && c + 3 < a.Length) {
                Upscaler.Contact(a[c + 1], a[c + 2], a[c + 3]);
                Environment.Exit(0);
            }
        }
        // --upscale <dumps> <map> <out> <sample> <sheet prefix> [model]: the dump's textures without an HD match upscaled
        // (Real-ESRGAN in toolchain\realesrgan), a sample of them with review sheets (tests)
        {
            string[] a = Environment.GetCommandLineArgs();
            int u = Array.IndexOf(a, "--upscale");
            if (u > 0 && u + 5 < a.Length) {
                var w = new StreamWriter(a[u + 3] + ".log", false) { AutoFlush = true };
                string exe = Path.Combine(root, "toolchain", "realesrgan", "realesrgan-ncnn-vulkan.exe");
                string model = u + 6 < a.Length ? a[u + 6] : "realesrgan-x4plus";
                // [only] a file of candidate numbers ("-": all but alpha), [method] esrgan or bicubic
                // ("!" before the file: the numbers left out of all but alpha ones instead)
                HashSet<int> only = null, skip = null;
                bool not = u + 7 < a.Length && a[u + 7].StartsWith("!");
                if (u + 7 < a.Length && a[u + 7] != "-")
                    (not ? ref skip : ref only) = new HashSet<int>(File.ReadAllText(a[u + 7].TrimStart('!')).Split(new[] { ' ', ',', '\n', '\r' }, StringSplitOptions.RemoveEmptyEntries).Select(int.Parse));
                string method = u + 8 < a.Length ? a[u + 8] : "esrgan";
                int n = Upscaler.Run(a[u + 1], a[u + 2], a[u + 3], exe, model, int.Parse(a[u + 4]), a[u + 5] == "-" ? null : a[u + 5],
                                     line => w.WriteLine(line), only, method, skip);
                w.Close();
                Environment.Exit(n > 0 ? 0 : 1);
            }
        }
        // --apply <zip or url> <tag> --log <file>: an update's apply alone, no window (tests)
        {
            string[] a = Environment.GetCommandLineArgs();
            int u = Array.IndexOf(a, "--apply"), l = Array.IndexOf(a, "--log");
            if (u > 0 && u + 2 < a.Length) {
                var w = new StreamWriter(l > 0 && l + 1 < a.Length ? a[l + 1] : Path.Combine(root, "out", "update.log"), false) { AutoFlush = true };
                string src = a[u + 1];
                var r = new Release { Tag = a[u + 2], Name = "Black XR " + a[u + 2], Zip = src.Contains("://") ? src : new Uri(Path.GetFullPath(src)).AbsoluteUri };
                bool ok = Updater.Apply(root, r, line => w.WriteLine(line), out bool changed);
                w.WriteLine((ok ? "== OK" : "== FAILED") + (changed ? ", the Builder changed" : ""));
                w.Close();
                Environment.Exit(ok ? 0 : 1);
            }
        }
        string[] cl = Environment.GetCommandLineArgs();
        var form = new MainForm(root, Array.IndexOf(cl, "--after-update") > 0, Array.IndexOf(cl, "--hd-redo") > 0);
        // --shot <png>: the window drawn to a file once shown, then closed (screenshots for the docs and tests)
        string[] args = Environment.GetCommandLineArgs();
        int at = Array.IndexOf(args, "--shot");
        if (at > 0 && at + 1 < args.Length) {
            string file = args[at + 1];
            var t = new Timer { Interval = 4000 };
            t.Tick += (s, e) => {
                t.Stop();
                using (var bmp = new System.Drawing.Bitmap(form.Width, form.Height)) {
                    form.DrawToBitmap(bmp, new System.Drawing.Rectangle(0, 0, form.Width, form.Height));
                    bmp.Save(file, System.Drawing.Imaging.ImageFormat.Png);
                }
                form.Close();
            };
            form.Shown += (s, e) => t.Start();
        }
        Application.Run(form);
    }

    // the folder with build.bat: this one or one above (out\builder\bin while developing)
    static string FindRoot(string dir) {
        for (var d = new DirectoryInfo(dir); d != null; d = d.Parent)
            if (File.Exists(Path.Combine(d.FullName, "build.bat"))) return d.FullName;
        return null;
    }
}

// the choices kept between runs, in %LOCALAPPDATA%\BlackQuest\builder.txt (key=value)
public sealed class Settings {
    public string Iso = "", HdPack = "", Wifi = "", Device = "", Tools = "", Jdk = "", Sdk = "", Target = "quest";
    public bool Cleanup;
    static string FilePath => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BlackQuest", "builder.txt");

    public static Settings Load() {
        var s = new Settings();
        try {
            var kv = new Dictionary<string, string>();
            foreach (string line in File.ReadAllLines(FilePath)) {
                int eq = line.IndexOf('=');
                if (eq > 0) kv[line.Substring(0, eq)] = line.Substring(eq + 1);
            }
            kv.TryGetValue("iso", out s.Iso);
            kv.TryGetValue("hd", out s.HdPack);
            kv.TryGetValue("wifi", out s.Wifi);
            kv.TryGetValue("device", out s.Device);
            kv.TryGetValue("tools", out s.Tools);
            kv.TryGetValue("jdk", out s.Jdk);
            kv.TryGetValue("sdk", out s.Sdk);
            kv.TryGetValue("target", out s.Target);
            s.Cleanup = kv.TryGetValue("cleanup", out string c) && c == "1";
            s.Tools = s.Tools ?? ""; s.Jdk = s.Jdk ?? ""; s.Sdk = s.Sdk ?? ""; s.Target = s.Target ?? "quest";
        } catch { }
        return s;
    }

    public void Save() {
        try {
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath));
            File.WriteAllLines(FilePath, new[] { "iso=" + Iso, "hd=" + HdPack, "wifi=" + Wifi, "device=" + Device, "tools=" + Tools,
                                                 "jdk=" + Jdk, "sdk=" + Sdk, "cleanup=" + (Cleanup ? "1" : "0"), "target=" + Target });
        } catch { }
    }
}

}  // namespace BlackQuestBuilder
