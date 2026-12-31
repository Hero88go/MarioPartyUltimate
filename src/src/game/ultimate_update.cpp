// Mario Party Ultimate's updater: the latest release of its GitHub page, put in this program's place.
//
// check() asks GitHub for the latest release and compares its number with this program's. get() downloads its Windows zip
// (on Linux its MPU-<version>-Linux.tar.gz, unpacked by the system's tar, which keeps what may be run)
// into <program>/update, compares it with the SHA-256 GitHub gives for it, unpacks it with Windows' own tar.exe and puts its
// files in the place of these: the old ones are renamed first (a running program can be), put back if anything fails,
// and deleted at the next start. ROMs, saves, settings and mods are never touched. Nothing is sent but the question.
// Only HTTPS, with Windows' own certificates check; a release without a checksum is refused.
#include "ultimate_update.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#include "json/json.hpp"
#include "ultimate_linux.h"
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#endif

extern const std::string build_string; // main.cpp
namespace fs = std::filesystem;

namespace {
    // <owner>/<name> of the GitHub page with the releases. Empty: there is none yet.
    constexpr const char* kRepo = "Hero88go/MarioPartyUltimate";
    std::string repo() {
        const char* lab = std::getenv("MPU_LAB_UPDATE_REPO"); // tests
        return lab ? lab : kRepo;
    }
    // Tests: MPU_LAB_UPDATE_PORT, a server on this PC (127.0.0.1 only) in GitHub's place.
    std::string server(const char* real) {
        const char* port = std::getenv("MPU_LAB_UPDATE_PORT");
        return port ? "http://127.0.0.1:" + std::to_string(std::atoi(port)) : real;
    }
    std::atomic<bool> was_asked{ true };
    std::atomic<int> now{ mpu_update::None };
    std::mutex lock;
    std::string said, found_version, found_url, found_sum;
    void say(mpu_update::State s, const std::string& t) {
        { std::lock_guard g(lock); said = t; }
        now = s;
        fprintf(stderr, "[update] %d %s\n", int(s), t.c_str());
    }
    // 1.2.3 or 1.2.3.4 as numbers; false if it isn't one.
    bool number(const std::string& t, int v[4]) {
        const size_t at = t.find_first_of("0123456789");
        v[0] = v[1] = v[2] = v[3] = 0;
        return at != std::string::npos && at <= 1 && sscanf(t.c_str() + at, "%d.%d.%d.%d", &v[0], &v[1], &v[2], &v[3]) >= 2;
    }
    bool newer(const std::string& a, const std::string& b) {
        int x[4], y[4];
        if (!number(a, x) || !number(b, y)) return false;
        for (int i = 0; i < 4; i++) if (x[i] != y[i]) return x[i] > y[i];
        return false;
    }

#ifdef _WIN32
    fs::path program() {
        std::wstring p(32768, L'\0');
        p.resize(GetModuleFileNameW(nullptr, p.data(), DWORD(p.size())));
        return fs::path(p).parent_path();
    }
    // An https address's answer, piece by piece. False if it fails, or `take` says so.
    bool fetch(const std::string& url, const std::function<bool(const char*, size_t, uint64_t all)>& take) {
        const std::wstring w(url.begin(), url.end());
        URL_COMPONENTS u{ sizeof(u) };
        wchar_t host[256] = {}, path[4096] = {};
        u.lpszHostName = host; u.dwHostNameLength = 255;
        u.lpszUrlPath = path; u.dwUrlPathLength = 4095;
        if (!WinHttpCrackUrl(w.c_str(), 0, 0, &u)) return false;
        const bool here = u.nScheme == INTERNET_SCHEME_HTTP && wcscmp(host, L"127.0.0.1") == 0 && std::getenv("MPU_LAB_UPDATE_PORT") != nullptr;
        if (u.nScheme != INTERNET_SCHEME_HTTPS && !here) return false;
        struct Handle { HINTERNET h; ~Handle() { if (h) WinHttpCloseHandle(h); } operator HINTERNET() const { return h; } };
        Handle s{ WinHttpOpen(L"MarioPartyUltimate-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0) };
        if (!s) return false;
        WinHttpSetTimeouts(s, 10000, 10000, 20000, 30000);
        Handle c{ WinHttpConnect(s, host, u.nPort, 0) };
        if (!c) return false;
        Handle r{ WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, here ? 0 : WINHTTP_FLAG_SECURE) };
        if (!r || !WinHttpSendRequest(r, L"Accept: application/vnd.github+json, application/octet-stream\r\n", DWORD(-1), nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(r, nullptr)) return false;
        DWORD code = 0, size = sizeof(code);
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &size, nullptr);
        if (code != 200) { fprintf(stderr, "[update] answer %lu\n", code); return false; }
        wchar_t length[32] = {};
        size = sizeof(length);
        uint64_t all = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, length, &size, nullptr) ? _wcstoui64(length, nullptr, 10) : 0, got = 0;
        std::vector<char> b(1 << 16);
        for (;;) {
            DWORD n = 0;
            if (!WinHttpReadData(r, b.data(), DWORD(b.size()), &n)) return false;
            if (n == 0) break;
            got += n;
            if (!take(b.data(), n, all)) return false;
        }
        return all == 0 || got == all;
    }
    struct Sha256 {
        BCRYPT_ALG_HANDLE a = nullptr;
        BCRYPT_HASH_HANDLE h = nullptr;
        Sha256() { if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0); }
        ~Sha256() { if (h) BCryptDestroyHash(h); if (a) BCryptCloseAlgorithmProvider(a, 0); }
        void add(const char* p, size_t n) { if (h) BCryptHashData(h, PUCHAR(p), ULONG(n), 0); }
        std::string text() {
            unsigned char v[32];
            if (!h || BCryptFinishHash(h, v, 32, 0) != 0) return {};
            std::string t;
            char x[3];
            for (unsigned char c : v) { snprintf(x, 3, "%02x", c); t += x; }
            return t;
        }
    };
    bool unpack(const fs::path& zip, const fs::path& to) {
        wchar_t sys[MAX_PATH] = {};
        GetSystemDirectoryW(sys, MAX_PATH);
        const fs::path tar = fs::path(sys) / "tar.exe";
        std::wstring line = L"\"" + tar.wstring() + L"\" -xf \"" + zip.wstring() + L"\" -C \"" + to.wstring() + L"\"";
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(tar.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
        DWORD code = 1;
        WaitForSingleObject(pi.hProcess, 300000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return code == 0;
    }
    constexpr const char* kProgram = "MarioPartyUltimate.exe";
    constexpr const char* kPacked = "release.zip";
    bool ours(const std::string& name) { // a release's file for this system
        return name.size() > 4 && name.substr(name.size() - 4) == ".zip" && name.find("Linux") == std::string::npos && name.find("macOS") == std::string::npos;
    }
#else
    using mpu_linux::Sha256;
    fs::path program() { return mpu_linux::program.parent_path(); }
    bool fetch(const std::string& url, const std::function<bool(const char*, size_t, uint64_t all)>& take) {
        uint64_t got = 0, whole = 0;
        const long code = mpu_linux::fetch(url, "MarioPartyUltimate-Updater", nullptr, std::getenv("MPU_LAB_UPDATE_PORT") != nullptr, 30,
            [&](const char* p, size_t n, uint64_t all) { got += n; whole = all; return take(p, n, all); });
        if (code != 200) fprintf(stderr, "[update] answer %ld\n", code);
        return code == 200 && (whole == 0 || got == whole);
    }
    bool unpack(const fs::path& packed, const fs::path& to) {
        return mpu_linux::run({ "tar", "-xzf", packed.string(), "-C", to.string(), "--no-same-owner" }, 300) == 0;
    }
    constexpr const char* kProgram = "MarioPartyUltimate";
    constexpr const char* kPacked = "release.tar.gz";
    bool ours(const std::string& name) {
        return name.size() > 7 && name.substr(name.size() - 7) == ".tar.gz" && name.find("Linux") != std::string::npos;
    }
#endif
    // The player's own, wherever in the folder: never replaced.
    bool theirs(const fs::path& rel) {
        const std::string top = rel.begin()->string(), name = rel.filename().string(), ext = rel.extension().string();
        if (top == "saves" || top == "mods" || top == "mod_config" || top == "update" || name == "portable.txt" || name == "ultimate_menu.txt" || name == "ultimate_records.txt") return true;
        if (ext == ".z64" || ext == ".n64" || ext == ".v64") return true;
        return ext == ".json" && (rel.begin() == --rel.end() || std::distance(rel.begin(), rel.end()) == 2) && top != "assets";
    }
    void work_get() {
        std::string url, sum, version;
        { std::lock_guard g(lock); url = found_url; sum = found_sum; version = found_version; }
        const fs::path here = program(), work = here / "update";
        std::error_code ec;
        fs::remove_all(work, ec);
        if (!fs::create_directories(work / "new", ec)) return say(mpu_update::Failed, "Couldn't write in the game's folder.");
        const fs::path zip = work / kPacked;
        {
            std::ofstream out(zip, std::ios::binary);
            Sha256 hash;
            uint64_t got = 0;
            int told = -1;
            const bool ok = fetch(url, [&](const char* p, size_t n, uint64_t all) {
                out.write(p, n);
                hash.add(p, n);
                got += n;
                const int part = all ? int(got * 100 / all) : 0;
                if (part != told) { told = part; std::lock_guard g(lock); said = "Downloading " + version + ": " + std::to_string(part) + "%"; }
                return bool(out);
            });
            out.close();
            if (!ok || !out) { fs::remove_all(work, ec); return say(mpu_update::Failed, "The download didn't finish. Try again later."); }
            if (hash.text() != sum) { fs::remove_all(work, ec); return say(mpu_update::Failed, "The download was damaged. Nothing was changed."); }
        }
        { std::lock_guard g(lock); said = "Putting " + version + " in place..."; }
        if (!unpack(zip, work / "new")) { fs::remove_all(work, ec); return say(mpu_update::Failed, "The download couldn't be unpacked. Nothing was changed."); }
        const std::string exe = kProgram;
        fs::path from = work / "new";
        if (!fs::exists(from / exe, ec)) for (const auto& d : fs::directory_iterator(work / "new", ec)) if (d.is_directory() && fs::exists(d.path() / exe, ec)) from = d.path();
        if (!fs::exists(from / exe, ec)) { fs::remove_all(work, ec); return say(mpu_update::Failed, "The download isn't this game. Nothing was changed."); }
        std::vector<fs::path> files;
        for (const auto& f : fs::recursive_directory_iterator(from, ec)) {
            if (!f.is_regular_file() || f.is_symlink()) continue;
            const fs::path rel = f.path().lexically_relative(from);
            if (!theirs(rel)) files.push_back(rel);
        }
        // (The program itself last: if the PC goes off half-way there is still one to start.)
        std::stable_partition(files.begin(), files.end(), [&](const fs::path& f) { return f != fs::path(exe); });
        const fs::path old = work / "old";
        std::vector<std::pair<fs::path, bool>> done; // (and whether there was one before)
        bool ok = true, stuck = false;
        for (const fs::path& rel : files) {
            fs::create_directories((old / rel).parent_path(), ec);
            fs::create_directories((here / rel).parent_path(), ec);
            const bool was = fs::exists(here / rel, ec);
            if (was) { fs::rename(here / rel, old / rel, ec); if (ec) { ok = false; break; } }
            fs::rename(from / rel, here / rel, ec);
            if (ec) { std::error_code e2; if (was) { fs::rename(old / rel, here / rel, e2); stuck = bool(e2); } ok = false; break; }
            done.push_back({ rel, was });
        }
        if (!ok) {
            bool back = !stuck;
            for (auto it = done.rbegin(); it != done.rend(); ++it) {
                fs::remove(here / it->first, ec);
                if (it->second) { fs::rename(old / it->first, here / it->first, ec); back = back && !ec; }
            }
            if (!back) { // (never seen: what couldn't go back is kept, clean() deletes only "old")
                fs::rename(old, work / "kept", ec);
                return say(mpu_update::Failed, "The update went wrong. Please download the game again.");
            }
            fs::remove_all(work, ec);
            return say(mpu_update::Failed, "The game's files couldn't be replaced. Nothing was changed.");
        }
        say(mpu_update::Ready, version + " is in place. Restart to play it.");
    }
    void work_check() {
        std::string body;
        if (!fetch(server("https://api.github.com") + "/repos/" + repo() + "/releases/latest", [&](const char* p, size_t n, uint64_t) { body.append(p, n); return body.size() < (8u << 20); })) {
            if (!was_asked) return say(mpu_update::None, ""); // (offline, say: only the button's own question gets an answer)
            return say(mpu_update::Failed, "Couldn't look for updates.");
        }
        const auto j = nlohmann::json::parse(body, nullptr, false);
        if (!j.is_object()) return say(mpu_update::Failed, "Couldn't look for updates.");
        const std::string tag = j.value("tag_name", std::string());
        if (!newer(tag, build_string)) return say(mpu_update::Latest, "You have the latest version.");
#ifdef __ANDROID__
        return say(mpu_update::Failed, "Version " + tag + " is out: github.com/" + repo() + "/releases"); // (an app is installed by the phone)
#endif
        std::string url, sum;
        if (j.contains("assets") && j["assets"].is_array()) for (const auto& a : j["assets"]) {
            const std::string name = a.value("name", std::string());
            if (!ours(name)) continue;
            if (!a.contains("digest") || !a["digest"].is_string()) continue;
            const std::string digest = a["digest"];
            if (digest.rfind("sha256:", 0) != 0 || digest.size() != 71) continue;
            if (!url.empty() && name.find("Windows") == std::string::npos) continue;
            url = a.value("browser_download_url", std::string());
            sum = digest.substr(7);
        }
        if (url.rfind(server("https://github.com") + "/" + repo() + "/", 0) != 0) return say(mpu_update::Failed, "Version " + tag + " is out, but has no download for this PC yet.");
        { std::lock_guard g(lock); found_url = url; found_sum = sum; found_version = tag; }
        say(mpu_update::Found, "Version " + tag + " is out. You have v" + build_string + ".");
    }
}

namespace mpu_update {
    State state() { return State(now.load()); }
    std::string text() { std::lock_guard g(lock); return said; }
    std::string page() { return "github.com/" + repo() + "/releases"; }
    bool can() { return !repo().empty(); }
    void check(bool asked) {
        was_asked = asked;
        if (!can() || now == Checking || now == Getting || now == Ready) return;
        say(Checking, "Looking for updates...");
        std::thread(work_check).detach();
    }
    void get() {
        int was = Found;
        if (!now.compare_exchange_strong(was, Getting)) return;
        say(Getting, "Downloading...");
        std::thread(work_get).detach();
    }
    void clean() { // (what the last program was, no longer running)
        std::error_code ec;
        const fs::path work = program() / "update";
        if (fs::exists(work / "old", ec)) std::thread([work] {
            std::error_code e;
            for (int i = 0; i < 20 && fs::exists(work, e); i++) { fs::remove_all(work, e); std::this_thread::sleep_for(std::chrono::seconds(1)); }
        }).detach();
    }
}
