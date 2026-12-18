// The options menu's update check: BlackActivity asks GitHub and shows the answer in a dialog of its own; on desktop
// the code below asks it and the panel's notice tells the player to run the Builder
#include <atomic>
#include <string>
#include <vector>

#ifdef __ANDROID__
#include <jni.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

namespace host {

// a method of the activity; any thread, SDL attaches it to the VM. a missing method leaves an exception pending,
// which aborts the app at the next JNI call unless cleared
template <typename F>
static void WithActivity(const char* name, const char* sig, F&& call) {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, name, sig);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (m) call(env, activity, m);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
}

// the headset's body tracking allowed (BlackActivity asks once); asked of it at most once a second
bool BodyTrackingAllowed() {
    static std::atomic<int64_t> next{0};
    static std::atomic<bool> allowed{false};
    if (allowed.load()) return true;
    const int64_t now = int64_t(SDL_GetTicks());
    if (now < next.load()) return false;
    next = now + 1000;
    bool v = false;
    WithActivity("bodyTrackingAllowed", "()Z", [&](JNIEnv* env, jobject a, jmethodID m) { v = env->CallBooleanMethod(a, m); });
    allowed = v;
    return v;
}

void CheckForUpdates() {
    WithActivity("checkForUpdates", "()V", [](JNIEnv* env, jobject a, jmethodID m) { env->CallVoidMethod(a, m); });
}

// asked once, then kept here: the menu reads it every frame
static std::atomic<int> g_startup{-1};

bool StartupCheck() {
    int v = g_startup.load();
    if (v < 0) {
        v = 1;
        WithActivity("isStartupCheckEnabled", "()Z",
                     [&](JNIEnv* env, jobject a, jmethodID m) { v = env->CallBooleanMethod(a, m) ? 1 : 0; });
        g_startup = v;
    }
    return v != 0;
}

void SetStartupCheck(bool on) {
    g_startup = on ? 1 : 0;
    WithActivity("setStartupCheckEnabled", "(Z)V",
                 [&](JNIEnv* env, jobject a, jmethodID m) { env->CallVoidMethod(a, m, jboolean(on)); });
}

// the in-headset update is pcvr's (below): none here
bool CanUpdateHere() { return false; }
bool UpdateOffer(std::string&, std::vector<std::string>&) { return false; }
void DismissUpdate() {}
void StartUpdate() {}
int UpdateState(std::string&) { return -1; }
bool Updating() { return false; }
void SetLoadedDisc(const std::string&) {}
std::string LoadedDisc() { return {}; }

}  // namespace host
#else
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include "app/app.h"
#include "build_info.h"
#include "core/log.h"

#include <chrono>
#include <cstdlib>
#include <mutex>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define popen _popen
#define pclose _pclose
#endif

namespace app {
void SetUpdateNotice(const std::string& text);
}

namespace host {

namespace {

// the latest release's tag through the system's curl (windows 10+ and steamos ship it): no http library to link
// the release's notes (the JSON's "body"): its "What's Changed" list, each "- " line, the markdown's ** dropped
std::vector<std::string> g_changes_found;
std::string JsonString(const std::string& body, const char* key) {
    size_t k = body.find(std::string("\"") + key + "\"");
    if (k == std::string::npos) return {};
    size_t a = body.find('"', body.find(':', k) + 1);
    if (a == std::string::npos) return {};
    std::string out;
    for (size_t i = a + 1; i < body.size(); i++) {
        char ch = body[i];
        if (ch == '"') break;
        if (ch != '\\' || i + 1 >= body.size()) {
            out += ch;
            continue;
        }
        char e = body[++i];
        if (e == 'n') out += '\n';
        else if (e == 'r' || e == 't') out += ' ';
        else if (e == 'u' && i + 4 < body.size()) {
            const unsigned cp = unsigned(std::strtoul(body.substr(i + 1, 4).c_str(), nullptr, 16));
            i += 4;
            if (cp < 0x80) out += char(cp);
            else if (cp < 0x800) out += char(0xC0 | (cp >> 6)), out += char(0x80 | (cp & 0x3F));
            else out += char(0xE0 | (cp >> 12)), out += char(0x80 | ((cp >> 6) & 0x3F)), out += char(0x80 | (cp & 0x3F));
        } else out += e;
    }
    return out;
}
std::vector<std::string> Changes(const std::string& notes) {
    std::vector<std::string> out;
    size_t at = notes.find("## What's Changed");
    if (at == std::string::npos) return out;
    std::string line;
    for (size_t i = notes.find('\n', at); i != std::string::npos && i < notes.size(); ) {
        size_t e = notes.find('\n', i + 1);
        line = notes.substr(i + 1, e == std::string::npos ? std::string::npos : e - i - 1);
        if (line.rfind("## ", 0) == 0) break;
        if (line.rfind("- ", 0) == 0) {
            std::string t;
            for (size_t k = 2; k < line.size(); k++)
                if (!(line[k] == '*' && k + 1 < line.size() && line[k + 1] == '*')) t += line[k];
                else k++;
            out.push_back(t);
        }
        i = e;
    }
    return out;
}

std::string LatestTag() {
    FILE* p = popen("curl -s -m 10 -H \"Accept: application/vnd.github+json\" "
                    "https://api.github.com/repos/Slimybirch/BlackXR/releases/latest", "r");
    if (!p) return {};
    std::string body;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof(buf), p)) > 0;) body.append(buf, n);
    pclose(p);
    g_changes_found = Changes(JsonString(body, "body"));
    size_t k = body.find("\"tag_name\"");
    if (k == std::string::npos) return {};
    size_t a = body.find('"', body.find(':', k) + 1), b = a == std::string::npos ? a : body.find('"', a + 1);
    return b == std::string::npos ? std::string() : body.substr(a + 1, b - a - 1);
}

// "v0.6.4" against "0.6.3": number by number
bool Newer(const std::string& tag, const std::string& mine) {
    auto parts = [](const std::string& v) {
        std::vector<int> out;
        int n = -1;
        for (char c : v) {
            if (c >= '0' && c <= '9') n = (n < 0 ? 0 : n * 10) + (c - '0');
            else if (n >= 0) out.push_back(n), n = -1;
        }
        if (n >= 0) out.push_back(n);
        return out;
    };
    return parts(tag) > parts(mine);
}

// the in-headset update (pcvr): the newer release's tag, its progress (-1 none, 0..100, 101 done, -2 failed)
std::mutex g_up_lock;
std::string g_tag, g_what;
std::vector<std::string> g_changes;  // the newer release's "What's Changed" (the prompt)
bool g_dismissed = false;            // LATER: not asked again this run
std::atomic<int> g_pct{-1};

// the player's choice kept beside the settings: the file's presence turns the startup check off
std::filesystem::path OffFile() { return app::ExeDir() / "no_update_check"; }

}  // namespace

void CheckForUpdates() {
    std::thread([] {
        std::string tag = LatestTag();
        if (tag.empty()) {
            LOGW("update: no answer from github");
            return;
        }
        LOGR("Update: latest %s, this build %s", tag.c_str(), BLACK_VERSION);
        // dev_update_offer: a newer one pretended (the prompt's test; the changes are the real release's)
        if (std::filesystem::exists(app::ExeDir() / "dev_update_offer")) tag = "v9.9.9";
        if (!Newer(tag, BLACK_VERSION)) return;
        // pcvr updates through the Builder (it rebuilds the game from the player's disc); the steam frame's launcher
        // fetches and rebuilds on its own
        app::SetUpdateNotice("Black XR " + tag + " is out: " + std::string(BLACK_UPDATE_HOW));
        std::lock_guard lock(g_up_lock);
        g_tag = tag;
        g_changes = g_changes_found;
    }).detach();
}

// pcvr's update from the headset: the Builder beside the source (BlackXRBuilder.exe --update-build pcvr) lays the
// release over the folder and rebuilds, its log read for the TV (room.cpp puts the panel there); this exe and its
// dlls moved aside first (windows lets a running image be moved, not overwritten), back if it fails; done, the new
// exe started and this one gone. The steam frame's game is built on the pc: its notice says so
namespace {
#ifdef _WIN32
std::filesystem::path OwnExe() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return n ? std::filesystem::path(std::wstring(buf, n)) : std::filesystem::path();
}
std::filesystem::path SourceRoot() {
    std::error_code ec;
    for (auto d = OwnExe().parent_path(); !d.empty(); d = d.parent_path()) {
        if (std::filesystem::exists(d / "build.bat", ec)) return d;
        if (d == d.parent_path()) break;
    }
    return {};
}
std::filesystem::path Builder(const std::filesystem::path& root) {
    std::error_code ec;
    for (const char* n : {"BlackXRBuilder.exe", "BlackQuestBuilder.exe"})
        if (std::filesystem::exists(root / n, ec)) return root / n;
    return {};
}
#endif
}  // namespace

bool CanUpdateHere() {
#ifdef _WIN32
    if (std::string(BLACK_TARGET) != "pcvr") return false;
    {
        std::lock_guard lock(g_up_lock);
        if (g_tag.empty()) return false;
    }
    static const bool can = [] { auto r = SourceRoot(); return !r.empty() && !Builder(r).empty(); }();
    return can;
#else
    return false;
#endif
}

// (user 2026-12-18: a prompt, not a button on the side panel) a newer release to offer: its tag and changes, while
// it can be done here, isn't under way and wasn't put off this run
bool UpdateOffer(std::string& tag, std::vector<std::string>& changes) {
    if (!CanUpdateHere() || g_pct.load() != -1) return false;
    std::lock_guard lock(g_up_lock);
    if (g_dismissed || g_tag.empty()) return false;
    tag = g_tag, changes = g_changes;
    return true;
}
void DismissUpdate() {
    std::lock_guard lock(g_up_lock);
    g_dismissed = true;
    LOGR("update: %s put off till the next start", g_tag.c_str());
}

int UpdateState(std::string& what) {
    std::lock_guard lock(g_up_lock);
    what = g_what;
    return g_pct.load();
}

bool Updating() { return g_pct.load() != -1; }

static std::mutex g_disc_lock;
static std::string g_disc;
void SetLoadedDisc(const std::string& path) {
    std::lock_guard lock(g_disc_lock);
    g_disc = path;
}
std::string LoadedDisc() {
    std::lock_guard lock(g_disc_lock);
    return g_disc;
}

void StartUpdate() {
#ifdef _WIN32
    if (g_pct.load() >= 0 && g_pct.load() <= 100) return;
    const auto root = SourceRoot(), builder = Builder(root), exe = OwnExe(), dir = exe.parent_path();
    if (root.empty() || builder.empty()) return;
    auto say = [](int pct, const std::string& w) {
        std::lock_guard lock(g_up_lock);
        g_what = w;
        g_pct = pct;
    };
    say(0, "Starting the Builder");
    std::thread([=] {
        std::error_code ec;
        const auto aside = root / "out" / "pcvr_running";
        std::filesystem::remove_all(aside, ec);
        std::filesystem::create_directories(aside, ec);
        std::vector<std::filesystem::path> moved;
        for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
            auto ext = e.path().extension().string();
            for (auto& c : ext) c = char(std::tolower(c));
            if (ext != ".exe" && ext != ".dll") continue;
            std::filesystem::rename(e.path(), aside / e.path().filename(), ec);
            if (!ec) moved.push_back(e.path().filename());
        }
        auto put_back = [&] {
            for (const auto& n : moved)
                if (!std::filesystem::exists(dir / n)) std::filesystem::rename(aside / n, dir / n, ec);
        };
        const auto log = root / "out" / "ingame_update.log";
        std::filesystem::remove(log, ec);
        std::wstring cmd = L"\"" + builder.wstring() + L"\" --update-build pcvr --log \"" + log.wstring() + L"\"";
        // (user 2026-12-18: "couldn't find the disc" with Black.iso beside the game) the disc the game loaded, for
        // the Builder to rebuild from (it only knew its own window's)
        if (const std::string disc = LoadedDisc(); !disc.empty())
            cmd += L" --iso \"" + std::filesystem::path(disc).wstring() + L"\"";
        STARTUPINFOW si{sizeof si};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, root.wstring().c_str(), &si, &pi)) {
            put_back();
            say(-2, "The Builder didn't start");
            return;
        }
        LOGR("update: the Builder's rebuilding (%s)", log.string().c_str());
        // its log: "== N% what", then "== OK" or "== FAILED"
        bool ok = false, done = false;
        std::string last;
        while (!done) {
            done = WaitForSingleObject(pi.hProcess, 500) == WAIT_OBJECT_0;
            std::ifstream f(log);
            for (std::string line; std::getline(f, line);) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line == "== OK") ok = true;
                else if (line.rfind("== ", 0) == 0 && line != "== FAILED") {
                    int pct = std::atoi(line.c_str() + 3);
                    size_t sp = line.find(' ', 3);
                    if (pct >= 0 && pct <= 100 && sp != std::string::npos) say(pct, line.substr(sp + 1));
                } else if (!line.empty() && line.rfind("== ", 0) != 0) last = line;
            }
        }
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess), CloseHandle(pi.hThread);
        if (!ok || code != 0 || !std::filesystem::exists(exe)) {
            put_back();
            LOGR("update: the rebuild failed (%s)", last.c_str());
            say(-2, "The update failed: " + last);
            return;
        }
        say(101, "Done: restarting");
        LOGR("update: rebuilt; restarting into the new BlackXR.exe");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        std::wstring again = L"\"" + exe.wstring() + L"\"";
        STARTUPINFOW s2{sizeof s2};
        PROCESS_INFORMATION p2{};
        if (CreateProcessW(nullptr, again.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.wstring().c_str(), &s2, &p2)) {
            CloseHandle(p2.hProcess), CloseHandle(p2.hThread);
            std::_Exit(0);
        }
        say(-2, "Rebuilt: start Black XR again");
    }).detach();
#endif
}

static std::atomic<int> g_startup{-1};

bool StartupCheck() {
    int v = g_startup.load();
    if (v < 0) {
        std::error_code ec;
        v = std::filesystem::exists(OffFile(), ec) ? 0 : 1;
        g_startup = v;
    }
    return v != 0;
}

void SetStartupCheck(bool on) {
    g_startup = on ? 1 : 0;
    std::error_code ec;
    if (on) std::filesystem::remove(OffFile(), ec);
    else std::ofstream(OffFile()) << "off\n";
}

}  // namespace host
#endif
