// Mario Party 3: Recompiled on RecompFrontend: its launcher (Load ROM, Start Game), settings menus, input and RT64
// render context, with the picture behind the launcher's menu (lib/mario-party-engine's launcher_background.cpp). A ROM
// given as --rom=<path>, by a launcher that keeps the player's copy (recomplauncher.json), is taken as Load ROM takes
// it (the engine's launcher_rom.cpp). The natives the patches call are recomp_api.cpp, the settings config.cpp.

bool mpu_online_rumble(); // ultimate_online.cpp
#include <cstdio>
#include <cstring>
#include <cassert>
#include <vector>
#include <array>
#include <string>
#include <stdexcept>
#include <cinttypes>
#include <filesystem>

#ifndef __EMSCRIPTEN__
#include "nfd.h" // a browser has no native file dialogs; RecompFrontend asks the page instead
#endif

#include "ultramodern/ultra64.h"
#include "ultramodern/ultramodern.hpp"

#define SDL_MAIN_HANDLED
#ifndef _WIN32
#include <unistd.h>
#include "../game/ultimate_linux.h"
#endif
#ifdef _WIN32
#include "SDL.h"
#else
#include "SDL2/SDL.h"
#include "SDL2/SDL_syswm.h"
#undef None
#undef Status
#undef LockMask
#undef ControlMask
#undef Success
#undef Always
#endif

#include "recompui/recompui.h"
#include "recompui/program_config.h"
#include "recompui/renderer.h"
#include "recompui/config.h"
#include "util/file.h"
#ifdef __EMSCRIPTEN__
#include "audio_output.h"
#endif
#include "recompinput/input_events.h"
#include "recompinput/recompinput.h"
#include "recompinput/profiles.h"

#include "marioparty3.h"
#include "librecomp/game.hpp"
#include "librecomp/mods.hpp"
#include "librecomp/helpers.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <timeapi.h>
#include "SDL_syswm.h"
#endif

#include "icon_bytes.h"
#include "launcher_background_bytes.h"
#include "../../lib/mario-party-engine/src/launcher_background.h"
#include "../../lib/mario-party-engine/src/launcher_rom.h"
#include "../../lib/mario-party-engine/src/crash_report.h"
#include "../../lib/mario-party-engine/src/netplay/menu.h"
#include "../game/ultimate_gamecube.h"
#include "../game/ultimate_switch2.h"
#if defined(__linux__)
#include "window_icon_bmp.h"
#endif

extern const std::string version_string; // (ultimate_update.cpp has it too)
const std::string version_string = "1.0.5"; // Ultimate's own: what an online match compares, so this plays with that release
extern const std::string build_string;
#ifdef __ANDROID__
const std::string build_string = "1.0.5.3";
#else
const std::string build_string = "1.0.5.1"; // this fork's: the updater compares it with the newest release's
#endif
static const std::string base_version = "0.2.127"; // of Mario Party 3: Recompiled, which this is built on: mods go by it

template<typename... Ts>
void exit_error(const char* str, Ts ...args) {
    ((void)fprintf(stderr, str, args), ...);
    assert(false);
    ultramodern::error_handling::quick_exit(__FILE__, __LINE__, __FUNCTION__);
}

ultramodern::gfx_callbacks_t::gfx_data_t create_gfx() {
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES, "0x057e/0x2069,0x057e/0x2073"); // ultimate_switch2.cpp reads them

    // Emscripten's SDL2 is built without haptics, and asking for them there fails the whole call, gamepads with it.
#ifdef __EMSCRIPTEN__
    const Uint32 sdl_subsystems = SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK;
#else
    const Uint32 sdl_subsystems = SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC;
#endif
    if (SDL_Init(sdl_subsystems) < 0) {
        exit_error("Failed to initialize SDL2: %s\n", SDL_GetError());
    }

    fprintf(stdout, "SDL Video Driver: %s\n", SDL_GetCurrentVideoDriver());
    return {};
}

// A port has a controller when its player is assigned, or until players are assigned when it is port 1 or a connected
// pad's (RECOMPINPUT_PADS_IN_ORDER: the second pad connected plays port 2, and so on), as a console has a controller
// in each port a pad is plugged into: the game offers players for those ports alone. Each has a Rumble Pak in it, which
// the game starts with osMotorInit and shakes with __osMotorAccess (the runtime's, to that port's pad): with no pak the
// runtime's osMotorInit answers PFS_ERR_NOPACK and the game never rumbles.
ultramodern::input::connected_device_info_t get_connected_device_info(int controller_num) {
    bool unassigned = recompinput::players::get_number_of_assigned_players() == 0;
    if ((unassigned && (controller_num == 0 || (size_t)controller_num < recompinput::get_detected_controller_count())) ||
        recompinput::players::get_player_is_assigned(controller_num)) {
        return ultramodern::input::connected_device_info_t{
            .connected_device = ultramodern::input::Device::Controller,
            .connected_pak = ultramodern::input::Pak::RumblePak,
        };
    }

    return ultramodern::input::connected_device_info_t{
        .connected_device = ultramodern::input::Device::None,
        .connected_pak = ultramodern::input::Pak::None,
    };
}

static bool offscreen_window = false;
bool mpu_offscreen = false; // src/game/ultimate_handoff.cpp starts the helpers off the desktop too

SDL_Window* window;
// --window <w>x<h>: the size the window opens at. Without it, recompui::opening_window_size picks one from the display
// and the graphics settings: the desktop's shape under Aspect Ratio Expand (which widens the picture to the window, so
// a 4:3 window showed a 4:3 picture with Expand on), 4:3 under Original, inside the display's usable area.
static int window_width = 1600;
static int window_height = 1200;
static bool window_size_given = false;

ultramodern::renderer::WindowHandle create_window(ultramodern::gfx_callbacks_t::gfx_data_t) {
    uint32_t flags = SDL_WINDOW_RESIZABLE;

#if defined(__APPLE__)
    flags |= SDL_WINDOW_METAL;
#elif defined(RT64_SDL_WINDOW_VULKAN)
    flags |= SDL_WINDOW_VULKAN;
#endif

    if (!window_size_given) {
        recompui::opening_window_size(window_width, window_height);
    }

    // --offscreen (testing): open the window far off the desktop, so a scripted run never covers anyone's screen.
    int window_pos = offscreen_window ? -20000 : SDL_WINDOWPOS_CENTERED;
    if (offscreen_window) {
        // never take the focus from whoever is using the computer, and stay off the taskbar
        SDL_SetHint("SDL_WINDOW_NO_ACTIVATION_WHEN_SHOWN", "1");
        flags |= SDL_WINDOW_SKIP_TASKBAR;
        flags |= SDL_WINDOW_HIDDEN; // shown below without being activated
    }
    window = SDL_CreateWindow(std::string{ marioparty::program_name }.c_str(), window_pos, window_pos,
        window_width, window_height, flags);
    if (window == nullptr) {
        exit_error("Failed to create window: %s\n", SDL_GetError());
    }

#if defined(__linux__)
    // On Windows SDL gives the window the executable's icon (icons/app.rc). Elsewhere the window has none until it is
    // given one: icons/icon.bmp, built in (CMakeLists.txt; tools/icon.py makes it).
    if (SDL_Surface* icon = SDL_LoadBMP_RW(SDL_RWFromConstMem(window_icon_bmp, (int)window_icon_bmp_size), 1)) {
        SDL_SetWindowIcon(window, icon);
        SDL_FreeSurface(icon);
    }
#endif

    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    SDL_GetWindowWMInfo(window, &wmInfo);
#if defined(_WIN32)
    if (offscreen_window) {
        HWND hw = wmInfo.info.win.window;
        SetWindowLongPtrW(hw, GWL_EXSTYLE, GetWindowLongPtrW(hw, GWL_EXSTYLE) | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
        SetWindowPos(hw, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        ShowWindow(hw, SW_SHOWNOACTIVATE);
    }
#endif

#if defined(_WIN32)
    return ultramodern::renderer::WindowHandle{ wmInfo.info.win.window, GetCurrentThreadId() };
#elif defined(__linux__) || defined(__ANDROID__) || defined(__EMSCRIPTEN__)
    // In a browser the window is the page's canvas, sized by the page.
    return ultramodern::renderer::WindowHandle{ window };
#elif defined(__APPLE__)
    SDL_MetalView view = SDL_Metal_CreateView(window);
    return ultramodern::renderer::WindowHandle{ wmInfo.info.cocoa.window, SDL_Metal_GetLayer(view) };
#else
    static_assert(false && "Unimplemented");
#endif
}

void update_gfx(void*) {
    mpu_gamecube::update();
    mpu_switch2::update();
    recompinput::handle_events();
}

static SDL_AudioCVT audio_convert;
static SDL_AudioDeviceID audio_device = 0;

// Samples come in at the game's rate and go out at the device's, both stereo floats.
static uint32_t sample_rate = 48000;
static uint32_t output_sample_rate = 48000;
constexpr uint32_t input_channels = 2;
static uint32_t output_channels = 2;

// A few frames of each buffer are repeated at the start of the next, so the resampler has context across buffers,
// and the frames they turn into are dropped again.
constexpr uint32_t duplicated_input_frames = 4;
static uint32_t discarded_output_frames;

constexpr uint32_t bytes_per_frame = input_channels * sizeof(float);

// The page plays through N64Recomp-browser's audio output (frontend/audio_output.h), not SDL's queue: Emscripten's
// SDL2 plays from the page's thread, where WebGPU's work runs, and its sound broke up whenever that thread was busy.
// Both take and count whole output frames.
#ifdef __EMSCRIPTEN__
static uint64_t get_queued_audio_bytes() {
    return uint64_t(n64recomp_browser::audio::queued_frames()) * output_channels * sizeof(float);
}

static void queue_audio(const float* samples, uint32_t byte_count) {
    n64recomp_browser::audio::queue(samples, byte_count / (output_channels * sizeof(float)));
}
#else
static uint64_t get_queued_audio_bytes() {
    return SDL_GetQueuedAudioSize(audio_device);
}

static void queue_audio(const float* samples, uint32_t byte_count) {
    SDL_QueueAudio(audio_device, samples, byte_count);
}
#endif

void queue_samples(int16_t* audio_data, size_t sample_count) {
    static std::vector<float> swap_buffer;
    static std::array<float, duplicated_input_frames * input_channels> duplicated_sample_buffer;

    size_t resampled_sample_count = sample_count + duplicated_input_frames * input_channels;
    size_t max_sample_count = std::max(resampled_sample_count, resampled_sample_count * audio_convert.len_mult);
    if (max_sample_count > swap_buffer.size()) {
        swap_buffer.resize(max_sample_count);
    }

    for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
        swap_buffer[i] = duplicated_sample_buffer[i];
    }

    // MPU_TEST_SOUND=<file> (testing, muted): the samples as the game made them.
    static FILE* const test_sound = getenv("MPU_TEST_SOUND") != nullptr ? fopen(getenv("MPU_TEST_SOUND"), "wb") : nullptr;
    // Beside it <file>.times: each lot's time (ms, RT64_FRAME_DUMP's clock) and its count of samples, to lay it under footage.
    static FILE* const test_times = test_sound != nullptr ? fopen((std::string(getenv("MPU_TEST_SOUND")) + ".times").c_str(), "wb") : nullptr;
    if (test_sound != nullptr) fwrite(audio_data, sizeof(int16_t), sample_count, test_sound);
    if (test_times != nullptr) {
        const uint64_t lot[2] = { uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count()), sample_count };
        fwrite(lot, sizeof(lot), 1, test_times);
    }

    // The game's samples are 16-bit, its channels in order; the Sound tab's main volume scales them.
    float cur_main_volume = recompui::config::sound::get_main_volume() / 100.0f;
    for (size_t i = 0; i < sample_count; i += input_channels) {
        swap_buffer[i + 0 + duplicated_input_frames * input_channels] = audio_data[i + 0] * (1.0f / 32768.0f) * cur_main_volume;
        swap_buffer[i + 1 + duplicated_input_frames * input_channels] = audio_data[i + 1] * (1.0f / 32768.0f) * cur_main_volume;
    }

    assert(sample_count > duplicated_input_frames * input_channels);
    for (size_t i = 0; i < duplicated_input_frames * input_channels; i++) {
        duplicated_sample_buffer[i] = swap_buffer[i + sample_count];
    }

    audio_convert.buf = reinterpret_cast<Uint8*>(swap_buffer.data());
    audio_convert.len = (sample_count + duplicated_input_frames * input_channels) * sizeof(swap_buffer[0]);

    if (SDL_ConvertAudio(&audio_convert) < 0) {
        printf("Error using SDL audio converter: %s\n", SDL_GetError());
        throw std::runtime_error("Error using SDL audio converter");
    }

    uint64_t cur_queued_microseconds = get_queued_audio_bytes() / (output_channels * sizeof(float)) * 1000000 / output_sample_rate;
    uint32_t num_bytes_to_queue = audio_convert.len_cvt - output_channels * discarded_output_frames * sizeof(swap_buffer[0]);
    float* samples_to_queue = swap_buffer.data() + output_channels * discarded_output_frames / 2;

    // With more than 100 ms queued (the window was dragged, a slow boot), drop samples to catch up, whole frames only:
    // SDL's queue is a byte stream, so a part of one would put every sample queued after it out of step, read as noise.
    uint32_t skip_factor = cur_queued_microseconds / 100000;
    if (skip_factor != 0) {
        uint32_t skip_ratio = 1 << skip_factor;
        uint32_t output_frame_bytes = output_channels * sizeof(swap_buffer[0]);
        num_bytes_to_queue = num_bytes_to_queue / skip_ratio / output_frame_bytes * output_frame_bytes;
        for (size_t i = 0; i < num_bytes_to_queue / (output_channels * sizeof(swap_buffer[0])); i++) {
            samples_to_queue[2 * i + 0] = samples_to_queue[2 * skip_ratio * i + 0];
            samples_to_queue[2 * i + 1] = samples_to_queue[2 * skip_ratio * i + 1];
        }
    }

    queue_audio(samples_to_queue, num_bytes_to_queue);
}

// What osAiGetLength reads: the frames queued, less a retrace's worth, so that the game makes enough to cover a late
// one.
size_t get_frames_remaining() {
    constexpr float buffer_offset_frames = 1.0f;
    uint64_t buffered_byte_count = get_queued_audio_bytes();
    buffered_byte_count = buffered_byte_count * 2 * sample_rate / output_sample_rate / output_channels;
    uint32_t frames_per_vi = (sample_rate / 60);
    if (buffered_byte_count > (buffer_offset_frames * bytes_per_frame * frames_per_vi)) {
        buffered_byte_count -= (buffer_offset_frames * bytes_per_frame * frames_per_vi);
    }
    else {
        buffered_byte_count = 0;
    }
    return static_cast<uint32_t>(buffered_byte_count / bytes_per_frame);
}

void update_audio_converter() {
    if (SDL_BuildAudioCVT(&audio_convert, AUDIO_F32, input_channels, sample_rate, AUDIO_F32, output_channels, output_sample_rate) < 0) {
        printf("Error creating SDL audio converter: %s\n", SDL_GetError());
        throw std::runtime_error("Error creating SDL audio converter");
    }
    discarded_output_frames = duplicated_input_frames * output_sample_rate / sample_rate;
}

void set_frequency(uint32_t freq) {
    sample_rate = freq;
    update_audio_converter();
}

void reset_audio(uint32_t output_freq) {
#ifdef __EMSCRIPTEN__
    output_freq = n64recomp_browser::audio::open(output_channels);
#else
    SDL_AudioSpec spec_desired{
        .freq = (int)output_freq,
        .format = AUDIO_F32,
        .channels = (Uint8)output_channels,
        .silence = 0,
        .samples = 0x100, // small, for the latency of SDL's own buffering
        .padding = 0,
        .size = 0,
        .callback = nullptr,
        .userdata = nullptr
    };

    audio_device = SDL_OpenAudioDevice(nullptr, false, &spec_desired, nullptr, 0);
    if (audio_device == 0) {
        exit_error("SDL error opening audio device: %s\n", SDL_GetError());
    }
    SDL_PauseAudioDevice(audio_device, 0);
#endif

    output_sample_rate = output_freq;
    update_audio_converter();
}

// The audio microcode, n_aspMain, recompiled by RSPRecomp from n_aspMain.us.toml (tools/recompile.sh). Graphics tasks go to RT64.
extern RspUcodeFunc n_aspMain_run;

RspUcodeFunc* get_rsp_microcode(const OSTask* task) {
    switch (task->t.type) {
    case M_AUDTASK:
        return n_aspMain_run;
    default:
        fprintf(stderr, "Unknown task: %" PRIu32 "\n", task->t.type);
        return nullptr;
    }
}

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx);
gpr get_entrypoint_address();

// Mario Party Ultimate: the other games' ROMs join Mario Party 3's before it runs (src/game/ultimate_roms.cpp).
void mpu_append_roms();
static void ultimate_entrypoint(uint8_t* rdram, recomp_context* ctx) {
    mpu_append_roms();
    recomp_entrypoint(rdram, ctx);
}

std::vector<recomp::GameEntry> supported_games = {
    {
        // XXH3 of Mario Party 3 (USA), SHA-1 6beb80ff822b96bcf85dcdb512e8b2b7969d8259. Its code is stored uncompressed.
        .rom_hash = 0x39f865d6ec68e629ULL,
        .internal_name = "MarioParty3",
        .display_name = "Mario Party 3",
        .game_id = u8"marioparty3.n64.us.1.0",
        .mod_game_id = "marioparty3",
        // 16 Kbit of EEPROM (the decomp's src/eeprom.c).
        .save_type = recomp::SaveType::Eep16k,
        .thumbnail_bytes = std::span<const char>(icon_bytes),
        .is_enabled = true,
        .entrypoint_address = get_entrypoint_address(),
        .entrypoint = ultimate_entrypoint,
    },
};

// The game's threads (the decomp's src/1060.c, src/graphics.c, src/siman.c, the audio's in each overlay that plays its
// own, e.g. ovl_80_shared_board) and libultra's
// managers.
static std::string game_thread_name(const OSThread* t) {
    std::string name = "[Game] ";

    switch (t->id) {
        case 0:
            switch (t->priority) {
                case 150:
                    name += "PIMGR";
                    break;

                case 254:
                    name += "VIMGR";
                    break;

                default:
                    name += std::to_string(t->id);
                    break;
            }
            break;

        case 1:
            name += "IDLE";
            break;

        case 3:
            name += "MAIN";
            break;

        case 0x10:
            name += "GFX";
            break;

        case 0x14:
            name += "SI";
            break;

        case 0x64:
        case 0x65:
            name += "AUDIO";
            break;

        default:
            name += std::to_string(t->id);
            break;
    }

    return name;
}

// --boot (development): start the game on the launcher's first frame, as its Start Game option does, so a run
// needs nobody at the window. Needs the ROM already stored.
static bool autoboot = false;
// --start-page: the start page although the game could start (its Mods, which a running game can't change). --game: the
// runtime starts the game itself (an online match).
static bool start_page = false;
static bool game_given = false;

std::string mpu_rom_wrong(int game); // ultimate_roms.cpp
static bool starts_at_once() {
    static const bool wrong = !mpu_rom_wrong(1).empty() || !mpu_rom_wrong(2).empty();
    if (wrong) return false; // (not till the right one is chosen on the start page)
    static const bool no_rom = std::getenv("MPU_LAB_NOROMS") != nullptr; // tests: a first start
    return autoboot || (!start_page && !game_given && !no_rom && recomp::is_rom_valid(supported_games[0].game_id));
}

// The title screen's Game ROMs page: this program ends and starts again as it was started.
void mpu_restart(bool page) {
#ifdef _WIN32
    std::wstring exe(32768, L'\0');
    exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
    std::wstring line = GetCommandLineW();
    if (page) line += L" --start-page";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        fprintf(stderr, "couldn't start again (error %lu)\n", GetLastError());
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#elif !defined(__EMSCRIPTEN__)
    const std::string exe = mpu_linux::program.string(); // (as it was at the start: an update may have put a new one there)
    if (exe.empty()) return;
    if (fork() == 0) {
        if (page) execl(exe.c_str(), exe.c_str(), "--start-page", nullptr);
        else execl(exe.c_str(), exe.c_str(), nullptr);
        _exit(1);
    }
#endif
    ultramodern::quit();
}

void on_launcher_update(recompui::LauncherMenu*) {
    static bool done = false;
    if (done || !starts_at_once()) {
        return;
    }
    done = true;
    std::u8string game_id = supported_games[0].game_id;
    if (!recomp::is_rom_valid(game_id)) {
        fprintf(stderr, "--boot: no valid stored ROM, staying in the launcher\n");
        return;
    }
    recomp::start_game(game_id, "");
    recompui::hide_all_contexts();
}

// The start menu: add_default_options()'s, with Online under Start Game (lib/mario-party-engine/docs/netplay.md, The
// Online menu), which shows only to a tester who set MPNET_ONLINE=1. A page has no Mods and no Exit, as
// add_default_options() leaves them out there (N64Recomp-browser's patches/RecompFrontend.patch): a page has no mods,
// and a program that ends leaves the page dead.
static void add_start_menu_options(recompui::GameOptionsMenu* menu, const recomp::GameEntry& game) {
    menu->add_start_game_or_load_rom_option();
    mp_netplay_menu::add_option(menu, game.game_id, game.mod_game_id);
    menu->add_setup_controls_option();
    menu->add_settings_option();
#ifndef __EMSCRIPTEN__
    menu->add_mods_option();
    menu->add_exit_option();
#endif
}

void mpu_launcher(recompui::LauncherMenu* menu, const std::u8string& game_id, const std::string& mod_id, bool starting); // ultimate_ui.cpp

void on_launcher_init(recompui::LauncherMenu* menu) {
    const recomp::GameEntry& game = supported_games[0];
    mpu_launcher(menu, game.game_id, game.mod_game_id, starts_at_once() && recomp::is_rom_valid(game.game_id));
}

void enable_texture_pack(recomp::mods::ModContext& context, const recomp::mods::ModHandle& mod) {
    recompui::renderer::enable_texture_pack(context, mod);
}

void disable_texture_pack(recomp::mods::ModContext&, const recomp::mods::ModHandle& mod) {
    recompui::renderer::disable_texture_pack(mod);
}

void reorder_texture_pack(recomp::mods::ModContext&) {
    recompui::renderer::trigger_texture_pack_update();
}

// MPU_TEST_INPUT=<file> (testing): player 1 also holds what the file says, "<buttons hex> <stick x> <stick y>" (N64 bits:
// A 8000, B 4000, Z 2000, Start 1000, D-pad 0800/0400/0200/0100, L 0020, R 0010, C 0008/0004/0002/0001; stick -1..1),
// read at each poll. A scripted run off the desktop has no focus, so SDL gives it no keys.
static bool test_get_input(int player_index, uint16_t* buttons_out, float* x_out, float* y_out) {
    bool ret = recompinput::profiles::get_n64_input(player_index, buttons_out, x_out, y_out);
    static const bool say = getenv("MPU_GC_FAKE") != nullptr || getenv("MPU_SW2_FAKE") != nullptr; // tests: what each port's controller gives the game
    if (say && player_index >= 0 && player_index < 4) {
        static uint16_t was_b[4];
        static int was_x[4], was_y[4];
        const int x = (int)(*x_out * 100), y = (int)(*y_out * 100);
        if (ret && (was_b[player_index] != *buttons_out || was_x[player_index] != x || was_y[player_index] != y)) {
            fprintf(stderr, "[gamecube] port %d gives %04x %d %d\n", player_index + 1, *buttons_out, x, y);
            was_b[player_index] = *buttons_out, was_x[player_index] = x, was_y[player_index] = y;
        }
    }
    static const char* test_file = getenv("MPU_TEST_INPUT");
    if (test_file != nullptr && player_index == 0) {
        if (FILE* f = fopen(test_file, "r")) {
            unsigned int b = 0;
            float x = 0.0f, y = 0.0f;
            if (fscanf(f, "%x %f %f", &b, &x, &y) >= 1) {
                *buttons_out |= (uint16_t)b;
                if (x != 0.0f) *x_out = x;
                if (y != 0.0f) *y_out = y;
            }
            fclose(f);
        }
        ret = true;
    }
    return ret;
}

int main(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--offscreen") == 0) {
            offscreen_window = true;
            mpu_offscreen = true;
        }
        else if (strcmp(argv[i], "--ultimate-menu") == 0) {
            extern int mpu_menu;
            mpu_menu = 1;
        }
        else if (strncmp(argv[i], "--ultimate-lab-", 15) == 0 && i + 1 < argc) {
            // The test lab (ultimate_roms.cpp mpu_lab_get, patches/ultimate_menu.c): --ultimate-lab-minigame
            // <game>:<id>, -chars a,b,c,d, -cpu a,b,c,d, -results <type>, -coins a,b,c,d.
            extern bool mpu_lab_option(const char* name, const char* value);
            if (!mpu_lab_option(argv[i] + 15, argv[i + 1])) {
                fprintf(stderr, "unknown lab option %s\n", argv[i]);
            }
            i++;
        }
        else if (strcmp(argv[i], "--ultimate-skip-menu") == 0) {
            extern int mpu_menu;
            mpu_menu = 2;
        }
        else if (strcmp(argv[i], "--ultimate-board-start") == 0 && i + 1 < argc) {
            extern int mpu_board_start_chain;
            mpu_board_start_chain = atoi(argv[++i]);
        }
        else if (strcmp(argv[i], "--ultimate-board") == 0 && i + 1 < argc) {
            extern int mpu_board_test_id;
            mpu_board_test_id = atoi(argv[++i]);
        }
        else if (strcmp(argv[i], "--ultimate-test-foreign") == 0 && i + 1 < argc) {
            extern int mpu_test_foreign_id;
            mpu_test_foreign_id = atoi(argv[++i]);
        }
        else if (strcmp(argv[i], "--ultimate-selftest") == 0) {
            extern bool mpu_selftest;
            mpu_selftest = true;
        }
        else if (strcmp(argv[i], "--boot") == 0) {
            autoboot = true;
        }
        else if (strcmp(argv[i], "--start-page") == 0) {
            start_page = true;
        }
        else if (strcmp(argv[i], "--game") == 0) {
            game_given = true;
        }
        else if (strcmp(argv[i], "--window") == 0 && i + 1 < argc) {
            sscanf(argv[++i], "%dx%d", &window_width, &window_height);
            window_size_given = true;
        }
    }

    recomp::Version project_version{};
    if (!recomp::Version::from_string(base_version, project_version)) {
        ultramodern::error_handling::message_box(("Invalid version string: " + base_version).c_str());
        return EXIT_FAILURE;
    }

#if (defined(__linux__) || defined(_WIN32)) && !defined(__EMSCRIPTEN__)
    // RecompFrontend finds assets/ (and portable.txt) in the working directory. The program's own folder comes first: a
    // shortcut (Steam's "Start In") may name another one, and with an older version's assets/ in it the menu had buttons
    // without pictures. A dev build, which has no assets/ beside it, keeps the folder it was run from.
    {
        std::error_code ec;
#ifdef _WIN32
        // Windows' longest path, so GetModuleFileNameW never cuts it short; it returns 0 if it fails, and an empty
        // path has no assets/.
        std::wstring exe_path(32768, L'\0');
        exe_path.resize(GetModuleFileNameW(nullptr, exe_path.data(), static_cast<DWORD>(exe_path.size())));
        std::filesystem::path exe_dir = std::filesystem::path(exe_path).parent_path();
#else
        std::filesystem::path exe_dir = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
#endif
        if (!ec && !exe_dir.empty() && std::filesystem::is_directory(exe_dir / "assets", ec)) {
            std::filesystem::current_path(exe_dir, ec);
        }
    }
#endif

#ifdef _WIN32
    timeBeginPeriod(1);
    SetConsoleOutputCP(CP_UTF8);
    // wasapi; directsound has had sample queueing issues. One already set wins, so a test can record the game's sound
    // with SDL's disk driver (SDL_AUDIODRIVER=disk, SDL_DISKAUDIOFILE) instead of playing it.
    SDL_setenv("SDL_AUDIODRIVER", "wasapi", false);
#endif

#ifndef __EMSCRIPTEN__
    NFD_Init();
#endif

    recompui::programconfig::set_program_name(std::string{ marioparty::program_name });
    recompui::programconfig::set_program_id(std::u8string{ marioparty::program_id });

    // From here a crash in a Windows build writes a report and a minidump into the config folder and names them in a
    // box (lib/mario-party-engine/src/crash_report.cpp).
    mp_crash_report::install(recompui::file::get_app_folder_path(), std::string{ marioparty::program_name } + " v" + version_string);
    // The scene words a crash report reads from the game's RAM: omovl, omovlhis (12 entries) and omovlhisidx.
    mp_crash_report::scenes(0x800CE200, 0x800D2010, 0x800A1768, 12);

    SDL_InitSubSystem(SDL_INIT_AUDIO);
    reset_audio(48000);

    std::u8string controller_db_path = (recompui::file::get_program_path() / "recompcontrollerdb.txt").u8string();
    if (SDL_GameControllerAddMappingsFromFile(reinterpret_cast<const char*>(controller_db_path.c_str())) < 0) {
        fprintf(stderr, "Failed to load controller mappings: %s\n", SDL_GetError());
    }
    mpu_gamecube::start();
    mpu_switch2::start();

    recompui::register_primary_font("ChiaroNormal.otf", "Chiaro");
    recompui::register_extra_font("ChiaroBold.otf");
    recompui::register_extra_font("LilitaOne-Regular.ttf"); // Mario Party Ultimate's menus (OFL: LilitaOne-OFL.txt)

    recomp::register_config_path(recompui::file::get_app_folder_path());
    // Mario Party Ultimate: where the runtime keeps the MP3 ROM it was given (Load ROM, or --rom), for the MP2 helper,
    // which reads Daisy's and Waluigi's models from it (src/game/ultimate_handoff.cpp).
    {
        extern std::string mpu_mp3_rom_file;
        mpu_mp3_rom_file = (recompui::file::get_app_folder_path() / "marioparty3.n64.us.1.0.z64").string();
    }

    for (const auto& game : supported_games) {
        recomp::register_game(game);
    }
    mp_launcher_rom::import(argc, argv, supported_games[0].game_id);

    recompui::register_ui_exports();

    marioparty::register_overlays();
    marioparty::register_patches();

    // Up to four players, each assigned a pad (or the keyboard) on the controls page's Assign players, which is then
    // their own port (get_connected_device_info): a party of four people, a 2 vs 2 minigame. Until players are assigned
    // each pad plays a port of its own in the order the pads were connected and the keyboard plays port 1, with
    // RECOMPINPUT_SINGLE_PLAYER_UNTIL_ASSIGNED and RECOMPINPUT_PADS_IN_ORDER (CMakeLists.txt). Who the computer plays
    // is the game's own setting, as on a console.
    recompinput::players::set_single_player_mode(false);
    recompinput::players::set_player_count_range(1, 4);

    marioparty::init_config();
    marioparty::init_netplay();

    recompui::register_launcher_init_callback(on_launcher_init);
    recompui::register_launcher_update_callback(on_launcher_update);

    recomp::rsp::callbacks_t rsp_callbacks{
        .get_rsp_microcode = get_rsp_microcode,
    };

    // Presented at the VI, not early: the game draws each frame in several RSP tasks (src/graphics.c's swap chain:
    // the ground, then the shadows, the characters and the text), and RT64's early present shows a framebuffer as soon
    // as any of them ends, so the screen flickers between parts of a frame.
    ultramodern::renderer::callbacks_t renderer_callbacks{
        .create_render_context = [](uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode) {
            // Render to RAM is off: the game's CPU never reads a frame it drew (a board turn, a minigame's instructions,
            // the minigame and back to the board draw as they do with it), so the copy into RDRAM at the end of every one
            // of the RSP tasks a frame is drawn in is only a cost. On the page each copy waits for the browser's readback:
            // uncapped in Chrome, Ice Rink Risk made the game's own 30 frames a second either way, and 335-336 presents a
            // second with the copy and 341-344 without it. On the desktop it is a second draw of every frame (Rush 2049's
            // and Super Mario 64's Copy Frames to RAM, Off by default).
            recompui::renderer::set_render_to_ram(false);
            return recompui::renderer::create_render_context(rdram, window_handle, ultramodern::renderer::PresentationMode::SkipBuffering, developer_mode);
        },
    };

    ultramodern::gfx_callbacks_t gfx_callbacks{
        .create_gfx = create_gfx,
        .create_window = create_window,
        .update_gfx = update_gfx,
    };

    ultramodern::audio_callbacks_t audio_callbacks{
        .queue_samples = queue_samples,
        .get_frames_remaining = get_frames_remaining,
        .set_frequency = set_frequency,
    };

    ultramodern::input::callbacks_t input_callbacks{
        .poll_input = recompinput::poll_inputs,
        .get_input = test_get_input,
        .set_rumble = [](int n, bool on) {
            recompinput::set_rumble(n, on && mpu_online_rumble());
        },
        .get_connected_device_info = get_connected_device_info,
    };

    ultramodern::events::callbacks_t thread_callbacks{
        .vi_callback = recompinput::update_rumble,
        .gfx_init_callback = nullptr,
    };

    ultramodern::error_handling::callbacks_t error_handling_callbacks{
        .message_box = recompui::message_box,
    };

    // Texture packs: an .rtz holding an rt64.json.
    recomp::mods::ModContentType texture_pack_content_type{
        .content_filename = "rt64.json",
        .allow_runtime_toggle = true,
        .on_enabled = enable_texture_pack,
        .on_disabled = disable_texture_pack,
        .on_reordered = reorder_texture_pack,
    };
    auto texture_pack_content_type_id = recomp::mods::register_mod_content_type(texture_pack_content_type);
    recomp::mods::register_mod_container_type("rtz", std::vector{ texture_pack_content_type_id }, false);

    // Value-initialized: the runtime calls create_window only while cfg.window_handle is empty.
    recomp::Configuration cfg{};
    // Online play's Start starts the program again into the match, with --game (the engine's relaunch.h).
    cfg.argc = argc;
    cfg.argv = argv;
    cfg.project_version = project_version;
    cfg.rsp_callbacks = rsp_callbacks;
    cfg.renderer_callbacks = renderer_callbacks;
    cfg.audio_callbacks = audio_callbacks;
    cfg.input_callbacks = input_callbacks;
    cfg.gfx_callbacks = gfx_callbacks;
    cfg.events_callbacks = thread_callbacks;
    cfg.error_handling_callbacks = error_handling_callbacks;
    cfg.threads_callbacks = { .get_game_thread_name = game_thread_name };
    recomp::start(cfg);
    mpu_gamecube::stop();
    mpu_switch2::stop();

#ifndef __EMSCRIPTEN__
    NFD_Quit();
#endif

#ifdef _WIN32
    timeEndPeriod(1);
#endif

    return EXIT_SUCCESS;
}
