// Mario Party Ultimate: plays a minigame of Mario Party 2 or Mario Party on that game's own engine.
//
// Those minigames' code is the other recomps' (most of it isn't decompiled, so it can't be built against Mario Party
// 3's engine). The engine is that game's recomp built as a helper (engines/mp2 and engines/mp1, patches/ultimate_helper.c
// there): beside this program in mp2\ or mp1\ (its own portable folder: settings, saves, assets), started with --ultimate-helper <handoff dir>.
// mpu_foreign_minigame writes <dir>/request.txt, waits for <dir>/result.txt and gives the coins back. The game's thread
// waits in it, so the game stands still meanwhile.
//
// The player sees one window, this program's, throughout: the helper's has no frame and no taskbar button, belongs to
// this one (its owner) and lies exactly over its picture, moved and sized with it, shown only while its game plays.
// Both helpers start as the title first shows (mpu_helpers_start), hidden, so that a scene comes at once, and close with
// this program (a job object).

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <memory>
#include <vector>
#include <algorithm>

#include "ultimate_online.h"
#include "../../lib/mario-party-engine/src/netplay/engine_native.h"
#include "recomp.h"
#include "librecomp/helpers.hpp"
#include "librecomp/game.hpp"
#include "recompui/renderer.h"
#include "librecomp/config.hpp"
#include "recompui/config.h"
#include "recompinput/recompinput.h"
#include "recompinput/players.h"

#include "ultimate_linux.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <SDL.h>
#include <SDL_syswm.h>
extern SDL_Window* window;
#endif

namespace fs = std::filesystem;

std::string mpu_rom_path(int game); // ultimate_roms.cpp
std::string mpu_mp3_rom_file;      // main.cpp: the MP3 ROM the runtime keeps, for the helpers' Daisy and Waluigi
void mpu_request_reset();            // ultimate_ui.cpp: back to the title
extern bool mpu_offscreen;          // main.cpp's --offscreen

namespace {
    long long next_request_id() {
        return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    fs::path program_dir() {
#ifdef _WIN32
        wchar_t buf[MAX_PATH];
        GetModuleFileNameW(nullptr, buf, MAX_PATH);
        return fs::path(buf).parent_path();
#else
        return mpu_linux::program.parent_path();
#endif
    }

#ifdef _WIN32
    HWND main_hwnd() {
        SDL_SysWMinfo info;
        SDL_VERSION(&info.version);
        if (window != nullptr && SDL_GetWindowWMInfo(window, &info)) {
            return info.info.win.window;
        }
        return nullptr;
    }

    // While a helper plays: its window over this one's picture, and this one's title bar as if it had the focus.
    std::atomic<HWND> layer{ nullptr };
    std::atomic<bool> layer_moving{ false }; // this window is being dragged or sized
    std::atomic<bool> layer_close{ false };  // the player closed this window
    WNDPROC main_proc = nullptr;

    void layer_place(HWND me, HWND l, UINT flags) {
        RECT rc{};
        POINT at{ 0, 0 };
        GetClientRect(me, &rc);
        ClientToScreen(me, &at);
        if (rc.right <= 0 || rc.bottom <= 0) return; // minimized: it hides with its owner
        SetWindowPos(l, nullptr, at.x, at.y, rc.right, rc.bottom, SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS | flags);
    }

    LRESULT CALLBACK main_layered(HWND me, UINT msg, WPARAM w, LPARAM l) {
        if (const HWND over = layer.load(); over != nullptr) {
            switch (msg) {
                case WM_NCACTIVATE:
                    if (GetForegroundWindow() == over) w = TRUE;
                    break;
                case WM_ENTERSIZEMOVE: layer_moving = true; break;
                case WM_EXITSIZEMOVE: layer_moving = false; break;
                case WM_WINDOWPOSCHANGED: {
                    const LRESULT r = CallWindowProcW(main_proc, me, msg, w, l);
                    layer_place(me, over, 0);
                    if (std::getenv("MPU_TEST_RESIZE")) {
                        RECT rc{};
                        GetClientRect(me, &rc);
                        fprintf(stderr, "[ultimate] pos changed: %ld x %ld, error %lu\n", rc.right, rc.bottom, GetLastError());
                    }
                    return r;
                }
                case WM_CLOSE:
                    layer_close = true; // (asked in the menu: mpu_foreign_minigame)
                    return 0;
            }
        }
        return CallWindowProcW(main_proc, me, msg, w, l);
    }

    // A game's helper, kept (hidden between minigames) until this program closes:
    // a job object closes it with this program, however that ends. helpers[1] MP1's, helpers[2] MP2's.
    struct Helper {
        PROCESS_INFORMATION pi{};
        HWND window = nullptr;
    };
    Helper helpers[3];
    HANDLE helper_job = nullptr;

    bool helper_alive(const Helper& h) {
        return h.pi.hProcess != nullptr && WaitForSingleObject(h.pi.hProcess, 0) == WAIT_TIMEOUT;
    }

    void close_helper(Helper& h) {
        if (h.pi.hProcess != nullptr) {
            CloseHandle(h.pi.hThread);
            CloseHandle(h.pi.hProcess);
        }
        h.pi = PROCESS_INFORMATION{};
        h.window = nullptr;
    }

    using Settings = std::vector<std::pair<const wchar_t*, std::wstring>>; // of the helper's environment
    bool start_helper(Helper& h, const char* sub, const fs::path& helper, const fs::path& helper_dir, const fs::path& dir,
                      const std::string& rom, const RECT& rc, const POINT& origin, const Settings& match = {}) {
        close_helper(h);
        std::error_code ec;
        fs::remove(dir / "window.txt", ec);
        std::wstringstream cmd;
        cmd << L"\"" << helper.wstring() << L"\" --boot --embedded --ultimate-helper \"" << dir.wstring()
            << L"\" \"--rom=" << fs::path(rom).wstring() << L"\" --window " << (rc.right - rc.left) << L"x" << (rc.bottom - rc.top);
        // MP3's ROM, which the helpers read Daisy's and Waluigi's models from (engines/mp2 and engines/mp1
        // patches/ultimate_models.c).
        std::error_code exists_ec;
        if (!mpu_mp3_rom_file.empty() && fs::exists(mpu_mp3_rom_file, exists_ec)) {
            cmd << L" \"--ultimate-mp3-rom=" << fs::path(mpu_mp3_rom_file).wstring() << L"\"";
        }
        // MP2's ROM, which MP1's helper makes MP2's costumes from.
        if (const std::string mp2 = mpu_rom_path(2); strcmp(sub, "mp1") == 0 && !mp2.empty()) {
            cmd << L" \"--ultimate-mp2-rom=" << fs::path(mp2).wstring() << L"\"";
        }
        if (mpu_offscreen) {
            cmd << L" --offscreen";
        } else {
            cmd << L" --position " << origin.x << L"," << origin.y;
        }
        std::wstring cmdline = cmd.str();
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        // A test's RT64_FRAME_DUMP: the helper dumps into a folder of its own inside it.
        std::wstring dump_before;
        if (const wchar_t* dump = _wgetenv(L"RT64_FRAME_DUMP")) {
            dump_before = dump;
            fs::path dump_dir = fs::path(dump_before) / (std::string(sub) + (match.empty() ? "" : "m"));
            fs::create_directories(dump_dir, ec);
            SetEnvironmentVariableW(L"RT64_FRAME_DUMP", dump_dir.wstring().c_str());
        }
        for (const wchar_t* k : { L"MPNET_HOST", L"MPNET_JOIN", L"MPNET_RESTART_AT", L"MPNET_REPLAY", L"MPNET_RECORD", L"MPNET_LOG", L"MPNET_LAG" }) {
            SetEnvironmentVariableW(k, nullptr); // a match is this program's: a helper opens no port of its own
        }
        // (A match's helper: its packets go to this program alone, on this PC.)
        std::vector<std::pair<const wchar_t*, std::wstring>> before;
        for (const auto& [k, v] : match) {
            wchar_t old[1024];
            const DWORD n = GetEnvironmentVariableW(k, old, 1024);
            before.push_back({ k, n > 0 && n < 1024 ? std::wstring(old, n) : std::wstring() });
            SetEnvironmentVariableW(k, v.c_str());
        }
        BOOL started = CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr,
            helper_dir.wstring().c_str(), &si, &h.pi);
        for (const auto& [k, v] : before) SetEnvironmentVariableW(k, v.empty() ? nullptr : v.c_str());
        if (!dump_before.empty()) {
            SetEnvironmentVariableW(L"RT64_FRAME_DUMP", dump_before.c_str());
        }
        if (!started) {
            fprintf(stderr, "[ultimate] foreign minigame: couldn't start the helper (%lu)\n", GetLastError());
            h.pi = PROCESS_INFORMATION{};
            return false;
        }
        if (helper_job == nullptr) {
            helper_job = CreateJobObjectW(nullptr, nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(helper_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        }
        AssignProcessToJobObject(helper_job, h.pi.hProcess);
        ResumeThread(h.pi.hThread);
        return true;
    }

    fs::path helper_exe(int game) {
        return program_dir() / (game == 2 ? "mp2" : "mp1") / (game == 2 ? "MarioPartyUltimate_MP2.exe" : "MarioPartyUltimate_MP1.exe");
    }

    // The game's helper running, started if it isn't.
    bool ensure_helper(int game, Helper& h, const char* folder, const Settings& match = {}) {
        if (helper_alive(h)) return true;
        const fs::path exe = helper_exe(game), dir = exe.parent_path() / folder;
        const std::string rom = mpu_rom_path(game);
        std::error_code ec;
        if (rom.empty() || !fs::exists(exe, ec)) return false;
        fs::create_directories(dir, ec);
        RECT rc{ 0, 0, 960, 720 };
        POINT origin{ 0, 0 };
        if (HWND me = main_hwnd(); me != nullptr) {
            GetClientRect(me, &rc);
            if (rc.right <= 0 || rc.bottom <= 0) rc = { 0, 0, 960, 720 };
            ClientToScreen(me, &origin);
        }
        return start_helper(h, game == 2 ? "mp2" : "mp1", exe, exe.parent_path(), dir, rom, rc, origin, match);
    }
    bool ensure_helper(int game) { return ensure_helper(game, helpers[game], "handoff"); }

    // --- a match online: helpers of its own, which play in step with the other players' ---
    // Theirs is a match of its own beside this program's, from their start (engines/*/src/game/ultimate_helper.cpp). A
    // helper has no way out of this PC: it speaks to a socket of this program's on 127.0.0.1, and this program carries
    // its packets to the others' in its own match's connection (Session::tunnel, the game's number before them).
    constexpr const char* kMatchFolder = "handoff_match";
    Helper match_helpers[3];
    struct Tunnel {
        std::atomic<bool> stop{ false };
        std::vector<std::thread> threads;
        bool host = false;
        netplay::UdpSocket ways[3][netplay::MAX_SEATS]; // by game; the host's a guest each, a guest's the first alone
        std::atomic<uint16_t> helper_port[3] = {};      // where the helper is (a guest's: once it has spoken)
        ~Tunnel() {
            stop = true;
            for (auto& t : threads) t.join();
        }
    };
    std::shared_ptr<Tunnel> tunnel;
    constexpr uint32_t kThisPc = 0x7F000001u;
#endif
}

extern int mpu_costumes[8]; // ultimate_roms.cpp

// Both helpers, as the title first shows (ultimate_ui.cpp, on the game's thread as mpu_foreign_minigame is). What an earlier
// run asked for is gone first: a helper plays the request it finds.
#ifdef _WIN32
static std::ofstream engine_sounds[3]; // what mpu_engine_sound writes, by game
#endif
void mpu_helpers_start() {
#ifdef _WIN32
    static bool started = false;
    if (started) return;
    started = true;
    for (int game = 1; game <= 2; game++) {
        std::error_code ec;
        const fs::path dir = helper_exe(game).parent_path() / "handoff";
        fs::remove(dir / "request.txt", ec);
        fs::remove(dir / "result.txt", ec);
        fs::create_directories(dir, ec);
        engine_sounds[game].open(dir / "sounds.txt", std::ios::trunc | std::ios::binary);
        ensure_helper(game);
    }
#endif
}

#ifdef _WIN32
void mpu_match_helpers_stop() {
    if (netplay::Session* s = mp_netplay::session()) s->set_tunnel({});
    tunnel.reset();
    for (Helper& h : match_helpers) {
        if (helper_alive(h)) TerminateProcess(h.pi.hProcess, 0);
        close_helper(h);
    }
}
// As the match's party starts, the same frame everywhere (the game's thread).
void mpu_match_helpers_start() {
    mpu_match_helpers_stop();
    netplay::Session* s = mp_netplay::session();
    if (s == nullptr) return;
    auto t = std::make_shared<Tunnel>();
    t->host = s->seat() == 0;
    std::string ports;
    for (int p = 0; p < 4; p++) {
        const int seat = s->port_seat(p);
        ports += (p ? "," : "") + (seat < 0 ? std::string("-") : std::to_string(seat) + "." + std::to_string(std::max(0, s->port_controller(p))));
    }
    for (int game = 1; game <= 2; game++) {
        if (mpu_rom_path(game).empty()) continue;
        Settings e = { { L"MPU_MATCH", L"1" }, { L"MPNET_LOCAL", L"1" }, { L"MPNET_KEY", std::to_wstring(s->key() ^ (0x9E3779B97F4A7C15ull * game)) },
            { L"MPNET_SEATS", std::to_wstring(s->seats()) }, { L"MPNET_PORTS", std::wstring(ports.begin(), ports.end()) } };
        if (const wchar_t* log = _wgetenv(L"MPNET_LOG")) { // tests
            const fs::path folder = fs::path(log) / (game == 1 ? "mp1" : "mp2");
            std::error_code ec;
            fs::create_directories(folder, ec);
            e.push_back({ L"MPNET_LOG", folder.wstring() });
        }
        if (t->host) {
            netplay::UdpSocket free_one; // a port nobody has
            if (!free_one.open(0, true)) continue;
            t->helper_port[game] = free_one.local_addr().port;
            free_one.close();
            for (int k = 1; k < s->seats(); k++) t->ways[game][k].open(0, true);
            e.push_back({ L"MPNET_HOST", std::to_wstring(t->helper_port[game].load()) });
        } else {
            if (!t->ways[game][0].open(0, true)) continue;
            e.push_back({ L"MPNET_JOIN", L"127.0.0.1:" + std::to_wstring(t->ways[game][0].local_addr().port) });
            e.push_back({ L"MPNET_SEAT", std::to_wstring(s->seat()) });
        }
        const fs::path dir = helper_exe(game).parent_path() / kMatchFolder;
        std::error_code ec;
        for (const char* f : { "request.txt", "result.txt", "menu.txt", "started.txt", "sounds.txt" }) fs::remove(dir / f, ec);
        ensure_helper(game, match_helpers[game], kMatchFolder, e);
        for (int k = 0; k < netplay::MAX_SEATS; k++) {
            if (!t->ways[game][k].is_open()) continue;
            Tunnel* raw = t.get(); // (its threads end before it does)
            t->threads.emplace_back([raw, s, game, k] {
                uint8_t b[2048];
                b[0] = (uint8_t)game;
                while (!raw->stop) {
                    netplay::Addr from;
                    const int n = raw->ways[game][k].recv_from(b + 1, sizeof(b) - 1, from, 50);
                    if (n <= 0 || from.ip != kThisPc) continue;
                    if (raw->host) { if (from.port != raw->helper_port[game]) continue; }
                    else raw->helper_port[game] = from.port;
                    s->tunnel(raw->host ? k : 0, b, (size_t)n + 1);
                }
            });
        }
    }
    tunnel = t;
    s->set_tunnel([t](int seat, const uint8_t* p, size_t n) {
        if (n < 2 || p[0] < 1 || p[0] > 2) return;
        netplay::UdpSocket& way = t->ways[p[0]][t->host ? seat : 0];
        const uint16_t to = t->helper_port[p[0]];
        if (way.is_open() && to != 0) way.send_to(netplay::Addr{ kThisPc, to }, p + 1, n - 1);
    });
    fprintf(stderr, "[ultimate-online] the match's helpers start (seat %d of %d, places %s)\n", s->seat(), s->seats(), ports.c_str());
}
#else
void mpu_match_helpers_stop() {}
void mpu_match_helpers_start() {}
#endif

// s32 mpu_engine_sound(s32 game | kind << 8, s32 a, s32 b, s32 c): a sound of MP1's or MP2's board, played by its own program, which
// waits hidden for the next minigame (the kinds: engines/*/src/game/ultimate_helper.cpp mpu_sound_poll). 0: it isn't there.
extern "C" void mpu_engine_sound(uint8_t* rdram, recomp_context* ctx) {
    const int what = _arg<0, s32>(rdram, ctx), game = what & 0xFF;
    int done = 0;
#ifdef _WIN32
    if ((game == 1 || game == 2) && engine_sounds[game].is_open() && helper_alive(helpers[game])) {
        const long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        engine_sounds[game] << now << ' ' << (what >> 8) << ' ' << _arg<1, s32>(rdram, ctx) << ' ' << _arg<2, s32>(rdram, ctx) << ' ' << _arg<3, s32>(rdram, ctx) << '\n' << std::flush;
        done = 1;
    }
#endif
    _return<s32>(ctx, done);
}

// s32 mpu_foreign_minigame(s32 game, s32* request, s32* result): request is 26 words (minigame id, then character,
// cpu, difficulty and group for each of the four players); result gets 9 (minigame id, coins x4, bonus x4).
// Returns 1 when the minigame was played, 0 if the helper or its game's ROM is missing or it closed without a result.
bool mpu_menu_shown(); // ultimate_places.inl
void mpu_menu_open(bool exit);
void mpu_menu_close();
bool mpu_reset_asked(); // ultimate_ui.cpp
// This program's settings for a helper (engines/shared/mpu_menu_link.inl, mpu_settings_in): a line each.
static void settings_out(const fs::path& dir) {
    namespace c = recompui::config;
    std::error_code ec;
    {
        std::ofstream out(dir / "settings.tmp", std::ios::trunc | std::ios::binary);
        for (const std::string& id : { c::sound::id, c::general::id, c::graphics::id }) {
            recomp::config::Config& of = c::get_config(id);
            for (const auto& o : of.get_config_schema().options) {
                if (o.id == c::graphics::options::wm_option) continue; // (its window is this one's)
                const auto v = of.get_option_value(o.id);
                double n = 0;
                if (std::holds_alternative<double>(v)) n = std::get<double>(v);
                else if (std::holds_alternative<bool>(v)) n = std::get<bool>(v);
                else if (std::holds_alternative<uint32_t>(v)) n = std::get<uint32_t>(v);
                else continue;
                out << id << '\t' << (o.name == "2D Backgrounds" ? "2d" : o.id) << '\t' << n << '\n';
            }
        }
        const std::u8string controls = (recomp::get_config_path() / (c::controls::id + ".json")).u8string();
        if (fs::exists(recomp::get_config_path() / (c::controls::id + ".json"), ec)) out << "controls\t" << std::string(controls.begin(), controls.end()) << '\n';
        namespace p = recompinput::players;
        for (int i = 0; i < 4 && p::get_player_is_assigned(i); i++) {
            const char* path = p::get_player(i).controller != nullptr ? SDL_GameControllerPath(p::get_player(i).controller) : nullptr;
            out << "player\t" << (path != nullptr ? path : "keyboard") << '\n';
        }
    }
    fs::rename(dir / "settings.tmp", dir / "settings.txt", ec);
}

extern "C" void mpu_foreign_minigame(uint8_t* rdram, recomp_context* ctx) {
    s32 game = _arg<0, s32>(rdram, ctx);
    gpr req = (gpr)(int32_t)ctx->r5;
    gpr res = (gpr)(int32_t)ctx->r6;
    _return<s32>(ctx, 0);

    if (game != 1 && game != 2) {
        fprintf(stderr, "[ultimate] foreign minigame: game %d has no helper\n", game);
        return;
    }
    // A board's event (1400 + board, patches/ultimate_boards.c foreign_event): more words each way.
    // Its ending (1200 + board): as many, with what the bonus stars go by.
    const bool event = (int32_t)MEM_W(0, req) >= 1400;
    const int request_words = (int32_t)MEM_W(0, req) >= 1200 ? 26 + 24 : 26;
    const int result_words = event ? 9 + 29 : 9;
    std::string rom = mpu_rom_path(game);
#ifdef _WIN32
    fs::path helper = helper_exe(game);
#else
    fs::path helper; // (the minigames play in this program: Linux has no helpers for them)
#endif
    if (rom.empty() || !fs::exists(helper)) {
        fprintf(stderr, "[ultimate] foreign minigame: no %s or no MP%d ROM\n", helper.string().c_str(), game);
        return;
    }
    const bool match = mpu_online(); // (the match's own helper, in step with the others')
#ifdef _WIN32
    fs::path dir = helper.parent_path() / (match ? kMatchFolder : "handoff");
#else
    fs::path dir = helper.parent_path() / "handoff";
#endif
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::remove(dir / "result.txt", ec);
    fs::remove(dir / "menu_open.txt", ec);
    fs::remove(dir / "menu_done.txt", ec);
    settings_out(dir);

    long long id = next_request_id();
    {
        // MP2's costumes, by character: the helper reads them with the request.
        std::ofstream worn(dir / "costumes.txt", std::ios::trunc);
        for (int c : mpu_costumes) worn << c << ' ';
        worn << "\n";
    }
    {
        // The controller each player holds (GwPlayer, 0x38 bytes a player, its pad at 2): in the turn order, as the players.
        std::ofstream pads(dir / "pads.txt", std::ios::trunc);
        for (int i = 0; i < 4; i++) {
            const int pad = (int)(uint8_t)MEM_BU(i * 0x38 + 2, (gpr)(int32_t)0x800D1108);
            pads << (match ? mpu_online_port(pad) : pad) << ' ';
        }
        pads << "\n";
    }
    {
        std::ofstream out(dir / "request.tmp", std::ios::trunc);
        out << id;
        static const char* const asked = std::getenv("MPU_LAB_REQUEST"); // tests: these words instead (a board's ending, to compare with)
        if (asked != nullptr) out << ' ' << asked;
        else for (int i = 0; i < request_words; i++) {
            out << ' ' << (int32_t)MEM_W(i * 4, req);
        }
        out << "\n";
    }
    fs::rename(dir / "request.tmp", dir / "request.txt", ec);

    std::string line;
#ifdef _WIN32
    Helper& h = match ? match_helpers[game] : helpers[game];
    if (match ? !helper_alive(h) : !ensure_helper(game)) {
        if (match) mpu_online_lost("The connection was lost in a minigame.");
        return;
    }
    fprintf(stderr, "[ultimate] foreign minigame: MP%d %d, helper pid %lu\n", game, (int32_t)MEM_W(0, req), h.pi.dwProcessId);
    HWND me = main_hwnd();
    if (me != nullptr && main_proc == nullptr) {
        main_proc = (WNDPROC)GetWindowLongPtrW(me, GWLP_WNDPROC);
        SetWindowLongPtrW(me, GWLP_WNDPROC, (LONG_PTR)main_layered);
    }
    layer_close = false;
    layer_moving = false;
    bool shown = false, menu = false; // menu: this program's, in place of the helper's window
    std::chrono::steady_clock::time_point menu_at;
    while (true) {
        if (shown && !menu && (layer_close || fs::exists(dir / "menu_open.txt", ec))) {
            const bool exit = layer_close.exchange(false);
            fs::remove(dir / "menu_open.txt", ec);
            fprintf(stderr, "[ultimate] the menu, over the minigame\n");
            menu = true;
            menu_at = std::chrono::steady_clock::now();
            recompui::renderer::set_present_always(true);
            mpu_menu_open(exit);
            Sleep(100); // (drawn, before the minigame's window goes)
            layer = nullptr;
            const bool front = GetForegroundWindow() == h.window;
            if (front) SetForegroundWindow(me);
            ShowWindowAsync(h.window, SW_HIDE);
        }
        // Sized otherwise than this one all the same (a move sent while its thread was busy is lost): placed again.
        if (static auto placed = std::chrono::steady_clock::now(); shown && !menu && me != nullptr && std::chrono::steady_clock::now() - placed > std::chrono::milliseconds(200)) {
            placed = std::chrono::steady_clock::now();
            RECT a{}, b{};
            GetClientRect(me, &a);
            MapWindowPoints(me, nullptr, (POINT*)&a, 2);
            GetWindowRect(h.window, &b);
            if (!EqualRect(&a, &b)) layer_place(me, h.window, 0);
            if (std::getenv("MPU_TEST_RESIZE")) {
                fprintf(stderr, "[ultimate] ours %ld,%ld,%ld,%ld its %ld,%ld,%ld,%ld\n", a.left, a.top, a.right, a.bottom, b.left, b.top, b.right, b.bottom);
            }
        }
        if (static const char* const size = std::getenv("MPU_TEST_RESIZE"); size && shown && !menu) { // tests: "seconds,w,h", sized then
            static int at = 0, w = 0, hh = 0, n = sscanf(size, "%d,%d,%d", &at, &w, &hh);
            static const auto from = std::chrono::steady_clock::now();
            if (n == 3 && std::chrono::steady_clock::now() - from > std::chrono::seconds(at)) {
                n = 0;
                SetWindowPos(me, nullptr, 0, 0, w, hh, SWP_NOZORDER | SWP_NOACTIVATE);
                Sleep(500);
                RECT a{}, b{};
                GetClientRect(me, &a);
                GetClientRect(h.window, &b);
                fprintf(stderr, "[ultimate] sized: ours %ld x %ld, its %ld x %ld\n", a.right, a.bottom, b.right, b.bottom);
            }
        }
        if (menu) {
            static const char* const test = std::getenv("MPU_TEST_MENU_CLOSE"); // tests: closed after that many seconds
            if (test && std::chrono::steady_clock::now() - menu_at > std::chrono::seconds(std::abs(std::atoi(test)))) std::atoi(test) < 0 ? mpu_request_reset() : mpu_menu_close(); // (below 0: Main Menu)
            if (mpu_reset_asked()) { // Main Menu: the helper ends where it stands
                std::ofstream(dir / "menu.txt", std::ios::trunc) << id << "\n";
                TerminateProcess(h.pi.hProcess, 0); // (it stands still for the menu)
                WaitForSingleObject(h.pi.hProcess, 3000);
                close_helper(h);
                line.clear();
                break;
            }
            if (!mpu_menu_shown()) {
                fprintf(stderr, "[ultimate] the menu closed\n");
                menu = false;
                recompui::renderer::set_present_always(false);
                settings_out(dir);
                std::ofstream(dir / "menu_done.txt", std::ios::trunc) << id << "\n";
                layer = h.window;
                layer_place(me, h.window, SWP_SHOWWINDOW);
                if (GetForegroundWindow() == me) SetForegroundWindow(h.window);
            }
        }
        if (h.window == nullptr) {
            unsigned long long handle = 0;
            if (std::ifstream f(dir / "window.txt"); f >> handle) h.window = (HWND)(uintptr_t)handle;
            if (h.window != nullptr && me != nullptr) SetWindowLongPtrW(h.window, GWLP_HWNDPARENT, (LONG_PTR)me);
        }
        if (!shown && me != nullptr && h.window != nullptr) {
            long long started = 0;
            if (std::ifstream f(dir / "started.txt"); f >> started && started == id) {
                layer = h.window;
                layer_place(me, h.window, SWP_SHOWWINDOW);
                shown = true;
                if (GetForegroundWindow() == me) SetForegroundWindow(h.window);
                Sleep(100);
                RECT in{}, out{};
                GetClientRect(me, &in);
                MapWindowPoints(me, nullptr, (POINT*)&in, 2);
                GetWindowRect(h.window, &out);
                fprintf(stderr, "[ultimate] its window over ours: %ld,%ld,%ld,%ld on %ld,%ld,%ld,%ld, owned %d, shown %d, ours shown %d\n", out.left,
                    out.top, out.right, out.bottom, in.left, in.top, in.right, in.bottom, GetWindow(h.window, GW_OWNER) == me,
                    IsWindowVisible(h.window), IsWindowVisible(me));
            }
        } else if (shown && !menu && !layer_moving && GetForegroundWindow() == me && (GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
            SetForegroundWindow(h.window); // back from another program, or its title bar clicked: the keys are the helper's
        }
        std::ifstream in(dir / "result.txt");
        if (in && std::getline(in, line) && !line.empty()) {
            break;
        }
        if (WaitForSingleObject(h.pi.hProcess, shown ? 30 : 10) == WAIT_OBJECT_0) {
            std::ifstream again(dir / "result.txt");
            if (!(again && std::getline(again, line))) {
                line.clear();
            }
            close_helper(h);
            break;
        }
    }
    recompui::renderer::set_present_always(false);
    if (menu) mpu_menu_close(); // (a match's, which went on meanwhile)
    // The helper waits for the next minigame, hidden.
    if (shown) {
        layer = nullptr;
        const bool front = h.window == nullptr || GetForegroundWindow() == h.window;
        if (front) SetForegroundWindow(me);
        if (h.window != nullptr) ShowWindowAsync(h.window, SW_HIDE);
    }
#endif

    // The escape menu's Main Menu there: nothing was won, and the title comes with the next frame.
    if (long long menu_id = 0; line.empty() && std::ifstream(dir / "menu.txt") >> menu_id && menu_id == id) {
        fprintf(stderr, "[ultimate] foreign minigame: left for the main menu\n");
        if (match) mpu_online_lost("A player left the match.");
        mpu_request_reset();
        for (const char* f : { "request.txt", "started.txt", "result.txt", "window.txt" }) fs::remove(dir / f, ec); // (the next helper would play it again)
#ifdef _WIN32
        if (!match) ensure_helper(game);
#endif
        if (event) return;
        for (int i = 0; i < result_words; i++) MEM_W(i * 4, res) = i == 0 ? (int32_t)MEM_W(0, req) : 0;
        _return<s32>(ctx, 1);
        return;
    }

    std::istringstream parse(line);
    long long got_id = 0;
    int v[9 + 29];
    if (!(parse >> got_id) || got_id != id) {
        fprintf(stderr, "[ultimate] foreign minigame: no result\n");
        if (match) mpu_online_lost("The connection was lost in a minigame.");
        return;
    }
    for (int i = 0; i < result_words; i++) {
        if (!(parse >> v[i])) return;
    }
    for (int i = 0; i < result_words; i++) {
        MEM_W(i * 4, res) = v[i];
    }
    fprintf(stderr, "[ultimate] foreign minigame: result %s\n", line.c_str());
    _return<s32>(ctx, 1);
}

bool mpu_make_mp1_backgrounds(const fs::path& rom, const fs::path& out); // mp1_backgrounds.cpp
// MP1's board backgrounds for ultimate_roms.cpp: <program>/mp1/mp1_backgrounds2.bin, made once by the MP1 helper
// (--ultimate-dump-backgrounds, engines/mp1 patches/ultimate_helper.c), off-screen. Returns the file, empty if it
// isn't there and couldn't be made.
fs::path mpu_mp1_backgrounds(const std::string& rom) {
    fs::path dir = program_dir() / "mp1";
    fs::path out = dir / "mp1_backgrounds2.bin"; // (the first ones, mp1_backgrounds.bin, had the boards only)
    std::error_code ec;
    if (fs::exists(out, ec)) {
        return out;
    }
#ifdef _WIN32
    fs::path helper = dir / "MarioPartyUltimate_MP1.exe";
#else
    fs::path helper = dir / "MarioPartyUltimate_MP1";
#endif
#ifdef __ANDROID__
    fprintf(stderr, "[ultimate] making MP1's board backgrounds (once)\n");
    return !rom.empty() && mpu_make_mp1_backgrounds(rom, out) ? out : fs::path();
#endif
    if (rom.empty() || !fs::exists(helper, ec)) {
        return {};
    }
#ifdef _WIN32
    std::wstringstream cmd;
    cmd << L"\"" << helper.wstring() << L"\" --boot --ultimate-dump-backgrounds \"" << out.wstring() << L"\" \"--rom="
        << fs::path(rom).wstring() << L"\" --offscreen";
    std::wstring cmdline = cmd.str();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    fprintf(stderr, "[ultimate] making MP1's board backgrounds (once)\n");
    if (!CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.wstring().c_str(), &si, &pi)) {
        fprintf(stderr, "[ultimate] couldn't start the MP1 helper (%lu)\n", GetLastError());
        return {};
    }
    if (WaitForSingleObject(pi.hProcess, 120000) != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    fprintf(stderr, "[ultimate] making MP1's board backgrounds (once)\n");
    if (mpu_linux::run({ helper.string(), "--boot", "--ultimate-dump-backgrounds", out.string(), "--rom=" + rom, "--offscreen" }, 120, dir.string()) < 0) // (its own folder: its ROM copy and settings stay there)
        fprintf(stderr, "[ultimate] couldn't start the MP1 helper, or it didn't end\n");
#endif
    return fs::exists(out, ec) ? out : fs::path();
}

// The program's own folder (ultimate_roms.cpp: the sounds beside it).
std::filesystem::path mpu_program_dir() { return program_dir(); }
