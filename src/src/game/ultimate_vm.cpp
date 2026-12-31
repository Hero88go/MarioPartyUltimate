#include <bitset>
#include <functional>
#include <chrono>
#include <string>
// Mario Party Ultimate: runs Mario Party's and Mario Party 2's own board events inside Mario Party 3's engine.
//
// The events are the players' own ROMs' code (each board's overlay and the scenes it opens), interpreted here on the
// game's process that starts them, with a RAM image of that game's program in a window of guest memory past the
// console's: the window's pointers are real addresses, so MP3's functions can be given them and can call back into
// them (get_function asks mpu_vm_function). The three games are built on one engine, so what an event calls in its own
// game's engine is one of MP3's functions, or a stand-in of patches/ultimate_vm.c, by a table given there; the few
// functions not in it (vector maths, flags, random numbers) run from the image as they are.
//
// Mario Party's world is ten times MP3's (its boards are converted that way, ultimate_roms.cpp), so its code reads
// MP3's objects' places ten times as large, and writes them back at a tenth.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "../../lib/mario-party-engine/src/crash_report.h"
#include "mpu_player_pick.h"
#include "mpu_rerig.h"
#include "mpu_faces2.h"
#include "../../../engines/mp1/include/mpu_faces.h"
#include "mpu_transplant.h"

#include "recomp.h"
#define VM_PATCHES_OUTSIDE
#include "vm_patches_mp1.inl"
#include "vm_patches_mp2.inl"
#undef VM_PATCHES_OUTSIDE
extern "C" void mp_hud_bar_rider(uint8_t*, int32_t, gpr, gpr, int32_t, int32_t); // (lib/mario-party-engine/src/hud.cpp)
namespace mp_display_list { float play_aspect(); } // (lib/mario-party-engine: the shape every copy of a match agreed on)
namespace recompui::file { std::filesystem::path get_app_folder_path(); }
namespace mp_netplay { bool playing(); }
void mpu_online_pad_read(uint8_t* rdram, int pad); // ultimate_online.cpp
void mpu_rb_once(const char* why); // netplay.cpp: an online minigame on guesses waits here for everybody's real buttons
#include "mpu_whose.h"
#include "librecomp/addresses.hpp"
#include "librecomp/game.hpp"
#include "librecomp/helpers.hpp"
#include "../../lib/mario-party-engine/src/display_list.h"

// The number (0-5) a player has on Chance Time's blocks in MP1's and MP2's own scenes, which go by the six characters
// there: their character's, Waluigi's and Daisy's Luigi's and Peach's; one nobody has where that one is taken (Luigi
// plays too, or somebody else is the same character: a player who had to pay himself was waited for for ever).
int mpu_chance_number(uint8_t* rdram, int player) {
    int number[4] = { -1, -1, -1, -1 };
    bool used[6] = {};
    const auto chr = [&](int k) { return MEM_BU(k * 0x38 + 3, (gpr)(int32_t)0x800D1108) & 7; };
    for (int own = 1; own >= 0; own--) for (int k = 0; k < 4; k++) { // (the six themselves first)
        const int c = chr(k), n = c < 6 ? c : c - 5;
        if ((c < 6) != (own == 1) || used[n]) continue;
        used[number[k] = n] = true;
    }
    for (int k = 0; k < 4; k++) if (number[k] < 0) for (int c = 0; c < 6; c++) if (!used[c]) { used[number[k] = c] = true; break; }
    return number[player & 3];
}

namespace {
    constexpr uint32_t K0 = 0x80000000u, WindowSize = 0x800000u;
    constexpr uint32_t OvlBase[2] = { 0x800F65E0u, 0x80102800u };
    constexpr uint32_t RomAt[2] = { 0x4000000u, 0x2000000u }; // MP1's and MP2's ROMs in the joined one
    constexpr uint32_t EndMark = 0xFFFF0F00u;

    uint32_t base = 0;     // the window's address, 0 until it is there
    int game = -1;         // 0 MP1, 1 MP2
    bool log_on = getenv("MPU_VM_LOG") != nullptr, trace = false;

    struct Redirect { uint32_t fn = 0, how = 0; };
    std::vector<Redirect> redirects; // by (address - K0) / 4
    struct OverlayRedirect { uint32_t overlay, theirs; Redirect to; };
    std::vector<OverlayRedirect> overlay_redirects; // an overlay's own functions, while it is there

    thread_local uint32_t entry_at = 0;
    thread_local bool game_thread = false; // the one these programs run on, and not the sound's
    uint32_t sound_seed = 1;               // the random numbers MP1's player of effects takes there: the game's state

    // The words of MP3's memory that hold a place or a height (the VM's code sees them ten times as large).
    std::vector<uint32_t> scaled_words;
    std::vector<uint8_t> scaled_map;
    float world = 1.0f;

    uint32_t rd32(uint8_t* rdram, uint32_t a) { return (uint32_t)MEM_W(0, (gpr)(int32_t)a); }
    void wr32(uint8_t* rdram, uint32_t a, uint32_t v) { MEM_W(0, (gpr)(int32_t)a) = (int32_t)v; }
    // Where an instruction reads or writes; from no pointer (0 and a bit), a spare place instead of a crash.
    uint32_t address(uint8_t* rdram, uint32_t a, uint32_t pc, uint32_t from);
    float f_of(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
    uint32_t u_of(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }
    uint32_t mul(uint32_t v, float k) { return u_of(f_of(v) * k); }
    uint32_t win(uint32_t a) { return a - K0 + base; }
    bool in_window(uint32_t a) { return base && a - base < WindowSize; }
    // A read of the window: a player's character looked up (mpu_whose.cpp).
    void whose_read(uint8_t* rdram, uint32_t a) {
        const uint32_t size = game == 0 ? 0x30 : 0x34, off = a - win(game == 0 ? 0x800F32B4u : 0x800FD2C4u);
        if (off < 4 * size && off % size == 0) mpu_character_read(rdram, off / size);
    }
    bool is_scaled(uint32_t a) {
        const uint32_t w = (a - K0) >> 2;
        return w < scaled_map.size() && scaled_map[w];
    }

    constexpr uint32_t BoardObjects = 0x80102AB0u; // MP3's list of the board's objects (by prev)
    void mark_scaled(uint8_t* rdram) {
        for (uint32_t w : scaled_words) scaled_map[w] = 0;
        scaled_words.clear();
        if (world == 1.0f) return;
        uint32_t o = rd32(rdram, BoardObjects);
        for (int k = 0; k < 400 && o - K0 < 0x800000u && o; k++, o = rd32(rdram, o)) {
            for (uint32_t off : { 0x0Cu, 0x10u, 0x14u, 0x30u, 0x34u, 0x38u }) {
                const uint32_t w = (o + off - K0) >> 2;
                if (w < scaled_map.size()) scaled_map[w] = 1, scaled_words.push_back(w);
            }
        }
        // The object manager's objects of the events' own with a model (its dice): their place and size.
        const uint32_t all = rd32(rdram, 0x800A1770u);
        if (all - K0 >= 0x800000u) return;
        int n = (int16_t)MEM_H(0, (gpr)(int32_t)0x800CC430u);
        for (int k = 0; k < 400 && n >= 0 && n < 400; k++) {
            o = all + n * 0x60;
            n = (int16_t)MEM_H(6, (gpr)(int32_t)o);
            if (!in_window(rd32(rdram, o + 0x14)) || !MEM_HU(0x3C, (gpr)(int32_t)o)) continue;
            if (rd32(rdram, o + 0x40) - K0 >= 0x800000u) continue; // (no models: a count of its own there, as the maps' glides have)
            for (uint32_t off : { 0x18u, 0x1Cu, 0x20u, 0x30u, 0x34u, 0x38u }) {
                const uint32_t w = (o + off - K0) >> 2;
                if (w < scaled_map.size()) scaled_map[w] = 1, scaled_words.push_back(w);
            }
        }
    }

    // MP2's minigames read the engine's own variables: at these places of the window is MP3's memory (found by laying the
    // two games' identical functions beside each other, tmp/cos/varmap.py).
    constexpr uint32_t AliasFrom = 0x800C0000u, AliasSize = 0x48000u;
    struct Alias { uint32_t theirs, mp3, size; };
    const Alias Mp2Alias[] = {
        { 0x800C98C4, 0x80097560, 0x60 }, { 0x800C99C0, 0x80097660, 2 }, // the viewports, the cameras' count
        { 0x800F60B0, 0x800C9530, 0x400 }, { 0x800F8410, 0x800CB890, 4 }, { 0x800F92B4, 0x800CCF58, 4 },
        { 0x800F93D0, 0x800CD1B0, 2 }, { 0x800F93FC, 0x800CD1DC, 4 }, { 0x800FA1AA, 0x800CDD6A, 2 },
        { 0x800FA1B0, 0x800CDD70, 0x44C }, // the sprites' groups (and what follows them)
        { 0x800FA610, 0x800CE1C8, 4 }, { 0x800FC830, 0x800D03F4, 4 }, { 0x800FC8F0, 0x800D04B4, 4 },
        { 0x800FC8F8, 0x800D04B8, 0x60 }, { 0x800FD2B8, 0x800D1104, 4 }, { 0x800FD43C, 0x800D1358, 8 },
        { 0x800FD470, 0x800D138A, 2 }, { 0x800FD474, 0x800D138C, 12 }, { 0x800FD7F8, 0x800D1714, 4 }, { 0x800FD868, 0x800D1FA2, 2 },
        { 0x800FD89C, 0x800D1FCC, 4 }, { 0x800FD8BC, 0x800D1FDC, 4 }, { 0x800FDBCA, 0x800D1FF0, 1 },
        { 0x800FDBCC, 0x800D1FF4, 4 }, { 0x800FDBE0, 0x800D2008, 1 }, { 0x800FDC9C, 0x800D20B1, 1 },
        { 0x800FFFD6, 0x800D418E, 2 }, { 0x80101078, 0x800D5210, 4 }, { 0x801011FC, 0x800D530C, 2 },
        { 0x80101690, 0x800D59C0, 0x2C }, { 0x801016D0, 0x800D5A00, 0x40 }, { 0x8010270C, 0x800D6A78, 12 },
        { 0x80102720, 0x800D6A90, 1 }, { 0x8010274C, 0x800D6ABC, 12 }, { 0x801027FC, 0x800D6B68, 4 },
        { 0x800FDC48, 0x800D2070, 0x20 }, { 0x8010105C, 0x800D51FC, 4 }, { 0x80101300, 0x800D5410, 4 }, // the models' pictures, the lights' strength
        { 0x800FD2A4, 0x800D10F0, 1 }, { 0x800F8C58, 0x800CC0BC, 4 }, { 0x800F9564, 0x800CD2F6, 2 },
        { 0x800FDC6C, 0x800D2094, 4 },
    };
    const Alias Mp1Alias[] = { // (the same places in MP1, by its twins of MP2's functions, tmp/cos/alias1.py)
        { 0x800F524C, 0x800D5410, 4 }, { 0x800F5028, 0x800D51FC, 4 }, // the lights' strength: Teetering Towers, Bobsled Run
        { 0x800C2F04, 0x80097560, 0x60 }, { 0x800C3000, 0x80097660, 2 }, { 0x800C3110, 0x800A0550, 4 }, { 0x800EC700, 0x800C9530, 0x400 },
        { 0x800ECB10, 0x800C993C, 4 }, { 0x800ED0C8, 0x800CC0A8, 1 }, { 0x800ED554, 0x800CCF58, 4 }, { 0x800ED5E6, 0x800CD1B0, 2 },
        { 0x800ED60C, 0x800CD1DC, 4 }, { 0x800ED618, 0x800CD1E0, 0xA0 }, { 0x800ED728, 0x800CD2F6, 2 }, { 0x800EE32E, 0x800CDD6A, 2 },
        { 0x800EE330, 0x800CDD70, 0x40C }, { 0x800F2B78, 0x800D03F4, 4 }, { 0x800F2C28, 0x800D04B8, 0x60 }, { 0x800F32A0, 0x800D10F4, 4 },
        { 0x800F32AC, 0x800D1104, 4 }, { 0x800F33A0, 0x800D1358, 8 }, { 0x800F33D4, 0x800D138A, 2 }, { 0x800F33EC, 0x800D138C, 12 },
        { 0x800F3708, 0x800D1714, 4 }, { 0x800F3778, 0x800D1FA2, 4 }, { 0x800F37AC, 0x800D1FCC, 4 }, { 0x800F37CC, 0x800D1FDC, 4 },
        { 0x800F37DA, 0x800D1FF0, 1 }, { 0x800F37DC, 0x800D1FF4, 4 }, { 0x800F37F0, 0x800D2008, 1 }, { 0x800F383C, 0x800D2094, 4 },
        { 0x800F384E, 0x800D20B1, 1 }, { 0x800F3F40, 0x800D408C, 4 }, { 0x800F3FA8, 0x800D418E, 2 }, { 0x800F502C, 0x800D5204, 2 },
        { 0x800F5144, 0x800D530C, 2 }, { 0x800F5480, 0x800D59C0, 0x2C }, { 0x800F54C0, 0x800D5A00, 0x40 }, { 0x800F64F8, 0x800D6A90, 1 },
        { 0x800F65DC, 0x800D6B68, 4 },
    };
    std::vector<uint32_t> aliases; // by byte, 0: the window's own
    uint32_t real(uint32_t a) {
        const uint32_t k = a - base - (AliasFrom - K0);
        return k < aliases.size() && aliases[k] ? aliases[k] : a;
    }

    // Its models' files, their lists and the cameras, which minigames read and write themselves, are MP3's, laid out a
    // little otherwise (found by lining the two engines' functions up, tmp/cos/fields.py): an address made from one of
    // these by MP2's layout is turned into where MP3 has the same thing. Only while a minigame runs (mini).
    bool mini = false, records_old = true;
    bool drawing = false; // in a model's own drawing (entered)
    enum : uint8_t { ModelFile, Objects, Cameras, Motions, Pictures, Models, Parts, Palettes };
    float rdf(uint8_t* rdram, uint32_t a) { const uint32_t w = rd32(rdram, a); float x; memcpy(&x, &w, 4); return x; }
    constexpr uint32_t Sprites = 0x9B000000u; // MP1's own reads of a sprite (func_800675F4's answer): + its place in MP3's memory
    enum : uint8_t { Halves, Bytes, Floats };
    uint8_t narrow = Halves; // the place just asked for is a byte in MP3 and 16 bits in MP1 (-1: 0xFF)
    struct Record { uint32_t at, size, kind; }; // (nothing between them: they are compared as bytes)
    std::vector<Record> records;
    constexpr uint32_t Materials = 0x9E000000u, MaterialsSize = 0x8000u; // handles: a material's list has other sizes in MP3
    uint32_t cameras_at = 0, cameras_asked = 0; // MP1's six cameras of 0x4F8 bytes have their room in MP3's memory (us.toml, Hu3DCamInit)
    // How much room the piece of memory in use has that begins at `at` (MP3's own lists of memory: its size with the 16 bytes
    // before it, 0xA5, whether it is in use); 0 if none begins there.
    uint32_t room_at(uint8_t* rdram, uint32_t at) {
        if ((at & 15) || at - (K0 + 0x10u) >= 0x7FFFE0u || (rd32(rdram, at - 12) >> 16) != 0xA501u) return 0;
        const uint32_t size = rd32(rdram, at - 16);
        return size > 16 && size < 0x800000u ? size - 16 : 0;
    }
    void find_records(uint8_t* rdram) {
        records_old = false;
        records.clear();
        if (const uint32_t cams = rd32(rdram, 0x800A0550u); cams - K0 < 0x800000u) records.push_back({ cams, game != 0 ? 4u * 0x2B8 : cams == cameras_at ? 6u * 0x4F8 : 0x4F8u, Cameras });
        if (const uint32_t moves = rd32(rdram, 0x800CCF58u); game == 1 && moves - K0 < 0x800000u) records.push_back({ moves, 128 * 24, Motions });
        if (const uint32_t pictures = rd32(rdram, 0x800D1FCCu); pictures - K0 < 0x800000u) records.push_back({ pictures, 128u * (game == 0 ? 0x30 : 0x34), Pictures });
        if (const uint32_t palettes = rd32(rdram, 0x800CD2F8u); game == 0 && palettes - K0 < 0x800000u) records.push_back({ palettes, 128 * 0x2C, Palettes });
        const uint32_t models = rd32(rdram, 0x800D03F8u);
        if (models - K0 >= 0x800000u) return;
        if (game == 0) records.push_back({ models, 128 * 0xC0, Models });
        for (uint32_t k = 0; k < 128; k++) {
            const uint32_t file = rd32(rdram, models + k * 0xC0 + 0x64);
            if (file - K0 >= 0x7FFF00u) continue;
            records.push_back({ file, 0xE0, ModelFile });
            const uint32_t list = rd32(rdram, file + 0x60);
            const int n = MEM_H(0x10, (gpr)(int32_t)file);
            if (list - K0 < 0x800000u && n > 0 && n < 0x400) records.push_back({ list, (uint32_t)n * (game == 0 ? 0x5C : 0x68), Objects });
            if (game != 0) continue;
            const uint32_t parts = rd32(rdram, file + 0x80);
            const int m = MEM_H(0x16, (gpr)(int32_t)file);
            // (A model a game makes itself has neither: what was in the memory before is there. Box Mountain Mayhem's crates:
            // one "had" 39 parts where Luigi's movement was read to next, whose address was then taken for a part's: a crash.)
            if (m > 0 && m < 0x400 && room_at(rdram, parts) >= (uint32_t)m * 0x98) records.push_back({ parts, (uint32_t)m * 0xA4, Parts });
        }
        std::sort(records.begin(), records.end(), [](const Record& x, const Record& y) { return x.at < y.at; });
    }
    constexpr uint32_t Faces = 0x9C000000u, FacesSize = 0x10000u; // the same for a model's faces
    int model_of(uint8_t* rdram, uint32_t file) {
        const uint32_t models = rd32(rdram, 0x800D03F8u);
        for (int k = 0; k < 128; k++) if (rd32(rdram, models + k * 0xC0 + 0x64) == file) return k;
        return -1;
    }
    // Whether the upper half `h` of a number, loaded at `at`, is that of an address: 0x8000 alone is mostly the highest bit
    // (a flag, a division's check), and one whose lower half is or'ed to it is a number (compilers add an address's).
    bool is_address(uint8_t* rdram, uint32_t at, uint32_t reg, uint32_t h) {
        for (int k = 1; k <= 16; k++) {
            const uint32_t w = rd32(rdram, at + 4 * k), op = w >> 26, rs = w >> 21 & 31, rt = w >> 16 & 31;
            if (op == 13 && rs == reg) return false;
            if (h != 0x8000) { // (any other use of these is an address)
                if (rs == reg || rt == reg) return true;
                continue;
            }
            if ((op == 8 || op == 9) && rs == reg) return !(w & 0x8000);
            if (op >= 32 && rs == reg) return true;
            if (op == 0 && (w & 63) == 33 && (rs == reg || rt == reg)) return true;
            if (rs == reg || rt == reg || (op == 0 && (w >> 11 & 31) == reg)) return false;
        }
        return h != 0x8000;
    }
    // MP1's layouts (its decomp's common_structs.h) to MP3's, laid beside each other by the two engines' twins (tmp/cos/rec1.py).
    bool whole = false; // an argument: a record's own address stays one, though its first field has moved
    uint32_t theirs1(const Record& r, uint32_t a, uint32_t o) {
        const uint32_t none = base + 0x7FFF00u + (o & 0x3C); // (MP3 keeps no such thing)
        switch (r.kind) {
        case Models: { // (what it is played by and how: 16 bits each in MP1)
            const uint32_t f = o % 0xC0, m = a - f;
            static const int8_t small[16] = { 1, 0x10, -1, 2, 3, 4, 5, 0x0C, 0x0E, 6, 7, -1, 9 }; // from 0x02 on, two by two
            if (f < 2) return a;
            if (f < 0x1C) {
                const int to = small[(f - 2) / 2];
                if (to < 0) return none;
                narrow = to < 0x0A ? Bytes : Halves;
                return m + to;
            }
            return a - 8;
        }
        case ModelFile:
            if (whole && o == 0) return a;
            if (o < 0x14) return a + 0x3C;
            if (o == 0x28) return r.at;
            if (o >= 0x38 && o < 0x40) return a - 8;
            if (o == 0x64) return r.at + 0x0A;
            if (o >= 0x66 && o < 0x68) { narrow = Bytes; return r.at + 0x0B; }
            if (o >= 0x68 && o < 0x76) return a - 0x5A;
            if (o >= 0x76 && o < 0x78) return a - 0x58;
            if (o >= 0x78 && o < 0x80) return a - 0x28;
            if (o >= 0x80 && o < 0xD4) return a - 0x20;
            return none;
        case Objects: {
            const uint32_t f = o % 0x5C, m = r.at + o / 0x5C * 0x68;
            if (whole && f == 0) return m;
            return m + (f < 0x12 ? f + 0x1E : f < 0x14 ? 0x30 : f < 0x18 ? f + 0x3C : f < 0x30 ? f - 0x18 : f < 0x34 ? f - 0x14 :
                f < 0x38 ? f + 0x20 : f < 0x4A ? f - 4 : f < 0x58 ? f - 8 : f + 8);
        }
        case Parts: {
            const uint32_t f = o % 0xA4, m = r.at + o / 0xA4 * 0x98;
            if (whole && f == 0) return m;
            return f >= 0x2C && f < 0x38 ? none : m + (f < 4 ? f : f < 8 ? f + 0x4C : f < 0x2C ? f - 4 : f < 0x60 ? f - 0x10 : f - 0x0C);
        }
        case Pictures: {
            const uint32_t f = o % 0x30, m = r.at + o / 0x30 * 0x34;
            return m + (f == 0x1A ? 0x25 : f == 0x1B ? 0x27 : f < 0x20 ? f : f < 0x24 ? f + 2 : f + 4); // (its width and height, 16 bits there)
        }
        case Palettes: { // (a picture's colours, for those who write its display list themselves)
            const uint32_t f = o % 0x2C; // (it only follows pictures' pointers to them, so one after the other as MP3 has them)
            return f < 0x18 ? a : a + 4;
        }
        default: { // the cameras
            const uint32_t f = o % 0x4F8, m = r.at + o / 0x4F8 * 0x230;
            return (f >= 0x88 && f < 0xD8) || f >= 0x278 ? none : m + (f < 0x4C ? f + 0x10 : f < 0x4E ? f - 0x4C : f < 0x50 ? f - 0x4A : f < 0x58 ? f - 0x48 : f < 0x88 ? f + 8 : f - 0x48);
        }
        }
    }
    // a: the address, from: the register it is made from (tells what it points into).
    uint32_t theirs(uint8_t* rdram, uint32_t a, uint32_t from) {
        if (a - Materials < 256 * MaterialsSize) {
            static const uint8_t to[14] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 11, 11, 10, 9, 10 }; // (11 bytes each in MP3; 11: it has none)
            const uint32_t models = rd32(rdram, 0x800D03F8u), k = (a - Materials) / MaterialsSize, o = (a - Materials) % MaterialsSize;
            const uint32_t file = rd32(rdram, models + (k & 127) * 0xC0 + 0x64);
            return file - K0 < 0x800000u ? (to[o % 14] == 11 ? base + 0x7FFF00u : rd32(rdram, file + 0x88) + o / 14 * 11 + to[o % 14]) : a;
        }
        if (from - Sprites < 0x800000u) {
            const uint32_t f = a - from, s = from - Sprites + K0;
            // (Where it is drawn, +4 and +6: floats in MP3. Desert Dash puts its cross where the foot's bubble is.)
            if (f == 0x40 || f == 0x42 || f == 4 || f == 6) narrow = Floats;
            return f == 0x14 || f == 0x18 ? s + f + 0x3C : f == 0x40 || f == 0x42 ? s + 0x48 + (f & 2) * 2 : f == 0x44 ? s + 0x58 : f == 0x48 ? s + 0x5C :
                f == 0x4C ? s + 0x84 : f == 0x50 ? s + 0x8A : f == 0x52 ? s + 0x90 : f == 0x58 ? s + 0x8C : f == 0x5C ? s + 0x88 : f == 4 || f == 6 ? s + f * 2 - 4 : f >= 8 && f < 0x14 ? s + f + 4 : base + 0x7FFF00u + (f & 0x3C);
        }
        if (a - Faces < 128 * FacesSize) { // (24 bytes each; their corners' vertices from 2 on and from 4 on, their middles from 12 on)
            const uint32_t models = rd32(rdram, 0x800D03F8u), k = (a - Faces) / FacesSize, o = (a - Faces) % FacesSize, f = o % 0x18;
            const uint32_t file = rd32(rdram, models + k * 0xC0 + 0x64);
            if (file - K0 >= 0x800000u) return a;
            return f == 1 || f == 10 || f == 11 ? base + 0x7FFF00u + (f & 0x3F) : rd32(rdram, file + 0xB0) + o - f + (f >= 2 && f < 10 ? f + 2 : f);
        }
        if (from - K0 >= 0x800000u) return a;
        if (records_old) find_records(rdram);
        size_t lo = 0, hi = records.size();
        while (lo < hi) {
            const size_t m = (lo + hi) / 2;
            if (records[m].at <= from) lo = m + 1; else hi = m;
        }
        if (lo == 0) return a;
        const Record& r = records[lo - 1];
        if (from - r.at >= r.size) return a;
        // (A model's own drawing is handed where the camera's two matrices are: MP3's place already. Crane Game's light was
        // aimed by what lies 8 bytes before. All of the two while it draws: what reads them goes through them bit by bit. At any
        // other time an address in them is one the game made itself: its crane saw no ground under it and caught nothing.)
        if (const uint32_t m = from - rd32(rdram, 0x800D0444u); r.kind == Cameras && m < (drawing ? 0x80u : 1u)) return a;
        const uint32_t o = a - r.at;
        if (game == 0) return theirs1(r, a, o);
        switch (r.kind) {
        case ModelFile:
            if (o >= 0x20 && o < 0x2C) return a + 2;
            if (o >= 0x54 && o < 0xC4) return a - 4;
            return a;
        case Objects: {
            const uint32_t f = o % 0x68;
            return f < 0x12 ? a + 0x1E : f < 0x30 ? a - 0x12 : a;
        }
        case Motions: return r.at + o / 28 * 24 + o % 28; // (its last word MP3 has not)
        case Pictures: {
            const uint32_t f = o % 0x34;
            return f == 0x24 || f == 0x25 ? a - 2 : f == 0x1E ? a + 7 : f == 0x1F ? a + 8 : a; // (its width and height, 16 bits there)
        }
        default: {
            const uint32_t n = o / 0x2B8, f = o % 0x2B8;
            return r.at + n * 0x230 + (f < 0xC ? f : f < 0x58 ? f + 4 : f < 0x98 ? f + 8 : f - 8);
        }
        }
    }

    // The players and the game's state, MP3's as the other game has them.
    struct Field { uint32_t theirs; uint8_t their_size; uint32_t mp3; uint8_t mp3_size; bool out; };
    constexpr uint32_t Mp3Players = 0x800D1108u, Mp3System = 0x800CD058u;
    const Field Mp1Player[] = {
        { 0x00, 1, 0x00, 1, false }, { 0x01, 1, 0x01, 1, false }, { 0x03, 1, 0x02, 1, false }, { 0x04, 1, 0x03, 1, false },
        { 0x06, 2, 0x04, 1, false }, { 0x08, 2, 0x0A, 2, true }, { 0x0C, 2, 0x0E, 1, true }, { 0x0E, 2, 0x0F, 1, true },
        { 0x10, 2, 0x10, 1, true }, { 0x12, 2, 0x11, 1, true }, { 0x14, 2, 0x12, 1, true }, { 0x17, 1, 0x1C, 1, false },
        { 0x18, 1, 0x1D, 1, true }, { 0x20, 4, 0x24, 4, false }, { 0x24, 2, 0x28, 2, false }, { 0x26, 2, 0x2A, 2, false },
        // the spaces landed on: happening, red, blue, Chance Time, mushroom (MP3's item spaces), Bowser
        { 0x28, 1, 0x2C, 1, false }, { 0x29, 1, 0x2D, 1, false }, { 0x2A, 1, 0x2E, 1, false }, { 0x2C, 1, 0x2F, 1, false },
        { 0x2D, 1, 0x32, 1, false }, { 0x2E, 1, 0x30, 1, false },
    };
    const Field Mp1System[] = {
        { 0x06, 2, 0x02, 1, false }, { 0x08, 2, 0x03, 1, false }, { 0x0A, 2, 0x05, 1, true }, { 0x0C, 2, 0x06, 1, true },
        { 0x0E, 2, 0x07, 1, true }, { 0x10, 2, 0x08, 1, true }, { 0x12, 2, 0x09, 1, true }, { 0x14, 2, 0x0A, 1, true },
        { 0x16, 2, 0x0B, 1, true }, { 0x18, 2, 0x0C, 1, true }, { 0x1C, 2, 0x0F, 1, false }, { 0x20, 2, 0x11, 1, false },
    };
    const Field Mp2Player[] = { // (0x34 bytes each at 0x800FD2C0)
        { 0x00, 1, 0x00, 1, false }, { 0x01, 1, 0x01, 1, false }, { 0x02, 1, 0x01, 1, false }, { 0x03, 1, 0x02, 1, false },
        { 0x04, 1, 0x03, 1, false }, { 0x06, 2, 0x04, 1, false }, { 0x08, 2, 0x0A, 2, true }, { 0x0E, 2, 0x0E, 1, true },
        { 0x10, 2, 0x0F, 1, true }, { 0x12, 2, 0x10, 1, true }, { 0x14, 2, 0x11, 1, true }, { 0x16, 2, 0x12, 1, true },
        { 0x1A, 1, 0x1B, 1, false }, { 0x1B, 1, 0x1C, 1, false }, { 0x1C, 1, 0x1D, 1, true }, { 0x24, 4, 0x24, 4, true },
        { 0x28, 2, 0x28, 2, false }, { 0x2A, 2, 0x2A, 2, false },
        // the spaces landed on: happening, red, blue, Chance Time, Bowser, battle, item, bank (the results and the Happening Star)
        { 0x2C, 1, 0x2C, 1, false }, { 0x2D, 1, 0x2D, 1, false }, { 0x2E, 1, 0x2E, 1, false }, { 0x2F, 1, 0x2F, 1, false },
        { 0x30, 1, 0x30, 1, false }, { 0x31, 1, 0x31, 1, false }, { 0x32, 1, 0x32, 1, false }, { 0x33, 1, 0x33, 1, false },
    };
    const Field Mp2System[] = { // (at 0x800F93A8)
        { 0x04, 2, 0x04, 1, false }, { 0x06, 2, 0x02, 1, false }, { 0x08, 2, 0x03, 1, false }, { 0x0A, 2, 0x05, 1, true },
        { 0x0C, 2, 0x06, 1, true }, { 0x0E, 2, 0x07, 1, true }, { 0x10, 2, 0x08, 1, true }, { 0x12, 2, 0x09, 1, true },
        { 0x14, 2, 0x0A, 1, true }, { 0x16, 2, 0x0B, 1, true }, { 0x18, 2, 0x0C, 1, true }, { 0x1E, 2, 0x0F, 1, false },
        { 0x22, 2, 0x11, 1, false },
    };
    struct Mirror { uint32_t theirs, mp3; uint8_t their_size, mp3_size; bool out; uint32_t last; int32_t add = 0; bool chr = false; bool keeps = false, copied = false, pad = false, team = false; };
    std::vector<Mirror> mirrors;

    uint32_t rd(uint8_t* rdram, uint32_t a, int size) {
        const gpr g = (gpr)(int32_t)a;
        return size == 1 ? MEM_BU(0, g) : size == 2 ? MEM_HU(0, g) : (uint32_t)MEM_W(0, g);
    }
    void wr(uint8_t* rdram, uint32_t a, int size, uint32_t v) {
        const gpr g = (gpr)(int32_t)a;
        if (size == 1) MEM_B(0, g) = (int8_t)v; else if (size == 2) MEM_H(0, g) = (int16_t)v; else MEM_W(0, g) = (int32_t)v;
    }
    constexpr uint32_t PadsRead = 0x2F0070u; // (in the image: the pads were read since they were last copied)
    // MP3's to theirs.
    // (frame: after a sleep. The pads are the controllers' again then; until it a scene may have made its own, as the
    // computer's stick and A in MP2's Chance Time, and a call of ours in between left it standing there for good.)
    // Only once a reading of the pads, though, as theirs: Coffin Congestion blanks them for everyone until its START, and
    // the players who look at them are called after that in the same frame.
    void mirror_in(uint8_t* rdram, bool frame = false) {
        if (frame) {
            frame = rd32(rdram, base + PadsRead) != 0;
            wr32(rdram, base + PadsRead, 0);
        }
        for (Mirror& m : mirrors) {
            if (m.pad && !frame && m.copied && rd(rdram, m.theirs, m.their_size) != m.last) continue;
            const uint32_t v = rd(rdram, m.mp3, m.mp3_size) + m.add;
            // Whose turn it is, as an event of theirs has made it for a while (nobody's, as Western Land's train runs, for
            // it to hit who is on its space): so until it is put back.
            if (m.keeps && m.copied && rd(rdram, m.theirs, m.their_size) != m.last && rd(rdram, m.theirs, m.their_size) != v) continue;
            uint32_t t = m.mp3_size == 1 && m.their_size == 2 && v >= 0xFB ? v | 0xFF00 : v; // (a space is up to 0xB5)
            if (m.chr && t >= 6) t = t == 6 ? 1 : 2; // Waluigi and Daisy, whom their tables don't know: Luigi and Peach
            wr(rdram, m.theirs, m.their_size, t);
            m.last = rd(rdram, m.theirs, m.their_size);
            m.copied = true;
        }
        // Where the camera is, is looking and its up (MP1's 0x800F32A0 points at the first camera), in their measure.
        const uint32_t cam = rd32(rdram, 0x800D10F4u);
        if (world != 1.0f && cam - K0 < 0x800000u) {
            for (uint32_t q = 0; q < 0x24; q += 4) {
                const float f = f_of(rd32(rdram, cam + 0x10 + q)); // (HuCamera: pos, at, up at 0x10)
                wr32(rdram, base + 0x2F0000u + q, std::isfinite(f) ? u_of(q < 0x18 ? f * world : f) : 0);
            }
            wr32(rdram, win(0x800F32A0u), base + 0x2F0000u);
        }
        // And its list of cameras for MP1's scenes: the results' box turns to where the first one is. (A minigame has the list itself.) (Not at 0x2F0040: whose character was asked for last is there.)
        if (const uint32_t first = rd32(rdram, 0x800A0550u); game == 0 && !mini && first - K0 < 0x800000u) {
            for (uint32_t q = 0; q < 0x24; q += 4) {
                const float f = f_of(rd32(rdram, first + 0x10 + q));
                wr32(rdram, base + 0x2F0080u + q, std::isfinite(f) ? u_of(q < 0x18 ? f * world : f) : 0);
            }
            wr32(rdram, win(0x800C3110u), base + 0x2F0080u);
        }
        if (game == 1 && cam - K0 < 0x800000u) { // (MP2's 0x800FD2A8, the same from 0xC on)
            for (uint32_t q = 0; q < 0x24; q += 4) wr32(rdram, base + 0x2F000Cu + q, rd32(rdram, cam + 0x10 + q));
            wr32(rdram, win(0x800FD2A8u), base + 0x2F0000u);
        }
        if (game == 1) { // where MP3 has the models and the windows (as big as theirs), for its own looks at them
            wr32(rdram, win(0x800FC834u), rd32(rdram, 0x800D03F8u));
            wr32(rdram, win(0x800F920Cu), rd32(rdram, 0x800CC69Cu));
        }
    }
    // What their code changed, to MP3's.
    void mirror_out(uint8_t* rdram) {
        for (Mirror& m : mirrors) {
            if (!m.out && !(m.team && mini)) continue; // (a minigame's rules give the players of a team their places)
            const uint32_t t = rd(rdram, m.theirs, m.their_size);
            if (t != m.last) wr(rdram, m.mp3, m.mp3_size, t), m.last = t;
        }
    }
    void add_mirror(uint32_t theirs, int ts, uint32_t mp3, int ms, bool out) {
        mirrors.push_back({ win(theirs), mp3, (uint8_t)ts, (uint8_t)ms, out, 0 });
        mirrors.back().keeps = !out && mp3 == Mp3System + 0x0F;
        mirrors.back().team = mp3 >= Mp3Players && mp3 < Mp3Players + 4 * 0x38 && (mp3 - Mp3Players) % 0x38 == 0;
        mirrors.back().chr = mp3 >= Mp3Players && mp3 < Mp3Players + 4 * 0x38 && (mp3 - Mp3Players) % 0x38 == 3;
    }

    void copy_rom(uint8_t* rdram, uint32_t rom, uint32_t ram, uint32_t size) {
        std::span<const uint8_t> r = recomp::get_rom();
        rom += RomAt[game];
        for (uint32_t k = 0; k + 4 <= size && rom + k + 4 <= r.size(); k += 4) {
            uint32_t v = r[rom + k] << 24 | r[rom + k + 1] << 16 | r[rom + k + 2] << 8 | r[rom + k + 3];
            // A pointer into its RAM (as an instruction it would be `lb` from $zero;
            // from 0x80200000 on they are real ones, `lb` from $at, and its data ends far below that).
            if (v >= 0x80000400u && v < 0x80200000u) v = win(v);
            wr32(rdram, win(ram + k), v);
        }
    }

    uint32_t address(uint8_t* rdram, uint32_t a, uint32_t pc, uint32_t from) {
        narrow = Halves;
        if (mini) a = theirs(rdram, a, from);
        if (mini && game == 0 && a - win(0x800EE9A0u) < 2 + 8 * 7) { // (the lights: MP3's, laid out the same)
            const uint32_t lights = rd32(rdram, 0x800CE1D4u);
            if (lights - K0 < 0x800000u) return lights + (a - win(0x800EE9A0u));
        }
        if (a - K0 < 0x20000000u) return real(a); // (the recompiled memory is 512 MB)
        static uint32_t said = 0;
        if (said != pc) fprintf(stderr, "[ultimate-vm] no pointer at %08X: %08X\n", pc - base + K0, a), said = pc;
        const uint32_t spare = base + 0x7FFF00u + (a & 0x7C);
        wr32(rdram, spare, 0);
        return spare + (a & 3);
    }

    // How a redirected function's arguments and result are in the world's measure: a letter an argument.
    //   0 nothing; for an argument n (0-3): 1 a Vec* it reads, 2 a Vec* it writes, 3 a float ($f12, $f14 by order)
    // in 4 bits each, and bit 16-17: 1 the result is a float of a length.
    struct Held { uint32_t at[3]; uint32_t v[3]; uint32_t set[3]; int n = 0; };

    void run(uint8_t* rdram, recomp_context* ctx, uint32_t pc);

    uint32_t scene_overlay = 0; // the one in the window
    int32_t called_s0 = 0; // (mpu_vm_s0)
    uint32_t resume_at = 0; // (mpu_vm_resume)
    namespace pictures {
        constexpr uint32_t Natives = 0x8F100000u; // where the patches' code has the functions it calls of the main program
        uint32_t hook(uint8_t* rdram, recomp_context* ctx, uint32_t n);
        void learnt(uint8_t* rdram, uint32_t at, uint32_t i);
        // Whether it is a group of sprites (a group's sprites are 4 bytes further on in MP3's).
        bool group(uint8_t* rdram, uint32_t p) {
            if (p - K0 >= 0x800000u) return false;
            for (uint32_t k = 0; k < 0x100; k++) if (rd32(rdram, 0x800CDD70u + k * 4) == p) return true;
            return false;
        }
    }

#include "mpu_vm_who.h"

    // Chance Time's blocks go by characters' numbers, so there Waluigi and Daisy need ones of their own.
    int chance_chr(uint8_t* rdram, uint32_t at, int player) {
        static const uint32_t places[2][4][2] = {
            { { 0x800FCEBC, 0x800FCF00 }, { 0x800FC95C, 0x800FCA20 }, { 0x800FE784, 0x800FE7D0 }, { 0x800FE2CC, 0x800FE390 } },
            { { 0x8010C984, 0x8010CA00 }, { 0x8010D750, 0x8010D824 }, { 0x8010D984, 0x8010DA58 }, { 0, 0 } },
        };
        if (scene_overlay != (game == 0 ? 1u : 0x34u)) return -1;
        for (const auto& p : places[game]) {
            if (p[0] && at >= win(p[0]) && at < win(p[1])) return mpu_chance_number(rdram, player);
        }
        return -1;
    }

    // +0: the character asked for last. +4: the last of Luigi and Waluigi, +8: of Peach and Daisy (a scene may ask
    // about somebody else before it loads the model).
    void asked(uint8_t* rdram, uint32_t base, uint32_t chr) {
        wr32(rdram, base + 0x2F004Cu, rd32(rdram, base + 0x2F0040u)); // +C: the one before that
        wr32(rdram, base + 0x2F0040u, chr);
        if (chr == 1 || chr == 6) wr32(rdram, base + 0x2F0044u, chr);
        if (chr == 2 || chr == 7) wr32(rdram, base + 0x2F0048u, chr);
    }
    uint32_t heap_args[5];
    // (and the other heap, of a scene's own pieces: a ring from 0x800D6B68, its next at 0x10 and the one before at 0x14)
    uint32_t heap_last;
    void heap_ring_check(uint8_t* rdram, uint32_t fn, bool after) {
        static int said = 0;
        const uint32_t first = rd32(rdram, 0x800D6B68u);
        if (first - K0 >= 0x800000u || said >= 3) return;
        uint32_t p = first;
        for (int k = 0; k < 8000; k++) {
            const uint32_t next = rd32(rdram, p + 0x10);
            if (next - K0 >= 0x800000u || (next & 3) || rd32(rdram, next + 0x14) != p) {
                fprintf(stderr, "[ultimate-vm] heap ring broken at %08X -> %08X (whose before is %08X): %s %08X, called with %08X %08X %08X %08X, back to %08X; last good after %08X; scene %08X, frame %u\n",
                    p, next, next - K0 < 0x800000u ? rd32(rdram, (next & ~3u) + 0x14) : 0, after ? "after" : "before", fn, heap_args[0], heap_args[1], heap_args[2], heap_args[3], heap_args[4],
                    heap_last, rd32(rdram, 0x800CE200u), rd32(rdram, base + 0x2F0064u));
                fflush(stderr);
                said++;
                return;
            }
            p = next;
            if (p == first) break;
        }
        heap_last = fn;
    }
    void heap_check(uint8_t* rdram, uint32_t fn, bool after) {
        static int said = 0;
        heap_ring_check(rdram, fn, after);
        const uint32_t first = rd32(rdram, 0x800B1A10u);
        uint32_t p = first, before = 0;
        for (int k = 0; k < 4000 && said < 3; k++) {
            if (p - K0 >= 0x800000u || (rd32(rdram, p + 4) >> 24) != 0xA5) {
                fprintf(stderr, "[ultimate-vm] heap broken at %08X, after %08X (%X bytes): %s %08X, called with %08X %08X, back to %08X\n", p, before, before ? rd32(rdram, before) : 0, after ? "after" : "before", fn, heap_args[0], heap_args[1], heap_args[4]);
                said++;
                break;
            }
            before = p;
            p = rd32(rdram, p + 12);
            if (p == first) break;
            if (p != before + rd32(rdram, before)) { // a piece given back twice
                fprintf(stderr, "[ultimate-vm] heap: %08X has %X bytes, the next is %08X: %s %08X\n", before, rd32(rdram, before), p, after ? "after" : "before", fn);
                fprintf(stderr, "[ultimate-vm] heap: called with %08X %08X %08X %08X, back to %08X\n", heap_args[0], heap_args[1], heap_args[2], heap_args[3], heap_args[4]);
                said++;
                break;
            }
        }
    }

    void call_out(uint8_t* rdram, recomp_context* ctx, const Redirect& r) {
        const uint32_t how = r.how;
        Held held[4];
        gpr* a = &ctx->r4;
        const uint32_t args[4] = { (uint32_t)a[0], (uint32_t)a[1], (uint32_t)a[2], (uint32_t)a[3] };
        if (how && world != 1.0f) {
            int fl = 0;
            for (int k = 0; k < 4; k++) {
                const uint32_t h = how >> (k * 4) & 15;
                if (h == 1 && args[k]) {
                    for (int j = 0; j < 3; j++) {
                        const uint32_t p = args[k] + j * 4;
                        if (is_scaled(p)) continue;
                        Held& q = held[k];
                        q.at[q.n] = p;
                        q.v[q.n] = rd32(rdram, p);
                        q.set[q.n] = mul(q.v[q.n], 1.0f / world);
                        wr32(rdram, p, q.set[q.n]);
                        q.n++;
                    }
                } else if (h == 3) {
                    fpr* f = fl == 0 ? &ctx->f12 : &ctx->f14;
                    f->fl /= world;
                    fl++;
                } else if (h == 4) { // a float in this integer register
                    a[k] = (gpr)(int32_t)mul(args[k], 1.0f / world);
                }
            }
        }
        // (a record's own address, its first field moved, is the record's in both)
        if (mini) for (int k = 0; k < 4; k++) if (args[k] - K0 < 0x20000000u && !in_window(args[k])) {
            whole = true;
            const uint32_t to = theirs(rdram, args[k], args[k]);
            whole = false;
            // (MP1's parts are longer than MP3's, so that by its layout a list goes on past its end: what begins there is its own)
            if (to != args[k] && room_at(rdram, args[k])
                && std::none_of(records.begin(), records.end(), [&](const Record& x) { return x.at == args[k]; })) continue;
            if (to != args[k] && to != args[k] + 0x1E) a[k] = (gpr)(int32_t)to;
        }
        if (!aliases.empty()) for (int k = 0; k < 4; k++) if (in_window(args[k]) && real(args[k]) != args[k]) a[k] = (gpr)(int32_t)real(args[k]);
        mirror_out(rdram);
        static const bool objects = getenv("MPU_VM_OBJ") != nullptr; // tests: where everything is, at every sleep
        if (objects && r.fn == 0x8004F010u && args[0] > 7) {
            uint32_t o = rd32(rdram, BoardObjects);
            fprintf(stderr, "[ultimate-vm] objects:\n");
            const uint32_t cam = rd32(rdram, 0x800D10F4u);
            for (int q = 0; q < 0x24; q += 4) fprintf(stderr, " %.2f", f_of(rd32(rdram, cam + q)));
            fprintf(stderr, " (camera)\n");
            for (int k = 0; k < 400 && o - K0 < 0x800000u && o; k++, o = rd32(rdram, o)) {
                fprintf(stderr, "   %08X %02X flags %04X:", o, rd32(rdram, o + 8) >> 24, rd32(rdram, o + 8) & 0xFFFF);
                for (int q = 0x0C; q < 0x3C; q += 4) fprintf(stderr, " %.2f", f_of(rd32(rdram, o + q)));
                fprintf(stderr, "\n");
            }
        }
        // tests: MPU_VM_PEEK=<hex address>,... : these words of the scene's variables every 30 sleeps
        static const char* const peek = getenv("MPU_VM_PEEK");
        static const char* const dump_at = getenv("MPU_DUMP_AT"); // tests: <seconds>:<file>, the memory as it is by then
        static const auto begun = std::chrono::steady_clock::now();
        if (static int dumped = 0; dump_at && dumped < (getenv("MPU_DUMP_COUNT") ? atoi(getenv("MPU_DUMP_COUNT")) : 1) && std::chrono::steady_clock::now() - begun > std::chrono::duration<double>(atof(dump_at) + dumped * 0.2)) {
            const std::string name = strchr(dump_at, ':') + 1 + (dumped ? std::to_string(dumped) : std::string()); // (MPU_DUMP_COUNT: so many, a fifth of a second apart)
            dumped++;
            if (FILE* f = fopen(name.c_str(), "wb")) {
                for (uint32_t x = 0; x < 0x1000000; x += 4) { const uint32_t w = rd32(rdram, K0 + x); fwrite(&w, 4, 1, f); }
                for (uint32_t x = 0; base && x < 0x800000; x += 4) { const uint32_t w = rd32(rdram, base + x); fwrite(&w, 4, 1, f); }
                fprintf(stderr, "[ultimate-vm] dumped, the window at %08X, at %lld\n", base, (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
                fclose(f);
            }
        }
        if (static int sleeps = 0; peek && (r.fn == 0x8004F010u || r.fn == 0x8004F074u || r.fn == 0x80012408u) && ++sleeps % (getenv("MPU_PEEK_EVERY") ? atoi(getenv("MPU_PEEK_EVERY")) : 30) == 0) {
            for (const char* at = peek; *at;) {
                char* end = nullptr;
                const uint32_t v = (uint32_t)strtoul(at, &end, 16);
                fprintf(stderr, "%s%08X=%08X", at == peek ? "[peek] " : " ", v, rd32(rdram, v >= K0 + 0x800000u ? v : win(v)));
                at = *end == ',' ? end + 1 : end;
                if (end == at && *end && *end != ',') break;
            }
            fprintf(stderr, "\n");
        }
        static const bool heap = getenv("MPU_VM_HEAP") != nullptr; // tests: who breaks the memory's list
        if (heap) {
            for (int k = 0; k < 4; k++) heap_args[k] = args[k];
            heap_args[4] = (uint32_t)ctx->r31 - (base - K0);
            heap_check(rdram, r.fn, false);
        }
        static const uint32_t told = getenv("MPU_VM_CALLS") ? (uint32_t)strtoul(getenv("MPU_VM_CALLS"), nullptr, 16) : 0; // tests: every call of MP3's function there
        if (told && r.fn == told) fprintf(stderr, "[calls] %08X %08X %08X %08X from %08X\n", (uint32_t)a[0], (uint32_t)a[1], (uint32_t)a[2], (uint32_t)a[3], (uint32_t)ctx->r31 - (base - K0));
        get_function((int32_t)r.fn)(rdram, ctx);
        records_old = true;
        if (heap) heap_check(rdram, r.fn, true);
        mirror_out(rdram); // (what it was told to write into their variables: a player's new place)
        mirror_in(rdram, r.fn == 0x8004F010u || r.fn == 0x8004F074u);
        mark_scaled(rdram);
        if (how && world != 1.0f) {
            for (int k = 0; k < 4; k++) {
                const uint32_t h = how >> (k * 4) & 15;
                if (h == 1) {
                    for (int j = 0; j < held[k].n; j++) {
                        const uint32_t now = rd32(rdram, held[k].at[j]);
                        wr32(rdram, held[k].at[j], now == held[k].set[j] ? held[k].v[j] : mul(now, world));
                    }
                } else if (h == 2 && args[k]) {
                    for (int j = 0; j < 3; j++) {
                        const uint32_t p = args[k] + j * 4;
                        if (!is_scaled(p)) wr32(rdram, p, mul(rd32(rdram, p), world));
                    }
                }
            }
            if (how >> 16 & 1) ctx->f0.fl *= world;
        }
    }

    [[noreturn]] void bad(uint8_t* rdram, recomp_context* ctx, uint32_t pc, uint32_t op) {
        fprintf(stderr, "[ultimate-vm] unknown instruction %08X at %08X (game %d)\n", op, pc - base + K0, game);
        fflush(stderr);
        abort();
    }

    // MP1's scenes that read a loaded model file themselves (a path's points, the waves in a flag or a rainbow): what MP1
    // has at one place of its header, MP3 has at another. (at: a load's base register, imm: its offset.)
    int32_t model_field(uint8_t* rdram, uint32_t at, int32_t imm) {
        int32_t to;
        switch (imm) {
            case 0x6E: to = 0x14; break; // its points (3 x 16 bits), how many ...
            case 0x78: to = 0x50; break; // ... and where
            case 0x72: to = 0x18; break; // its corners, how many ...
            case 0x74: to = 0x1A; break;
            case 0x04: case 0x08: case 0x0C: case 0x10: to = imm + 0x3C; break; // ... as made, and each picture's own
            default: return imm;
        }
        if (game != 0 || mini || at - K0 >= 0x800000u) return imm;
        const uint32_t models = rd32(rdram, 0x800D03F8u);
        if (models - K0 >= 0x800000u) return imm;
        for (uint32_t k = 0; k < 128; k++) {
            if (rd32(rdram, models + k * 0xC0 + 0x64) == at) return to;
        }
        return imm;
    }

    // Whose controller an event of theirs on a board reads (mpu_online_pad_read): their lists of what is held and pressed.
    void board_pad(uint8_t* rdram, uint32_t a) {
        static const uint32_t lists[2][3] = { { 0x800F5460u, 0x800F338Cu, 0x800EDEB4u }, { 0x8010163Cu, 0x800FD410u, 0x800F9D24u } };
        static const uint32_t more[2][6] = { { 0x800F2CE2u, 0x800F33CCu, 0x800F544Cu, 0x800F3396u, 0x800EC6EAu, 0x800F2CF0u },
                                             { 0x800F6098u, 0x800FD434u, 0x80101504u, 0x800FC9E0u, 0x800F6098u, 0x800FD434u } };
        if (!in_window(a)) return;
        a = a - base + K0;
        for (uint32_t list : lists[game]) if (a - list < 8) return mpu_online_pad_read(rdram, (a - list) / 2);
        for (uint32_t list : more[game]) if (a - list < 8) return mpu_online_pad_read(rdram, (a - list) / 2);
    }
    void run(uint8_t* rdram, recomp_context* ctx, uint32_t pc) {
        game_thread = true;
        gpr* r = &ctx->r0;
        fpr* f = &ctx->f0;
        const gpr ra_was = ctx->r31;
        const uint32_t mark = EndMark;
        ctx->r31 = (gpr)(int32_t)mark;
        bool cond = (ctx->status_reg >> 23 & 1) != 0;
        cond = false;
        uint32_t next = pc + 4;
        const uint32_t lui_add = (base - K0) >> 16;
        mirror_in(rdram, true);
        mark_scaled(rdram);

#define FS(n) ((n) & 1 ? f[(n) - 1].u32h : f[n].u32l)
#define FF(n) (f[n].fl)
#define FD(n) (f[n].d)
        static const uint32_t watch = getenv("MPU_VM_WATCH") ? (uint32_t)strtoul(getenv("MPU_VM_WATCH"), nullptr, 16) : 0;
        static const bool sounds = getenv("MPU_LOG_SOUNDS") != nullptr; // tests: the effects MP1's minigames start
        while (true) {
            if (pc == mark) break;
            if (sounds && game == 0 && pc - base == 0x10C4C) fprintf(stderr, "[snd] %X\n", (int)(int16_t)r[4]);
            // A function of the image (or MP3's own, by a pointer): one of the table's is called instead.
            uint32_t i = rd32(rdram, pc);
            if (watch) { // (tests: MPU_VM_WATCH=address: who changes it)
                static uint32_t was = 0, from = 0;
                if (const uint32_t now = rd32(rdram, watch); now != was) {
                    fprintf(stderr, "[watch] %08X: %08X -> %08X by %08X, before %08X\n", watch, was, now, from - (base - K0), pc - (base - K0));
                    was = now;
                }
                from = pc;
            }
            if (i >> 25 == 63) i = pictures::hook(rdram, ctx, i & 0xFFFF);
            if (i >> 26 == 31) i = i & 0x100 ? who::at_place1(rdram, ctx, i & 0xFF) : who::at_place(rdram, ctx, i & 0xFFFF);
            const uint32_t at = pc;
            const int rs = i >> 21 & 31, rt = i >> 16 & 31, rd_ = i >> 11 & 31, sh = i >> 6 & 31;
            const int32_t imm = (int16_t)i;
            pc = next;
            next = pc + 4;
            uint32_t to = 0; // where a jump goes, after its delay slot
            bool skip = false;
#define W32(n, v) do { if (n) r[n] = (gpr)(int32_t)(v); } while (0)
#define LADDR (address(rdram, (uint32_t)((int32_t)r[rs] + model_field(rdram, (uint32_t)r[rs], imm)), at, (uint32_t)r[rs]))
#define ADDR (address(rdram, (uint32_t)((int32_t)r[rs] + imm), at, (uint32_t)r[rs]))
#define G(a) ((gpr)(int32_t)(a))
            switch (i >> 26) {
            case 0:
                switch (i & 63) {
                case 0: W32(rd_, (uint32_t)r[rt] << sh); break;
                case 2: W32(rd_, (uint32_t)r[rt] >> sh); break;
                case 3: W32(rd_, (int32_t)r[rt] >> sh); break;
                case 4: W32(rd_, (uint32_t)r[rt] << (r[rs] & 31)); break;
                case 6: W32(rd_, (uint32_t)r[rt] >> (r[rs] & 31)); break;
                case 7: W32(rd_, (int32_t)r[rt] >> (r[rs] & 31)); break;
                case 8: to = (uint32_t)r[rs]; break;
                case 9: to = (uint32_t)r[rs]; W32(rd_, at + 8); break;
                case 0xF: break; // sync
                case 0x10: if (rd_) r[rd_] = ctx->hi; break;
                case 0x11: ctx->hi = r[rs]; break;
                case 0x12: if (rd_) r[rd_] = ctx->lo; break;
                case 0x13: ctx->lo = r[rs]; break;
                case 0x18: { int64_t p = (int64_t)(int32_t)r[rs] * (int32_t)r[rt]; ctx->lo = (gpr)(int32_t)p; ctx->hi = (gpr)(int32_t)(p >> 32); break; }
                case 0x19: { uint64_t p = (uint64_t)(uint32_t)r[rs] * (uint32_t)r[rt]; ctx->lo = (gpr)(int32_t)p; ctx->hi = (gpr)(int32_t)(p >> 32); break; }
                case 0x1A: { int32_t x = (int32_t)r[rs], y = (int32_t)r[rt]; if (y && !(x == INT32_MIN && y == -1)) { ctx->lo = (gpr)(int32_t)(x / y); ctx->hi = (gpr)(int32_t)(x % y); } break; }
                case 0x1B: { uint32_t x = (uint32_t)r[rs], y = (uint32_t)r[rt]; if (y) { ctx->lo = (gpr)(int32_t)(x / y); ctx->hi = (gpr)(int32_t)(x % y); } break; }
                case 0x20: case 0x21: W32(rd_, (uint32_t)r[rs] + (uint32_t)r[rt]); break;
                case 0x22: case 0x23: W32(rd_, (uint32_t)r[rs] - (uint32_t)r[rt]); break;
                case 0x24: if (rd_) r[rd_] = r[rs] & r[rt]; break;
                case 0x25: if (rd_) r[rd_] = r[rs] | r[rt]; break;
                case 0x26: if (rd_) r[rd_] = r[rs] ^ r[rt]; break;
                case 0x27: if (rd_) r[rd_] = ~(r[rs] | r[rt]); break;
                case 0x2A: if (rd_) r[rd_] = (int64_t)r[rs] < (int64_t)r[rt]; break;
                case 0x2B: if (rd_) r[rd_] = r[rs] < r[rt]; break;
                case 0xD: // break: the compiler's check of a division
                    fprintf(stderr, "[ultimate-vm] break at %08X\n", at - base + K0);
                    break;
                case 0x34: break; // teq, the same
                default: bad(rdram, ctx, at, i);
                }
                break;
            case 1: {
                const int32_t v = (int32_t)r[rs];
                const bool t = rt & 1 ? v >= 0 : v < 0;
                if (rt & 16) W32(31, at + 8);
                if (t) to = at + 4 + (imm << 2); else if (rt & 2) skip = true;
                break;
            }
            case 2: case 3: {
                const uint32_t j = K0 | (i & 0x3FFFFFF) << 2;
                const uint32_t t = j >= pictures::Natives ? j : win(j);
                if (i >> 26 == 3) W32(31, at + 8);
                to = t;
                // Tests: MPU_VM_ANSWER=<0/1> is what MP2's computers decide, whatever they'd think.
                static const char* const answer = getenv("MPU_VM_ANSWER");
                if (answer && game == 1 && t == win(0x80044800u)) {
                    W32(2, (uint32_t)atoi(answer));
                    to = at + 8;
                }
                break;
            }
            case 4: case 20: if (r[rs] == r[rt]) to = at + 4 + (imm << 2); else if (i >> 26 == 20) skip = true; break;
            case 5: case 21: if (r[rs] != r[rt]) to = at + 4 + (imm << 2); else if (i >> 26 == 21) skip = true; break;
            case 6: case 22: if ((int64_t)r[rs] <= 0) to = at + 4 + (imm << 2); else if (i >> 26 == 22) skip = true; break;
            case 7: case 23: if ((int64_t)r[rs] > 0) to = at + 4 + (imm << 2); else if (i >> 26 == 23) skip = true; break;
            case 8: case 9: W32(rt, (uint32_t)r[rs] + imm); break;
            case 10: if (rt) r[rt] = (int64_t)r[rs] < (int64_t)imm; break;
            case 11: if (rt) r[rt] = r[rs] < (gpr)(int64_t)imm; break;
            case 12: if (rt) r[rt] = r[rs] & (i & 0xFFFF); break;
            case 13: if (rt) r[rt] = r[rs] | (i & 0xFFFF); break;
            case 14: if (rt) r[rt] = r[rs] ^ (i & 0xFFFF); break;
            case 15: { // lui: the upper half of an address in the game's RAM is the window's
                uint32_t h = i & 0xFFFF;
                if (h >= 0x8000 && h < 0x8040) {
                    uint32_t kind = rs; // (nothing in the processor's own: what it is, once found out)
                    if (kind == 0) pictures::learnt(rdram, at, i | (kind = is_address(rdram, at, rt, h) ? 1 : 2) << 21);
                    if (kind == 1) h += lui_add;
                }
                W32(rt, h << 16);
                break;
            }
            case 16: bad(rdram, ctx, at, i);
            case 17: {
                const int fmt = rs, ft = rt, fs = rd_, fd = sh;
                if (fmt == 0) { W32(rt, FS(fs)); break; }
                if (fmt == 4) { FS(fs) = (uint32_t)r[rt]; break; }
                if (fmt == 2) { W32(rt, get_cop1_cs()); break; }
                if (fmt == 6) { set_cop1_cs((uint32_t)r[rt]); break; }
                if (fmt == 8) {
                    const bool t = ((rt & 1) != 0) == cond;
                    if (t) to = at + 4 + (imm << 2); else if (rt & 2) skip = true;
                    break;
                }
                const int fn = i & 63;
                if (fmt == 16) {
                    switch (fn) {
                    case 0: FF(fd) = FF(fs) + FF(ft); break;
                    case 1: FF(fd) = FF(fs) - FF(ft); break;
                    case 2: FF(fd) = FF(fs) * FF(ft); break;
                    case 3: FF(fd) = FF(fs) / FF(ft); break;
                    case 4: FF(fd) = sqrtf(FF(fs)); break;
                    case 5: FF(fd) = fabsf(FF(fs)); break;
                    case 6: FF(fd) = FF(fs); break;
                    case 7: FF(fd) = -FF(fs); break;
                    case 0xC: FS(fd) = (uint32_t)CVT_W_S(FF(fs)); break;
                    case 0xD: FS(fd) = (uint32_t)TRUNC_W_S(FF(fs)); break;
                    case 0xE: FS(fd) = (uint32_t)TRUNC_W_S(ceilf(FF(fs))); break;
                    case 0xF: FS(fd) = (uint32_t)TRUNC_W_S(floorf(FF(fs))); break;
                    case 0x21: FD(fd) = FF(fs); break;
                    case 0x24: FS(fd) = (uint32_t)CVT_W_S(FF(fs)); break;
                    case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37:
                    case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F: {
                        const auto a = FF(fs), b = FF(ft);
                        cond = ((fn & 4) && a < b) || ((fn & 2) && a == b) || ((fn & 1) && (std::isnan(a) || std::isnan(b)));
                        break;
                    }
                    default: bad(rdram, ctx, at, i);
                    }
                } else if (fmt == 17) {
                    switch (fn) {
                    case 0: FD(fd) = FD(fs) + FD(ft); break;
                    case 1: FD(fd) = FD(fs) - FD(ft); break;
                    case 2: FD(fd) = FD(fs) * FD(ft); break;
                    case 3: FD(fd) = FD(fs) / FD(ft); break;
                    case 4: FD(fd) = sqrt(FD(fs)); break;
                    case 5: FD(fd) = fabs(FD(fs)); break;
                    case 6: FD(fd) = FD(fs); break;
                    case 7: FD(fd) = -FD(fs); break;
                    case 0xC: FS(fd) = (uint32_t)CVT_W_D(FD(fs)); break;
                    case 0xD: FS(fd) = (uint32_t)TRUNC_W_D(FD(fs)); break;
                    case 0xE: FS(fd) = (uint32_t)TRUNC_W_D(ceil(FD(fs))); break;
                    case 0xF: FS(fd) = (uint32_t)TRUNC_W_D(floor(FD(fs))); break;
                    case 0x20: FF(fd) = (float)FD(fs); break;
                    case 0x24: FS(fd) = (uint32_t)CVT_W_D(FD(fs)); break;
                    case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37:
                    case 0x38: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x3E: case 0x3F: {
                        const auto a = FD(fs), b = FD(ft);
                        cond = ((fn & 4) && a < b) || ((fn & 2) && a == b) || ((fn & 1) && (std::isnan(a) || std::isnan(b)));
                        break;
                    }
                    default: bad(rdram, ctx, at, i);
                    }
                } else if (fmt == 20) {
                    const int32_t v = (int32_t)FS(fs);
                    if (fn == 0x20) FF(fd) = (float)v; else if (fn == 0x21) FD(fd) = (double)v; else bad(rdram, ctx, at, i);
                } else bad(rdram, ctx, at, i);
                break;
            }
            case 0x20: { const uint32_t a = LADDR; const int32_t v = MEM_B(0, G(a)); if (game >= 0) whose_read(rdram, a); W32(rt, v); break; }
            case 0x21: { const uint32_t a = LADDR; const int32_t v = narrow == Floats ? (int16_t)rdf(rdram, a) : narrow ? (MEM_BU(0, G(a)) == 0xFF ? -1 : MEM_BU(0, G(a))) : MEM_H(0, G(a)); W32(rt, v);
                // MP1's smoke asks its pictures' file whether they are grey (1 palette): MP3 keeps 0 there for those, as they have none
                if (v == 0 && game == 0 && (at - base + K0 == 0x800218F8u || at - base + K0 == 0x80021648u) && MEM_W(0x10, G(a)) == 0 && (MEM_H(2, G(a)) & 0xFF) < 9) W32(rt, 1);
                break; }
            case 0x24: {
                const uint32_t a = LADDR;
                uint32_t v = MEM_BU(0, G(a));
                whose_read(rdram, a);
                // Whose character was asked for last, as it really is (patches: vm_insert's names).
                if (game == 0 && a - win(0x800F32B4u) < 4 * 0x30 && (a - win(0x800F32B4u)) % 0x30 == 0) {
                    asked(rdram, base, MEM_BU(0, G(Mp3Players + (a - win(0x800F32B4u)) / 0x30 * 0x38 + 3)));
                    if (mini) who::looked_up(rdram, (a - win(0x800F32B4u)) / 0x30);
                    const int c = chance_chr(rdram, at, (a - win(0x800F32B4u)) / 0x30);
                    if (c >= 0) v = (uint32_t)c;
                }
                if (game == 1 && a - win(0x800FD2C4u) < 4 * 0x34 && (a - win(0x800FD2C4u)) % 0x34 == 0) {
                    asked(rdram, base, MEM_BU(0, G(Mp3Players + (a - win(0x800FD2C4u)) / 0x34 * 0x38 + 3)));
                    if (mini) who::looked_up(rdram, (a - win(0x800FD2C4u)) / 0x34);
                    const int c = chance_chr(rdram, at, (a - win(0x800FD2C4u)) / 0x34);
                    if (c >= 0) v = (uint32_t)c;
                }
                W32(rt, v);
                break;
            }
            case 0x25: {
                if (!mini) board_pad(rdram, (uint32_t)r[rs] + imm);
                const uint32_t a = LADDR, v = narrow == Floats ? (uint16_t)(int16_t)rdf(rdram, a) : narrow ? (MEM_BU(0, G(a)) == 0xFF ? 0xFFFF : MEM_BU(0, G(a))) : MEM_HU(0, G(a));
                // MP2's maker of a player's model (0x8000C6FC, the player in s3): it doesn't ask whose, the caller did.
                if (game == 1 && at >= win(0x8000C6FCu) && at < win(0x8000C740u)) mpu_character_read(rdram, r[19] & 3), asked(rdram, base, MEM_BU((r[19] & 3) * 0x38 + 3, G(Mp3Players)));
                W32(rt, v);
                break;
            }
            case 0x22: if (rt) r[rt] = do_lwl(rdram, r[rt], (gpr)(int64_t)imm, r[rs]); break;
            case 0x26: if (rt) r[rt] = do_lwr(rdram, r[rt], (gpr)(int64_t)imm, r[rs]); break;
            case 0x23: { const uint32_t a = LADDR + (imm == 0xC && at - win(0x80200000u) < 0x100000u && pictures::group(rdram, (uint32_t)r[rs]) ? 4 : 0); uint32_t v = rd32(rdram, a); if (is_scaled(a)) v = mul(v, world); 
                if (mini && imm == (game == 0 ? 0xD0 : 0xB4)) if (const int m = model_of(rdram, (uint32_t)r[rs]); m >= 0) v = Faces + m * FacesSize;
                if (mini && imm == (game == 0 ? 0xA8 : 0x8C)) if (const int m = model_of(rdram, (uint32_t)r[rs]); m >= 0) v = Materials + m * MaterialsSize;
                W32(rt, v); break; }
            case 0x31: { const uint32_t a = ADDR; uint32_t v = rd32(rdram, a); if (is_scaled(a)) v = mul(v, world); FS(rt) = v; break; }
            case 0x28: MEM_B(0, G(ADDR)) = (int8_t)r[rt]; break;
            case 0x29: { const uint32_t a = ADDR; if (narrow == Floats) { const float x = (int16_t)r[rt]; uint32_t b; memcpy(&b, &x, 4); wr32(rdram, a, b); } else if (narrow) MEM_B(0, G(a)) = (int8_t)r[rt]; else MEM_H(0, G(a)) = (int16_t)r[rt]; break; }
            case 0x2A: do_swl(rdram, (gpr)(int64_t)imm, r[rs], r[rt]); break;
            case 0x2E: do_swr(rdram, (gpr)(int64_t)imm, r[rs], r[rt]); break;
            case 0x2B: { const uint32_t a = ADDR; uint32_t v = (uint32_t)r[rt]; if (is_scaled(a)) v = mul(v, 1.0f / world); wr32(rdram, a, v); break; }
            case 0x39: { const uint32_t a = ADDR; uint32_t v = FS(rt); if (is_scaled(a)) v = mul(v, 1.0f / world); wr32(rdram, a, v); break; }
            case 0x35: { const uint32_t a = ADDR; f[rt].u64 = (uint64_t)rd32(rdram, a) << 32 | rd32(rdram, a + 4); break; }
            case 0x3D: { const uint32_t a = ADDR; wr32(rdram, a, (uint32_t)(f[rt].u64 >> 32)); wr32(rdram, a + 4, (uint32_t)f[rt].u64); break; }
            case 0x37: { const uint32_t a = ADDR; if (rt) r[rt] = (uint64_t)rd32(rdram, a) << 32 | rd32(rdram, a + 4); break; }
            case 0x3F: { const uint32_t a = ADDR; wr32(rdram, a, (uint32_t)(r[rt] >> 32)); wr32(rdram, a + 4, (uint32_t)r[rt]); break; }
            case 0x2F: break; // cache
            default: bad(rdram, ctx, at, i);
            }
            if (skip) { pc = next; next = pc + 4; }
            if (!to) {
                // The delay slot's instruction has run (pc is a jump's target now): is that a function of the table?
                if (redirects.empty()) continue;
                Redirect via;
                if (in_window(pc)) via = redirects[(pc - base) >> 2];
                else if (pc != mark) via = { pc, 0 }; // MP3's own, by a pointer
                if (!via.fn) continue;
                const uint32_t back = (uint32_t)ctx->r31;
                if (trace) fprintf(stderr, "[ultimate-vm] %08X calls %08X -> %08X (%08X %08X %08X %08X)\n", back - 8 - base + K0, pc - base + K0, via.fn,
                    (uint32_t)ctx->r4, (uint32_t)ctx->r5, (uint32_t)ctx->r6, (uint32_t)ctx->r7);
                called_s0 = (int32_t)ctx->r16;
                call_out(rdram, ctx, via);
                ctx->r31 = (gpr)(int32_t)back;
                pc = resume_at ? win(resume_at) : back;
                resume_at = 0;
                next = pc + 4;
            } else {
                next = to;
            }
        }
        mirror_out(rdram);
        ctx->r31 = ra_was;
    }

    void entered(uint8_t* rdram, recomp_context* ctx) {
        const bool was = drawing;
        drawing = (uint32_t)ctx->r4 == 0x800D1FF4u && (uint32_t)ctx->r5 == rd32(rdram, 0x800D0444u); // (MP3's func_8001BD24)
        run(rdram, ctx, entry_at);
        drawing = was;
    }
    // A pointer to one of the image's functions that the table has (a Vec copy given to MP3's code, say).
    void out_there(uint8_t* rdram, recomp_context* ctx) {
        call_out(rdram, ctx, redirects[(entry_at - base) >> 2]);
    }
}

namespace {
// The picture of MP1's and MP2's minigames in a window wider than 4:3, and its seams: what their recomps' own patches do
// (engines/mp1|mp2/patches), run in the window too, with their hooks (tools/gen_vm_patches.py).
namespace pictures {
    struct Patch { int overlay; uint32_t was, now; };
    struct Hook { int overlay; uint32_t at; void (*fn)(uint8_t*, recomp_context*); };
    struct Set {
        std::span<const uint32_t> words, pointers;
        uint32_t bss_end;
        std::span<recomp_func_t* const> natives;
        std::span<const Patch> patches;
        std::span<const Hook> hooks;
        uint32_t overlay, zoomed, unzoomed, centre, margin, split, split_cut, stacked, wider, closer;
    };
    std::vector<uint32_t> was; // the instructions under the hooks
    std::vector<std::pair<uint32_t, uint32_t>> undo; // the game's program as it was, when the minigame is over
    bool on = false;

    void patch(uint8_t* rdram, uint32_t fn, recomp_context* ctx) {
        mirror_out(rdram);
        run(rdram, ctx, win(fn));
    }
    int32_t guest_place(uint8_t* rdram, uint32_t at, uint32_t from) {
        const auto as = narrow;
        const uint32_t a = address(rdram, at, base, from);
        narrow = as;
        return (int32_t)(a - K0);
    }
#pragma push_macro("MEM_W")
#pragma push_macro("MEM_H")
#pragma push_macro("MEM_HU")
#pragma push_macro("MEM_B")
#pragma push_macro("MEM_BU")
#undef MEM_W
#undef MEM_H
#undef MEM_HU
#undef MEM_B
#undef MEM_BU
#define PLACE(off, reg) guest_place(rdram, (uint32_t)((reg) + (off)), (uint32_t)(reg))
#define MEM_W(off, reg) (*(int32_t*)(rdram + PLACE(off, reg)))
#define MEM_H(off, reg) (*(int16_t*)(rdram + (PLACE(off, reg) ^ 2)))
#define MEM_HU(off, reg) (*(uint16_t*)(rdram + (PLACE(off, reg) ^ 2)))
#define MEM_B(off, reg) (*(int8_t*)(rdram + (PLACE(off, reg) ^ 3)))
#define MEM_BU(off, reg) (*(uint8_t*)(rdram + (PLACE(off, reg) ^ 3)))
#define HERE(a) ((gpr)(int32_t)real(win(a)))
    // A player's name as text: Waluigi's or Daisy's, or the one the game has (`his`; ultimate_vm.c, sWideNames).
    gpr wide_name(uint8_t* rdram, int player, gpr his) {
        const int chr = MEM_BU(player * 0x38 + 3, (gpr)(int32_t)0x800D1108) & 7;
        return chr < 6 ? his : (gpr)(int32_t)rd32(rdram, rd32(rdram, base + 0x2F0068u) + (chr - 6) * 4);
    }
    // Where a part of a model is among the frame's drawn ones, and the matrix it was just drawn with, for a game that draws the
    // part again itself (MP1's Crane Game: the crane's shadow on what lies under it, and the captive's glow). MP1 has them by
    // the part's number, MP3 by a list of each layer's of the frame (as its func_8001B0B4 finds one: 0x60, 0x1D).
    int32_t part_place(uint8_t* rdram, gpr file, gpr part) {
        const uint32_t f = (uint32_t)file, at = rd32(rdram, f + 0x60) + (uint32_t)part * 0x68;
        const uint32_t list = rd32(rdram, 0x800D2070u + (rd32(rdram, f) >> 24) * 4);
        if (at - K0 >= 0x800000u || list - K0 >= 0x800000u) return -1;
        return (int16_t)(rd32(rdram, list + (rd32(rdram, at + 0x1C) >> 16 & 0xFF) * 8) & 0xFFFF);
    }
    gpr part_matrix(uint8_t* rdram, gpr file, gpr part) {
        const uint32_t drawn = rd32(rdram, 0x800CC0BCu);
        const int32_t place = part_place(rdram, file, part);
        if (place < 0 || drawn - K0 >= 0x800000u) return (gpr)(int32_t)K0;
        return (gpr)(int32_t)rd32(rdram, drawn + place * 0x58 + 0x44);
    }
    // Bobsled Run's flag (0x800FFAD8), its two sleds (0x800FFADA) and each one's two heads, 14 and 4 pixels right of it, on
    // its bar between the two views (hud.cpp).
    void bobsled_riders(uint8_t* rdram) {
        auto on = [&](uint32_t id, int aside) { mp_hud_bar_rider(rdram, (int16_t)(rd32(rdram, win(id & ~3u)) >> (id & 2 ? 0 : 16)), (gpr)(int32_t)MEM_W(0, HERE(0x800ED60C)), (gpr)(int32_t)0x800CDD70, 0x10, aside); };
        on(0x800FFAD8u, 0);
        for (uint32_t k = 0; k < 2; k++) {
            on(0x800FFADAu + k * 2, 0);
            on(0x800FF2A8u + k * 0x48 + 0x24, 14);
            on(0x800FF2A8u + k * 0x48 + 0x26, 4);
        }
    }
    namespace mp1 {
#include "vm_patches_mp1.inl"
        const Set set = { words, pointers, bss_end, natives, patches, hooks, at_widescreen_overlay, at_scene_zoomed, at_scene_unzoomed,
            at_scene_centre, at_scene_margin, at_scene_split, at_scene_split_cut, at_scene_stacked, at_scene_wider, at_scene_closer };
    }
    namespace mp2 {
#include "vm_patches_mp2.inl"
        const Set set = { words, pointers, bss_end, natives, patches, hooks, at_widescreen_overlay, at_scene_zoomed, at_scene_unzoomed,
            at_scene_centre, at_scene_margin, at_scene_split, at_scene_split_cut, at_scene_stacked, at_scene_wider, at_scene_closer };
    }
#undef HERE
#undef PLACE
#pragma pop_macro("MEM_W")
#pragma pop_macro("MEM_H")
#pragma pop_macro("MEM_HU")
#pragma pop_macro("MEM_B")
#pragma pop_macro("MEM_BU")
    const Set& mine() { return game == 0 ? mp1::set : mp2::set; }

    uint32_t hook(uint8_t* rdram, recomp_context* ctx, uint32_t n) {
        static const bool told = getenv("MPU_VM_HOOKS") != nullptr; // tests: which hooks a scene reaches
        if (told) {
            static std::vector<uint32_t> seen;
            seen.resize(std::max<size_t>(seen.size(), n + 1));
            if (seen[n]++ == 0) fprintf(stderr, "[ultimate-vm] hook %08X\n", mine().hooks[n].at);
        }
        mine().hooks[n].fn(rdram, ctx);
        return was[n];
    }
    // An instruction `run` has marked: in its place, or where the hook on it keeps it.
    void learnt(uint8_t* rdram, uint32_t at, uint32_t i) {
        const uint32_t now = rd32(rdram, at);
        if (now >> 25 == 63) was[now & 0xFFFF] = i;
        else if (now >> 26 != 31) wr32(rdram, at, i);
    }
    void put(uint8_t* rdram, int overlay) {
        const Set& s = mine();
        auto write = [&](uint32_t a, uint32_t v) {
            if (overlay < 0) undo.emplace_back(win(a), rd32(rdram, win(a)));
            wr32(rdram, win(a), v);
        };
        for (const Patch& p : s.patches) if (p.overlay == overlay) {
            write(p.was, 0x08000000u | (p.now >> 2 & 0x3FFFFFFu)); // j
            write(p.was + 4, 0);
        }
        for (uint32_t n = 0; n < s.hooks.size(); n++) if (s.hooks[n].overlay == overlay) {
            was[n] = rd32(rdram, win(s.hooks[n].at));
            write(s.hooks[n].at, 0x7E000000u | n);
        }
    }
    void end(uint8_t* rdram) {
        for (size_t k = undo.size(); k-- > 0;) wr32(rdram, undo[k].first, undo[k].second);
        undo.clear();
        on = false;
    }
    void begin(uint8_t* rdram) {
        static const bool off = getenv("MPU_NO_PICTURES") != nullptr; // tests
        if (off) return;
        const Set& s = mine();
        for (uint32_t k = 0; k < s.words.size(); k++) wr32(rdram, win(0x80200000u) + k * 4, s.words[k]);
        for (uint32_t k : s.pointers) if (k < s.words.size()) wr32(rdram, win(0x80200000u) + k * 4, win(s.words[k]));
        memset(rdram + (win(0x80300000u) - K0), 0, s.bss_end - 0x80300000u);
        was.assign(s.hooks.size(), 0);
        put(rdram, -1);
        on = true;
    }
    // A scene's overlay is in the window.
    void scene(uint8_t* rdram, recomp_context* ctx, uint32_t overlay) {
        if (!on) return;
        put(rdram, (int)overlay);
        recomp_context c = *ctx;
        c.r4 = (gpr)(int32_t)overlay;
        patch(rdram, mine().overlay, &c);
    }
}

}

// What those patches do from the engine's own drawing, which is MP3's here (us.toml's hooks; what: 0 a model queued, its
// file; 1 a sprite about to be drawn, the list's pointer and the sprite; 2 the same once the display's own start has
// measured it; 3 drawn; 4 a model file read, its number and the model).
void mp_models_carried(bool carried); // model_ids.cpp
extern "C" void mp_hud_sprite_box(uint8_t*, float, float);
// Slot Machine's opening is dark but for two spots: a black picture as large as the screen, their two holes cut in it anew
// each frame (its group's number at 0x800FFA32), drawn through a matrix, so in the 4:3 middle, where the spots are. It goes on to
// the sides here by its corners: moved out with their place in the picture, past whose edges its last texels, dark, go on.
extern "C" void mp_aspect_ratio(uint8_t* rdram, recomp_context* ctx);
static bool slot_sprite(uint8_t* rdram, uint32_t group_at, uint32_t count, gpr sprite) {
    if (game != 0 || scene_overlay != 0x02) return false;
    const uint32_t two = rd32(rdram, win(group_at & ~3u)), n = group_at & 2 ? two & 0xFFFF : two >> 16;
    const uint32_t group = n < 256 ? rd32(rdram, 0x800CDD70u + n * 4) : 0;
    for (uint32_t k = 0; group - K0 < 0x800000u && k < count; k++) if (rd32(rdram, group + 0x10 + k * 4) == (uint32_t)sprite) return true;
    return false;
}
static bool slot_shade(uint8_t* rdram, gpr sprite) { return slot_sprite(rdram, 0x800FFA32u, 1, sprite); }
static int past_sides(uint8_t* rdram) { // how far the window goes on past 4:3's sides, in the screen's pixels
    recomp_context c{};
    mp_aspect_ratio(rdram, &c);
    return std::min(160, (int)(120.0f * c.f0.fl - 160.0f) + 2);
}
// The shade either side of the beam (0x800FFA2E's two, a column each drawn 122 times as wide): the edge past 4:3's side goes on
// past the window's, the beam's stays (engines/mp1/patches/widescreen.c's widescreen_slot_dark_start, on MP3's sprites).
static void slot_beam_shade(uint8_t* rdram, uint32_t sprite, bool start) {
    static uint32_t of = 0, x_was = 0, scale_was = 0;
    if (!start) {
        if (of) wr32(rdram, of + 4, x_was), wr32(rdram, of + 0x18, scale_was);
        of = 0;
        return;
    }
    of = 0;
    const int out = past_sides(rdram);
    if (out <= 2 || !slot_sprite(rdram, 0x800FFA2Eu, 2, (gpr)(int32_t)sprite)) return;
    auto get = [&](uint32_t o) { float f; const uint32_t w = rd32(rdram, sprite + o); memcpy(&f, &w, 4); return f; };
    auto set = [&](uint32_t o, float f) { uint32_t w; memcpy(&w, &f, 4); wr32(rdram, sprite + o, w); };
    const float x = get(4), scale = get(0x18), width = 2 * scale;
    const bool right = x + width / 2 >= 320 && x - width / 2 > 0, left = x - width / 2 <= 0 && x + width / 2 < 320;
    if (width <= 0 || width >= 320 || !(right || left)) return;
    of = sprite, x_was = rd32(rdram, sprite + 4), scale_was = rd32(rdram, sprite + 0x18);
    set(4, x + (right ? out : -out) / 2.0f);
    set(0x18, scale * (width + out) / width);
}
static void slot_shade_out(uint8_t* rdram, uint32_t at, uint32_t end) {
    const int out = past_sides(rdram);
    if (out <= 2) return;
    for (; at < end; at += 8) {
        const uint32_t w = rd32(rdram, at);
        if (w >> 24 != 0x01) continue;
        for (uint32_t v = rd32(rdram, at + 4), n = w >> 12 & 0xFF; n > 0; n--, v += 16) {
            const uint32_t xy = rd32(rdram, v), st = rd32(rdram, v + 8);
            const int by = xy >> 16 == 0 ? -out : xy >> 16 == 320 ? out : 0;
            wr32(rdram, v, (uint32_t)((int)(int16_t)(xy >> 16) + by) << 16 | (xy & 0xFFFF));
            wr32(rdram, v + 8, (uint32_t)((int)(int16_t)(st >> 16) + by * 64) << 16 | (st & 0xFFFF));
        }
    }
}
extern "C" void mpu_vm_picture_at(uint8_t* rdram, recomp_context* ctx, int what, gpr a, gpr b) {
    using namespace pictures;
    if (!on || !mini) return;
    auto call = [&](uint32_t fn, gpr x, gpr y) {
        if (!fn) return;
        recomp_context c = *ctx;
        c.r4 = x;
        c.r5 = y;
        patch(rdram, fn, &c);
    };
    if (game == 1) {
        if (what == 0 && (scene_overlay == 0x01 || scene_overlay == 0x38)) call(mp2::fn_widescreen_model_queued, a, 0);
        if (scene_overlay != 0x2B) return;
        if (what == 1) call(mp2::fn_sea_filter_sprite, a, b);
        if (what == 3) call(mp2::fn_sea_filter_sprite_drawn, a, 0);
        return;
    }
    if (what == 4) {
        call(mp1::fn_widescreen_form_file, a, 0);
        call(mp1::fn_widescreen_form_loaded, b, 0);
    }
    if (what == 1 && (MEM_W(0x24, b) & 0x30000) == 0x10000) { // (drawn in a box of its own: Desert Dash's skies)
        mp_hud_sprite_box(rdram, (float)MEM_H(0x3C, b), (float)MEM_H(0x40, b));
    }
    if (scene_overlay != 0x02) return; // Slot Machine's shade
    static uint32_t shade_from = 0;
    if (what == 1) shade_from = slot_shade(rdram, b) ? rd32(rdram, (uint32_t)a) : 0;
    if (what == 3 && shade_from) slot_shade_out(rdram, shade_from, rd32(rdram, (uint32_t)a));
    if (what == 2) slot_beam_shade(rdram, (uint32_t)b, true);
    if (what == 3) slot_beam_shade(rdram, 0, false);
}
// What the HUD is told of a sprite (us.toml, func_800579E4_main), in a minigame of theirs as their own engines tell it: not
// how much larger than its picture it is drawn, nor where, by which it keeps some of MP3's to 4:3 (Piranha's Pursuit's jungle and
// Dungeon Dash's haze were kept so); MP1's say what they are made of, MP2's which are behind the 3D. 1 or 2: MP1's or MP2's.
extern "C" void mp_hud_sprite_texels(uint8_t*, gpr, int32_t);
extern "C" void mp_hud_sprite_groups(uint8_t*, gpr, int32_t, int32_t);
extern "C" void mp_hud_sprite_behind(uint8_t*, int32_t);
// Whether a minigame of MP1 or MP2 is on (us.toml's omMain hook).
extern "C" int mpu_vm_minigame_on(void) { return mini; }
extern "C" int mpu_vm_hud_own(void) { return mini && pictures::on; }
extern "C" int mpu_vm_sprites(uint8_t* rdram, recomp_context* ctx, gpr sprite) {
    if (!mpu_vm_hud_own()) return 0;
    const gpr data = (gpr)MEM_W(0x84, sprite), frame = (gpr)MEM_W(0, data) + MEM_H(0x90, sprite) * 12;
    if (game == 1) {
        recomp_context piece = *ctx; // (or a piece of a zoomed scene's picture drawn over the 3D: Speed Hockey)
        piece.r4 = (gpr)MEM_W(0x24, sprite);
        pictures::patch(rdram, pictures::mp2::fn_widescreen_scene_piece, &piece);
        mp_hud_sprite_behind(rdram, (MEM_W(0x24, sprite) & 0x4000) != 0 || piece.r2 != 0);
        return 2;
    }
    if (slot_shade(rdram, sprite)) return 1; // (all dark at first, it was taken for a window's tint and cut to nothing after)
    mp_hud_sprite_texels(rdram, (gpr)MEM_W(0, frame), MEM_HU(4, frame) * MEM_HU(6, frame) / 2);
    mp_hud_sprite_groups(rdram, (gpr)(int32_t)0x800CDD70, 256, 0x10);
    return 1;
}
extern "C" void mpu_vm_model_read(uint8_t* rdram, recomp_context* ctx) { // (id, model), from patches/ultimate_vm.c
    records_old = true; // (its file is new)
    mpu_vm_picture_at(rdram, ctx, 4, ctx->r4, ctx->r5);
}

// (Handcar Havoc's halves, 16 short of the middle, as a split screen's: its own engine left their width to how the frame fell into passes.)
// mpu_vm_clock(u32* refreshes): their count of screen refreshes, which real time moves on, is this one instead, counted by the
// game's frames (patches/frame_facts.c): the same on every computer of a match. Answers whether one is on.
static uint32_t clock_at = 0;
// Tests (MPU_VM_HASH=1): each frame's fingerprints of the window by 16 KB, those that changed, to hold two copies of a match
// against each other (tmp/pyt/vmh.py).
// MPU_DUMP_CLOCK=n,n..: RDRAM (byte order put right) into MPU_DUMP_RAM's folder at those counts since a minigame began.
static void dump_at(uint8_t* rdram) {
    static const char* const when = getenv("MPU_DUMP_CLOCK"), * const dir = getenv("MPU_DUMP_RAM");
    if (!when || !dir || clock_at == 0) return;
    static std::vector<bool> done(64);
    const int now = (int)rd32(rdram, clock_at);
    int k = 0;
    for (const char* p = when; p && k < 64; p = strchr(p, ','), k++) {
        if (*p == ',') p++;
        if (done[k] || now < atoi(p)) continue;
        done[k] = true;
        std::vector<uint8_t> ram(0x2000000);
        for (uint32_t a = 0; a < ram.size(); a++) ram[a] = rdram[a ^ 3];
        if (FILE* f = fopen((std::string(dir) + "/clock_" + std::to_string(k) + ".bin").c_str(), "wb")) { fwrite(ram.data(), 1, ram.size(), f); fclose(f); }
        // Theirs, as own_N.bin.
        if (base) for (uint32_t a = 0; a < 0x800000u; a++) ram[a] = rdram[(base - K0 + a) ^ 3];
        if (FILE* f = base ? fopen((std::string(dir) + "/own_" + std::to_string(k) + ".bin").c_str(), "wb") : nullptr) { fwrite(ram.data(), 1, 0x800000, f); fclose(f); }
    }
}
// MPU_LOG_MODELS=1: each frame's models that move, to stderr: number, movement and the next, their times, how far blended,
// and the first bone's turn and place.
static void log_models(uint8_t* rdram) {
    static const bool on = getenv("MPU_LOG_MODELS") != nullptr;
    if (!on || clock_at == 0) return;
    static uint32_t was = 0;
    const uint32_t now = rd32(rdram, clock_at);
    if (now == was) return;
    was = now;
    const uint32_t models = rd32(rdram, 0x800D03F8u);
    const auto f = [&](uint32_t a) { const uint32_t v = rd32(rdram, a); float x; memcpy(&x, &v, 4); return x; };
    for (int k = 0; k < 128; k++) {
        const uint32_t m = models + k * 0xC0, form = rd32(rdram, m + 0x64);
        if (form == 0 || (rd32(rdram, m) >> 8 & 0xFF) == 0xFF) continue;
        const uint32_t bones = rd32(rdram, form + 0x80);
        fprintf(stderr, "[model] %u %d: %08X %08X t %.1f %.1f b %.2f", now, k, rd32(rdram, m), rd32(rdram, m + 4), f(m + 0x40), f(m + 0x4C), f(m + 0x54));
        for (int b = 0; b < 3 && bones >= 0x80000000u && bones < 0x80800000u; b++) {
            const uint32_t q = bones + b * 0x98;
            for (int g = 0; g < 2; g++) { fprintf(stderr, g ? " <" : " |"); for (int i = 0; i < 3; i++) fprintf(stderr, " %.0f", f(q + (g ? 0x34 : 0x10) + i * 4)); }
        }
        fprintf(stderr, "\n");
    }
}
static void hash_window(uint8_t* rdram) {
    dump_at(rdram);
    log_models(rdram);
    static const bool on = getenv("MPU_VM_HASH") != nullptr;
    if (!on || clock_at == 0) return;
    static uint32_t frame = 0; static uint32_t was[512];
    const uint32_t now = rd32(rdram, clock_at);
    if (now == frame) return;
    frame = now;
    std::string line;
    for (int k = 0; k < 512; k++) {
        const uint32_t* w = (const uint32_t*)(rdram + 0x1010000 + k * 0x4000);
        uint32_t h = 2166136261u;
        for (int i = 0; i < 0x1000; i++) h = (h ^ w[i]) * 16777619u;
        if (h == was[k]) continue;
        was[k] = h;
        char t[24]; snprintf(t, sizeof t, " %X:%08X", k, h); line += t;
    }
    fprintf(stderr, "[vmh] %u%s\n", now, line.c_str());
}
extern "C" void mpu_vm_clock(uint8_t* rdram, recomp_context* ctx) {
    clock_at = (uint32_t)ctx->r4;
    const uint32_t count = game == 0 ? 0x800F383Cu : 0x800FDC6Cu;
    for (uint32_t b = 0; b < 4 && !aliases.empty(); b++) aliases[count - AliasFrom + b] = (uint32_t)ctx->r4 + b;
    if (aliases.empty()) { // a board's scene: theirs is brought in with the rest (it stood still, so what ticks at most every 4 refreshes never did)
        const uint32_t theirs = win(count);
        if (std::none_of(mirrors.begin(), mirrors.end(), [&](const Mirror& m) { return m.theirs == theirs; })) add_mirror(count, 4, (uint32_t)ctx->r4, 4, false);
    }
    ctx->r2 = mp_netplay::playing();
#ifdef MP_ROLLBACK_PROOF
    ctx->r2 = 1; // (what is this computer's own in a match has to be so in its proof)
#endif
}
// mpu_vm_scene_view(int view[10]): how a scene of theirs is zoomed and cut, for the cameras (patches/widescreen.c): which game's (1 or 2,
// in v0 too; 0 none of them), the scene, then the floats zoomed, unzoomed, closer, wider and the ints centre, margin (or split | cut << 1 | stacked << 2).
static bool under_way = false; // the minigame is, or its rules (mpu_vm_records): not what comes after it, when its models are gone
extern "C" void mpu_vm_scene_view(uint8_t* rdram, recomp_context* ctx) {
    hash_window(rdram);
    const uint32_t to = (uint32_t)ctx->r4;
    ctx->r2 = 0;
    if (!mini || !pictures::on || !under_way) return; // (the results after Deep Sea Divers were zoomed as it was)
    if (game == 0) { // the stages carried on past their edges, as each camera is set up (engines/mp1/patches/widescreen.c, func_8001D658)
        recomp_context c = *ctx;
        pictures::patch(rdram, pictures::mp1::fn_widescreen_stage_copies_placed, &c);
    }
    const pictures::Set& s = pictures::mine();
    auto get = [&](uint32_t a, uint32_t none) { return a ? rd32(rdram, win(a)) : none; };
    const uint32_t v[8] = { scene_overlay, get(s.zoomed, 0), get(s.unzoomed, 0x3FAAAAABu), get(s.closer, 0x3F800000u), get(s.wider, 0x3F800000u), get(s.centre, 120),
        get(s.margin, 0), (get(s.split, 0) != 0 || (game == 1 && (scene_overlay == 0x1A || scene_overlay == 0x37))) | (get(s.split_cut, 0) != 0) << 1 | (get(s.stacked, 0) != 0) << 2 };
    for (int k = 0; k < 8; k++) wr32(rdram, to + k * 4, v[k]);
    static const bool say = getenv("MPU_LOG_VIEW") != nullptr;
    static uint32_t last[8];
    if (say && memcmp(last, v, sizeof v)) { memcpy(last, v, sizeof v); fprintf(stderr, "[view] %X %08X %08X %08X %08X %d %X %X\n", v[0], v[1], v[2], v[3], v[4], (int)v[5], v[6], v[7]); }
    ctx->r2 = game + 1;
}

// The runtime's get_function asks this for an address it doesn't know.
extern "C" recomp_func_t* (*recomp_other_function)(int32_t);
extern "C" recomp_func_t* mpu_vm_function(int32_t address) {
    const uint32_t a = (uint32_t)address;
    if (const uint32_t n = (a - pictures::Natives) / 4; pictures::on && n < pictures::mine().natives.size()) return pictures::mine().natives[n];
    if (!in_window(a)) return nullptr;
    entry_at = a;
    return redirects[(a - base) >> 2].fn ? out_there : entered;
}

static std::vector<uint8_t> kept[2]; // each game's program while the other's is in the window
// mpu_vm_s0(): what their code had in register s0 as it called one of ours (a page of rules: the player it is at).
extern "C" void mpu_vm_s0(uint8_t*, recomp_context* ctx) { ctx->r2 = (gpr)called_s0; }
// mpu_vm_resume(address): their code goes on there, not where it called; the last thing one of ours does before it returns.
extern "C" void mpu_vm_resume(uint8_t*, recomp_context* ctx) { resume_at = (uint32_t)ctx->r4; }
// mpu_vm_kept16(game, address): a variable of a game's own program (0 MP1's, 1 MP2's), whichever is in the window: Horror Land's night was
// read from Mario Party's program after a minigame of its, and the board came back by night for day.
extern "C" void mpu_vm_kept16(uint8_t* rdram, recomp_context* ctx) {
    const int g = (int)ctx->r4 & 1;
    const uint32_t at = (uint32_t)ctx->r5 - K0;
    int16_t v = 0;
    if (g == game && base) v = (int16_t)MEM_H(0, (gpr)(int32_t)(base + at));
    else if (at + 4 <= kept[g].size()) memcpy(&v, kept[g].data() + (at ^ 2), 2);
    ctx->r2 = (gpr)(int32_t)v;
}

// mpu_vm_open(game (1 MP1, 2 MP2), table { their address, function, how }, afresh): the game's program in the window,
// its variables as at power-on (afresh: again, for a new game). Its base address; 0 when there is no such ROM.
extern "C" void mpu_vm_open(uint8_t* rdram, recomp_context* ctx) {
    mpu_rb_once("a game's program");
    const int g = _arg<0, int32_t>(rdram, ctx) - 1;
    const uint32_t table = (uint32_t)ctx->r5;
    const bool afresh = ctx->r6 != 0;
    log_on = getenv("MPU_VM_LOG") != nullptr;
    trace = getenv("MPU_VM_TRACE") != nullptr;
    std::span<const uint8_t> rom = recomp::get_rom();
    if (getenv("MPU_NO_VM")) { ctx->r2 = 0; return; } // tests: the events by the helper programs, to compare
    if (g < 0 || g > 1 || rom.size() < RomAt[g] + 0x2000000u || rom[RomAt[g]] != 0x80) { ctx->r2 = 0; return; }
    if (!base) {
        uint8_t* m = (uint8_t*)recomp::alloc(rdram, WindowSize + 0x20000);
        if (!m) { ctx->r2 = 0; return; }
        base = (K0 + (uint32_t)(m - rdram) + 0xFFFFu) & ~0xFFFFu;
        scaled_map.assign(0x800000 / 4, 0);
        redirects.assign(WindowSize / 4, {});
        recomp_other_function = mpu_vm_function;
    }
    if (pictures::on) pictures::end(rdram);
    // The other game's program is kept as it was while this one's runs (a Chance Time of theirs on a board of the other's).
    if (g != game && game >= 0) kept[game].assign(rdram + (base - K0), rdram + (base - K0) + WindowSize);
    if (g != game && !afresh && !kept[g].empty()) {
        memcpy(rdram + (base - K0), kept[g].data(), WindowSize);
        game = g;
    } else if (g != game || afresh) {
        memset(rdram + (base - K0), 0, WindowSize);
        game = g;
        copy_rom(rdram, 0x1000, 0x80000400u, (g == 0 ? 0xCDA50u : 0xD57F0u) - 0x1000);
    }
    for (Redirect& r : redirects) r = {};
    overlay_redirects.clear();
    for (uint32_t t = table; rd32(rdram, t); t += 12) {
        const uint32_t theirs = rd32(rdram, t);
        if (theirs < K0) { // (its top byte: the overlay)
            overlay_redirects.push_back({ theirs >> 24, K0 | (theirs & 0xFFFFFFu), { rd32(rdram, t + 4), rd32(rdram, t + 8) } });
            continue;
        }
        if (theirs - K0 >= WindowSize || !rd32(rdram, t + 4)) { fprintf(stderr, "[ultimate-vm] table: %08X\n", theirs); continue; }
        redirects[(theirs - K0) >> 2] = { rd32(rdram, t + 4), rd32(rdram, t + 8) };
    }
    world = g == 0 ? 10.0f : 1.0f;
    mirrors.clear();
    aliases.clear();
    mini = false;
    if (g == 0) {
        who::put1(rdram, -1);
        for (int p = 0; p < 4; p++) {
            for (const Field& k : Mp1Player) add_mirror(0x800F32B0u + p * 0x30 + k.theirs, k.their_size, Mp3Players + p * 0x38 + k.mp3, k.mp3_size, k.out);
        }
        for (const Field& k : Mp1System) add_mirror(0x800ED5C0u + k.theirs, k.their_size, Mp3System + k.mp3, k.mp3_size, k.out);
        add_mirror(0x800F2B7Cu, 4, 0x800D03F8u, 4, false); // the 3D models: what MP1 has at n, MP3 has at n - 8
        mirrors.back().add = -8;
        add_mirror(0x800F37F0u, 1, 0x800D2008u, 1, false); // which picture's own corners are being made
        add_mirror(0x800ECDE0u, 4, 0x800CBB60u, 4, false); // the pictures standing in the 3D world (the same 0x24 bytes)
        add_mirror(0x800F3F40u, 4, 0x800D408Cu, 4, false); // the loaded pictures (MP1's smoke asks whether one is see-through)
        const size_t pads1 = mirrors.size();
        for (int p = 0; p < 4; p++) { // the pads: pressed, repeated, held, the ones before, the sticks
            add_mirror(0x800F5460u + p * 2, 2, 0x800D5558u + p * 2, 2, false);
            add_mirror(0x800F338Cu + p * 2, 2, 0x800D1244u + p * 2, 2, false);
            add_mirror(0x800EDEB4u + p * 2, 2, 0x800CDA7Cu + p * 2, 2, false);
            add_mirror(0x800ECE08u + p * 2, 2, 0x800CBB66u + p * 2, 2, false);
            add_mirror(0x800ECE14u + p, 1, 0x800CBB6Eu + p, 1, false);
            add_mirror(0x800F3843u + p, 1, 0x800D20A1u + p, 1, false);
            add_mirror(0x800F2CE2u + p * 2, 2, 0x800D056Au + p * 2, 2, false);
            add_mirror(0x800F33CCu + p * 2, 2, 0x800D1382u + p * 2, 2, false);
            // The same with the stick as the pad's arrows: held, before, pressed, repeated, and the wait between two (Thwomp's
            // toll and the results after a game go by them: the toll stayed at 1, START was never seen).
            static const uint32_t Arrows[][2] = {
                { 0x800F544Cu, 0x800D5546u }, { 0x800F3396u, 0x800D1350u }, { 0x800EC6EAu, 0x800C9520u }, { 0x800F2CF0u, 0x800D0590u }, { 0x800F32A4u, 0x800D10F8u },
            };
            for (const auto& a : Arrows) add_mirror(a[0] + p * 2, 2, a[1] + p * 2, 2, false);
        }
        for (size_t k = pads1; k < mirrors.size(); k++) mirrors[k].pad = true;
    }
    else {
        for (int p = 0; p < 5; p++) { // (the fifth is Bowser, who has a turn when he is on the board)
            for (const Field& k : Mp2Player) add_mirror(0x800FD2C0u + p * 0x34 + k.theirs, k.their_size, Mp3Players + p * 0x38 + k.mp3, k.mp3_size, k.out);
        }
        for (const Field& k : Mp2System) add_mirror(0x800F93A8u + k.theirs, k.their_size, Mp3System + k.mp3, k.mp3_size, k.out);
        add_mirror(0x800FC834u, 4, 0x800D03F8u, 4, false); // the 3D models
        add_mirror(0x800C9B80u, 4, 0x800A0550u, 4, false); // the cameras (what MP2 has at n, MP3 has at n + 4)
        mirrors.back().add = 4;
        add_mirror(0x800F920Cu, 4, 0x800CC69Cu, 4, false); // the windows ...
        add_mirror(0x800F9052u, 2, 0x80105702u, 2, false); // ... and which are the talk's and the scene's
        add_mirror(0x800FD80Au, 2, 0x80105714u, 2, false);
        add_mirror(0x800F86D8u, 4, 0x800CBB60u, 4, false); // the pictures standing in the 3D world
        const size_t pads2 = mirrors.size();
        for (int p = 0; p < 4; p++) { // the pads: pressed, repeated, held, the ones before; then with the stick as the pad's arrows
            static const uint32_t Pads[][2] = {
                { 0x8010163Cu, 0x800D5558u }, { 0x800FD410u, 0x800D1244u }, { 0x800F9D24u, 0x800CDA7Cu }, { 0x800F8700u, 0x800CBB66u },
                { 0x800FC9BEu, 0x800D056Au }, { 0x800FD468u, 0x800D1382u },
                { 0x800FD434u, 0x800D1350u }, { 0x80101504u, 0x800D5546u }, { 0x800F6098u, 0x800C9520u }, { 0x800FD2ACu, 0x800D10F8u },
                { 0x800FC9E0u, 0x800D0590u },
            };
            for (const auto& a : Pads) add_mirror(a[0] + p * 2, 2, a[1] + p * 2, 2, false);
            add_mirror(0x800F870Cu + p, 1, 0x800CBB6Eu + p, 1, false);
            add_mirror(0x800FDC94u + p, 1, 0x800D20A1u + p, 1, false);
        }
        for (size_t k = pads2; k < mirrors.size(); k++) mirrors[k].pad = true;
    }
    ctx->r2 = (gpr)(int32_t)base;
}

// void mpu_vm_pads_read(): the game reads the pads (patches/netplay.c, once a frame).
extern "C" void mpu_vm_pads_read(uint8_t* rdram, recomp_context* ctx) {
    if (base - K0 < 0x20000000u) wr32(rdram, base + PadsRead, 1);
    static const bool vo = getenv("MPU_LOG_VOICES") != nullptr;
    if (vo && base && rd32(rdram, 0x800A97BCu) - K0 < 0x800000u) {
        static uint32_t was[64][3]; static int fr = 0; fr++;
        const uint32_t st = rd32(rdram, 0x800A97BCu), n = rd32(rdram, st + 0x14), v = rd32(rdram, st + 8);
        for (uint32_t k = 0; k < n && k < 64; k++) {
            const uint32_t p = v + k * 0xFC, now[3] = { rd32(rdram, p + 4) << 16 | (rd32(rdram, p + 8) & 0xFFFF), rd32(rdram, p + 0xC), rd32(rdram, p + 0x48) >> 16 };
            if (memcmp(now, was[k], 12)) fprintf(stderr, "[voice] f%d v%u state %u play %u snd %d id %d wave %X flags %X pitch %d\n", fr, k, now[0] >> 16, now[0] & 0xFFFF, (int16_t)(now[1] >> 16), (int16_t)now[1], now[2], rd32(rdram, p), (int16_t)(rd32(rdram, p + 0x18) >> 16)), memcpy(was[k], now, 12);
        }
    }
}

// mpu_letters(groups): the sixteen sprites' groups of a big message's letters, -1 for none.
extern "C" void mp_hud_letters(uint8_t* rdram, gpr group, int32_t members);
extern "C" void mpu_letters(uint8_t* rdram, recomp_context* ctx) {
    for (int k = 0; k < 16; k++) {
        const int g = MEM_H(k * 2, ctx->r4);
        if (g < 0) continue;
        if (const uint32_t at = rd32(rdram, 0x800CDD70u + g * 4); at - K0 < 0x800000u) mp_hud_letters(rdram, (gpr)(int32_t)at, 0x10);
    }
}

// mpu_picture_list(list): the four words that point segment 2 at the picture being drawn, kept from the graphics thread.
static std::atomic<uint32_t> picture_list{ 0 }, picture_now{ 0 };
extern "C" void mpu_picture_list(uint8_t* rdram, recomp_context* ctx) {
    picture_list = (uint32_t)ctx->r4;
    if (picture_now != 0) MEM_W(4, ctx->r4) = (int32_t)picture_now.load();
}
extern "C" void mpu_picture_now(uint8_t* rdram, uint32_t at) {
    picture_now = at;
    if (const uint32_t list = picture_list; list != 0) MEM_W(4, (gpr)(int32_t)list) = (int32_t)at;
}

// How much room MP3's cameras get, and where they came to be.
extern "C" int mpu_vm_cameras(uint8_t* rdram) { return cameras_asked = mini && game == 0 ? 6 * 0x4F8 : 0xD20; }
extern "C" void mpu_vm_cameras_at(uint32_t at) {
    cameras_at = cameras_asked > 0xD20 ? at : 0;
    records_old = true;
}

// Whether MP1's and MP2's minigames run in here and not in their helper programs: always, unless Debug Tests says
// otherwise (ultimate_ui.cpp), or a test with MPU_LAB_VMGAME=0.
bool mpu_minigames_here();
extern "C" void mpu_vm_games(uint8_t* rdram, recomp_context* ctx) {
    static const char* asked = getenv("MPU_LAB_VMGAME");
    ctx->r2 = asked != nullptr ? asked[0] != '0' : mpu_minigames_here();
}

static void mpu_model_soft_none();
// us.toml, MBStatusMain: a panel's star and coin where they belong (the places MP3 makes them at, D_801018E4 by member).
extern "C" void mpu_icons_home(uint8_t* rdram, uint32_t status) {
    const int16_t group = MEM_H(0xA, (gpr)(int32_t)status);
    if (group < 0) return;
    const gpr g = (gpr)(int32_t)MEM_W(group * 4, (gpr)(int32_t)0x800CDD70);
    if (((uint32_t)g >> 28) != 8) return;
    static const char* const lab = getenv("MPU_LAB_ICONS"); // tests: the star is put elsewhere now and then
    static int calls = 0;
    if (lab && ++calls % 2400 == 0) if (const gpr s = (gpr)(int32_t)MEM_W(0x18, g); ((uint32_t)s >> 28) == 8) MEM_W(0x48, s) = 0x42B40000; // 90
    for (int m = 2; m < 4; m++) {
        const gpr s = (gpr)(int32_t)MEM_W(0x10 + m * 4, g);
        if (((uint32_t)s >> 28) != 8) continue;
        const float home[2] = { (float)MEM_H(m * 4, (gpr)(int32_t)0x801018E4), (float)MEM_H(m * 4 + 2, (gpr)(int32_t)0x801018E4) };
        for (int k = 0; k < 2; k++) {
            uint32_t bits;
            memcpy(&bits, &home[k], 4);
            if ((uint32_t)MEM_W(0x48 + k * 4, s) == bits) continue;
            static const bool told = getenv("MPU_VM_LOG") != nullptr;
            if (told) fprintf(stderr, "[ultimate] panel %08X: its %s was out of place (%d: %08X)\n", status, m == 2 ? "star" : "coin", k, (uint32_t)MEM_W(0x48 + k * 4, s));
            MEM_W(0x48 + k * 4, s) = (int32_t)bits;
            MEM_W(0xC, g) = 1;
        }
    }
}

// mpu_vm_own(from, to): a minigame comes: the game's own functions there run as they are, whatever the table says (till it
// is opened again), and what it reads of the engine is MP3's.
extern "C" void mpu_vm_own(uint8_t* rdram, recomp_context* ctx) {
    mpu_rb_once("a minigame's program");
    for (uint32_t f = (uint32_t)ctx->r4; f < (uint32_t)ctx->r5; f += 4) redirects[(f - K0) >> 2] = {};
    // (how: MP1's own list of what is called instead in its minigames; 0 there: its own again)
    for (uint32_t t = (uint32_t)ctx->r7; t != 0 && rd32(rdram, t); t += 12) redirects[(rd32(rdram, t) - K0) >> 2] = { rd32(rdram, t + 4), rd32(rdram, t + 8) };
    mpu_model_soft_none();
    mini = true;
    records_old = true;
    world = 1.0f; // (its boards are ten times as big as MP3's, its minigames play in their own measure)
    scaled_map.assign(scaled_map.size(), 0);
    aliases.assign(AliasSize, 0);
    for (const Alias& k : game == 0 ? std::span<const Alias>(Mp1Alias) : std::span<const Alias>(Mp2Alias)) for (uint32_t b = 0; b < k.size; b++) aliases[k.theirs - AliasFrom + b] = k.mp3 + b;
    for (auto& m : mirrors) if (m.mp3 == 0x800A0550u || m.mp3 == 0x800D03F8u) m.add = 0; // (the cameras by their whole layout, MP1's models as well)
    who::begin(rdram, ctx->r6 != 0);
    if (game == 0) who::begin1(rdram);
    else who::put(rdram, -1);
    pictures::begin(rdram);
}

// What a minigame's own program does that a window shows and a TV or the N64 didn't: its instructions put right, once its
// overlay is in the window (engines/mp1/patches has more about each).
struct Mend { uint8_t game, overlay; uint32_t at, was, now; };
static const Mend mends[] = {
    // Coin Block Blitz: a coin higher than 200 gives its shadow its height for a size, which covers the ground: none.
    { 0, 0x14, 0x800F853C, 0x4501000B, 0x4503000B }, { 0, 0x14, 0x800F8540, 0x00000000, 0x46021081 }, // (bc1tl, sub.s f2,f2,f2)
    // Bash 'n' Cash: the same shadow (huge_forms.cpp).
    { 0, 0x10, 0x800FC1C0, 0x4501000B, 0x4503000B }, { 0, 0x10, 0x800FC1C4, 0x00000000, 0x46021081 },
    // Coin Block Blitz's near plane, 2500 out, cuts the blocks that fall nearer the camera: 500 (near_plane.c).
    { 0, 0x14, 0x800F66DC, 0x3C06451C, 0x3C0643FA }, { 0, 0x14, 0x800F66E0, 0x34C64000, 0x34C60000 },
    // Cast Aways' sky stops 10 lines short of the picture's top: 13/12 as tall (cast_aways.c).
    { 0, 0x2B, 0x800F722C, 0x00A03021, 0x3C06400B },
    // Tightrope Treachery: who a cannonball hit is gone every other frame, a hard flicker: by eights (the user's wish). The
    // boats, and who walks the rope, whom the program itself blinks (func_8001802C, by a count of 0-3: 0-15 here).
    { 0, 0x1F, 0x800FCF28, 0x30620001, 0x30620008 },
    { 0, 0x1F, 0x800183D0, 0x32100001, 0x32100008 }, { 0, 0x1F, 0x800183D4, 0x2E100001, 0x001080C2 }, // (andi s0,8; srl s0,s0,3)
    { 0, 0x1F, 0x80018428, 0x30420003, 0x3042000F },
};
static void mend(uint8_t* rdram, uint32_t overlay) {
    for (const char* p = getenv("MPU_VM_SET"); p && *p;) { // tests: <hex address>=<hex word>,... set in each scene's program as it is loaded
        char* end = nullptr;
        const uint32_t at = (uint32_t)strtoul(p, &end, 16);
        if (*end != '=') break;
        wr32(rdram, win(at), (uint32_t)strtoul(end + 1, &end, 16));
        p = *end == ',' ? end + 1 : end;
        if (*end != ',') break;
    }
    for (const Mend& m : mends) {
        if (m.game != game || m.overlay != overlay) continue;
        if (rd32(rdram, win(m.at)) == m.was) wr32(rdram, win(m.at), m.now);
        else fprintf(stderr, "[ultimate-vm] mend: %08X is %08X\n", m.at, rd32(rdram, win(m.at)));
    }
}

// mpu_vm_overlay(n): the game's overlay n in its place in the window, its variables 0. Its entry's address.
extern "C" void mpu_vm_overlay(uint8_t* rdram, recomp_context* ctx) {
    if (static const bool junk = getenv("MPU_LAB_JUNK") != nullptr; junk) { // tests: what is free in memory looks like lists of parts
        uint32_t at = K0 + 0x140000u;
        for (int k = 0; k < 20000; k++) {
            if (!(rd32(rdram, at + 4) >> 16 & 0xFF)) for (uint32_t x = 16; x < rd32(rdram, at); x += 4) {
                static const char* const how = getenv("MPU_LAB_JUNK"); // (1: that; r: anything; else the word itself)
                static const uint32_t word = how[1] == 0 ? 0x801C03FFu : (uint32_t)strtoul(how, nullptr, 16);
                static uint32_t any = 0x12345678u;
                any = any * 1664525u + 1013904223u;
                wr32(rdram, at + x, *how == 'r' ? any ^ any >> 15 : word);
            }
            at = rd32(rdram, at + 12);
            if (at - K0 >= 0x800000u || at == K0 + 0x140000u) break;
        }
    }
    mpu_rb_once("a scene's program");
    const int n = _arg<0, int32_t>(rdram, ctx);
    std::span<const uint8_t> rom = recomp::get_rom();
    // The table of overlays in the program: ROM start and end, RAM start, text, data and variables' starts and ends.
    static const uint32_t TableRom[2] = { 0xC2874u, 0xC9474u };
    auto at = [&](uint32_t a) { a += RomAt[game]; return (uint32_t)(rom[a] << 24 | rom[a + 1] << 16 | rom[a + 2] << 8 | rom[a + 3]); };
    const uint32_t e = TableRom[game] + n * 0x24;
    scene_overlay = (uint32_t)n;
    mpu_whose_scene();
    mp_models_carried(game == 1 && scene_overlay == 0x03); // Coffin Congestion
    const uint32_t start = at(e), end = at(e + 4), bss = at(e + 0x1C), bss_end = at(e + 0x20);
    if (log_on) fprintf(stderr, "[ultimate-vm] overlay %02X: ROM %X-%X, variables %08X-%08X\n", n, start, end, bss, bss_end);
    copy_rom(rdram, start, OvlBase[game], end - start);
    for (const OverlayRedirect& r : overlay_redirects) redirects[(r.theirs - K0) >> 2] = {};
    for (const OverlayRedirect& r : overlay_redirects) if (r.overlay == (uint32_t)n) redirects[(r.theirs - K0) >> 2] = r.to;
    if (bss >= OvlBase[game] && bss_end >= bss && bss_end < 0x80400000u) memset(rdram + (win(bss) - K0), 0, bss_end - bss);
    if (mini) mend(rdram, (uint32_t)n);
    // Mario Party 2's boards open on a white screen, which the players run over and off again: only just off a 4:3 one, so
    // on a wide one each was left at its edge, and the first two came up in view. The places they start from and run to
    // (x, y, z) are further out here.
    if (game == 1 && n == 0x55) {
        for (const uint32_t set : { 0x8010B7D0u, 0x8010B8D0u }) {
            for (uint32_t k = 0; k < 5; k++) { // (500, 700, 950, 1200, 1450)
                float x;
                uint32_t w = rd32(rdram, win(set + k * 0x18));
                memcpy(&x, &w, 4);
                if (x < 500.0f || x > 1450.0f) continue;
                x += 260.0f;
                memcpy(&w, &x, 4);
                wr32(rdram, win(set + k * 0x18), w);
            }
        }
        for (uint32_t a = 0x8010B848u; a < 0x8010B9CCu; a += 4) {
            if (rd32(rdram, win(a)) == 0x442F0000u && rd32(rdram, win(a + 8)) == 0x80000000u) wr32(rdram, win(a), 0x445C0000u); // 700: 880
        }
    }
    if (mini && game == 0) {
        mpu_pick::scene(false, n == 0x13 ? 2 : 1); // (Balloon Burst)
        who::names1(rdram, OvlBase[0], OvlBase[0] + (end - start));
        who::put1(rdram, n);
    }
    if (mini && game == 1) {
        mpu_pick::scene(n >= 1 && n <= 6);
        who::put(rdram, n);
    }
    if (mini) pictures::scene(rdram, ctx, (uint32_t)n);
    ctx->r2 = (gpr)(int32_t)win(OvlBase[game]);
}

// mpu_vm_text(n, to, size): Mario Party's message n (its table at ROM 0xFCB860: the count, each one's place from the
// table; a length in 2 bytes, then the text in the codes MP3 has too), with a 0 after it.
// The two minigames MP1 has no pages for (Same Game, Yoshi's Tongue Meeting): their names, rules and controls in the places of
// Slot Car Derby's copies of them. ( ( ! " and ' are its pictures of the stick, A, B and Z, < is "then"; ` is ', | is !. )
static const char* hidden_words(uint32_t n) {
    switch (n) {
        case 0x32B: return "Same \nGame";
        case 0x2EE: return "Ground Pound the joint colored\ntiles to clear that section.\nThe goal is to remove them all\nto obtain the chest.\x02"; // the rules
        case 0x2B1: return "Don`t worry| You can always\ngrab a single coin|\x02"; // the tab after them
        case 0x365: return "Ground Pound the joint colored\ntiles to clear that section.\nThe goal is to remove them all\nto obtain the chest.\n" // both in one
                           "\x05" "Don`t worry| You can always\ngrab a single coin|\x02";
        case 0x3A0: return " \n  (\x0e\x0eMove\x0e!\x0e\x0eJump  \n  !<'\x0eGround Pound   \n ";
        case 0x32D: return "Yoshi`s Tongue\nMeeting";
        case 0x2F0: return "Save the baby Wigglers, use\nYoshi`s long tongue to help\nreach their mother.\x02";
        case 0x2B3: return "Time it carefully|\x02";
        case 0x367: return "Save the baby Wigglers, use\nYoshi`s long tongue to help\nreach their mother.\n\x05" "Time it carefully|\x02";
        case 0x3A2: return " \n  !\x0e\x0eStop the tongue  \n \n ";
    }
    return nullptr;
}
extern "C" void mpu_vm_text(uint8_t* rdram, recomp_context* ctx) {
    const uint32_t n = (uint32_t)ctx->r4, to = (uint32_t)ctx->r5, size = (uint32_t)ctx->r6;
    if (const char* own = game == 1 ? nullptr : hidden_words(n)) { // (in its letters: a space 0x10, a dot 0x85, and so on)
        uint32_t k = 0;
        for (; own[k] && k < size - 1; k++) {
            const char c = own[k];
            wr(rdram, to + k, 1, c == ' ' ? 0x10 : c == '.' ? 0x85 : c == ',' ? 0x82 : c == '`' ? 0x5C : c == '|' ? 0xC2 : (uint8_t)c);
        }
        wr(rdram, to + k, 1, 0);
        return;
    }
    std::span<const uint8_t> rom = recomp::get_rom();
    const uint32_t table = game == 1 ? RomAt[1] + 0x1142DD0 : RomAt[0] + 0xFCB860;
    auto at = [&](uint32_t a) { return (uint32_t)(rom[a] << 24 | rom[a + 1] << 16 | rom[a + 2] << 8 | rom[a + 3]); };
    uint32_t len = 0, from = 0;
    if (n < at(table)) {
        from = table + at(table + 4 + n * 4);
        len = rom[from] << 8 | rom[from + 1];
    }
    if (len > size - 1) len = size - 1;
    for (uint32_t k = 0; k < len; k++) wr(rdram, to + k, 1, rom[from + 2 + k]);
    wr(rdram, to + len, 1, 0);
}

// mpu_vm_call(function, a0, a1, a2): one of the program's functions (its own address), run now on this process.
extern "C" void mpu_vm_call(uint8_t* rdram, recomp_context* ctx) {
    const bool own = ctx->r4 & 1; // the game's own function, whatever the table says
    const uint32_t f = win((uint32_t)ctx->r4 & ~1u);
    ctx->r4 = ctx->r5;
    ctx->r5 = ctx->r6;
    ctx->r6 = ctx->r7;
    ctx->r7 = 0;
    if (!own && !redirects.empty() && redirects[(f - base) >> 2].fn) call_out(rdram, ctx, redirects[(f - base) >> 2]);
    else run(rdram, ctx, f);
}

extern "C" void mpu_vm_sprite(uint8_t* rdram, uint32_t at) { // (us.toml, func_800563A4_main: a sprite's picture, `at` its place)
    if (!mini) return;
    const uint32_t picture = rd32(rdram, at);
    if (picture == 0) return;
    for (uint32_t k = 0; k < 256; k++) {
        if (rd32(rdram, 0x800C9530u + k * 4) == picture) return;
    }
    wr32(rdram, at, 0);
}

bool mpu_vm_minigame() {
    return mini;
}
// ... which program of theirs is open: the game (1, 2) and its number (mpu_whose.cpp).
int mpu_vm_program() { return (int)(game + 1) << 8 | (int)(scene_overlay & 0xFF); }
// ... and it is being played: what comes after it on a board of MP3's still finds `mini` set, till another scene of theirs opens.
bool mpu_vm_minigame_played() { return mini && under_way; }
// mpu_vm_lone(on): the minigame about to start is one player's, in their turn on a board (online: golf, as MP3's own are).
static bool lone = false;
extern "C" void mpu_vm_lone(uint8_t* rdram, recomp_context* ctx) { lone = ctx->r4 != 0; }
bool mpu_vm_lone_player() { return lone; }

// One part of a model scrolled to (u, v) of its texture (func_8001E888_main, us.toml): the engine draws the frames between
// with the texture on its way, wrapped at the size the game gives. Mario Party 2's minigames may start a scroll over
// sooner, where the picture repeats within its texture: Quicksand Cache's sand every 32 lines of 64, and the frames
// between ran it all the way back, a flicker of the whole whirlpool each time. A leap back of a power of two less the
// step before it is such a repeat, and kept for the minigame (one size does for a frame's draws, the last given).
extern "C" void mp_model_scrolled(uint8_t* rdram, int32_t slot, int32_t width, int32_t height);
extern "C" void mpu_model_scrolled(uint8_t* rdram, recomp_context* ctx) {
    const int32_t slot = (int16_t)ctx->r4;
    int32_t size[2] = { (int32_t)ctx->r7, (int32_t)MEM_W(0x10, ctx->r29) };
    if (mpu_vm_minigame()) {
        struct Last { float at[2], step[2]; };
        static std::unordered_map<uint64_t, Last> last;
        static int32_t repeat[2] = { 0, 0 };
        static uint32_t scene = ~0u;
        const uint32_t now_scene = scene_overlay | (uint32_t)game << 16;
        if (scene != now_scene) {
            scene = now_scene;
            last.clear();
            repeat[0] = 0;
            repeat[1] = now_scene == 0x10038 ? 32 : 0; // (Quicksand Cache's, before its first time over)
        }
        const uint32_t words[2] = { (uint32_t)ctx->r5, (uint32_t)ctx->r6 };
        float to[2];
        memcpy(to, words, 8);
        auto [it, fresh] = last.try_emplace((uint64_t)(uint32_t)slot << 32 | (uint32_t)MEM_W(0x14, ctx->r29), Last{ { to[0], to[1] }, { 0, 0 } });
        for (int k = 0; k < 2; k++) {
            const float move = to[k] - it->second.at[k], step = it->second.step[k];
            if (step != 0.0f && move * step < 0.0f && fabsf(move) > 4.0f * fabsf(step)) {
                const float whole = fabsf(move) + fabsf(step);
                for (int32_t r = 16; r < size[k]; r *= 2) if (fabsf(whole - (float)r) < fabsf(step) + 0.5f) repeat[k] = r;
            } else it->second.step[k] = move;
            it->second.at[k] = to[k];
            if (repeat[k] != 0 && size[k] % repeat[k] == 0) size[k] = repeat[k];
        }
    }
    mp_model_scrolled(rdram, slot, size[0], size[1]);
}
// A queued part's matrix for its model's identity in the frames between (model_ids.cpp, us.toml). In a minigame of the
// other two games it also tells which models only went along with a turning camera, as Mario Party 1's own recomp has it:
// Destruction Duet's camera sets off from rest, the statue left standing was taken for one that leapt, a new model every
// frame of the turn, and the frames between drew it on its way from the shadow beside it, up out of its pedestal.
extern "C" void mp_model_queued_at(uint8_t*, int32_t place, gpr mtx);
extern "C" void mp_model_queued_matrix(uint8_t*, int32_t place, gpr mtx);
// The players of MP1 and MP2 (the older libaudio) take a sound's volume from one value to another by as many decibels in
// every moment; MP3's goes in a straight line, and its instruments' times were set for that. So MP1's and MP2's cymbals and
// drums, which fall to 4 of 127 in some seconds, stayed loud and then stopped. A voice that plays a wave of theirs gets its
// ramp here in steps of the 184 samples the player makes at a time, each to where theirs would be. The voice (0x8C bytes):
// +0x20 the wave, +0x58 pan, +0x5A the volume it goes to (squared), +0x5C and +0x5E left and right now, +0x70 and +0x74 the
// samples gone and in all, +0x78 to be begun, +0x84 it plays.
extern "C" void mpu_env_step(uint8_t* rdram, gpr voice, int32_t count) {
    struct Ramp { uint32_t voice; double now, to, step; int32_t left; int16_t wrote; };
    static Ramp ramps[64];
    constexpr int32_t Step = 184;
    if (count <= 0 || MEM_W(0x84, voice) != 1) return;
    Ramp* r = nullptr;
    for (Ramp& k : ramps) {
        if (k.voice != 0 && k.voice != (uint32_t)voice) continue;
        r = &k;
        break;
    }
    if (r == nullptr) return;
    r->voice = (uint32_t)voice;
    const uint32_t wave = (uint32_t)MEM_W(0x20, voice);
    bool theirs = wave >= 0x80800000u; // (MP3's own banks lie in the console's memory)
    if (theirs) { // the music's room has MP3's bank in it too
        const gpr music = (gpr)(int32_t)MEM_W(0, (gpr)(int32_t)0x800A97B8);
        const gpr player = music != 0 ? (gpr)(int32_t)MEM_W(0, music) : 0;
        if (player != 0 && MEM_B(0x2D, player) == 0 && wave - (uint32_t)MEM_W(8, player) < 0x2A000u) theirs = false;
    }
    if (!theirs) {
        r->left = 0;
        return;
    }
    const auto side = [&](int32_t pan) { return MEM_H(0, (gpr)(int32_t)(0x800A2780u + (uint32_t)(pan & 0x7F) * 2)) / 32768.0; };
    const bool begun = MEM_W(0x78, voice) != 0;
    if (begun && !(r->left > 0 && MEM_H(0x5A, voice) == r->wrote)) { // (else only its pan has changed, on the way)
        r->left = MEM_W(0x74, voice);
        if (r->left <= Step) {
            r->left = 0;
            return;
        }
        r->now = std::max(1.0, std::hypot((double)MEM_H(0x5C, voice), (double)MEM_H(0x5E, voice)));
        r->to = MEM_H(0x5A, voice);
        r->step = std::pow(std::max(1.0, r->to) / r->now, (double)Step / r->left);
    }
    if (r->left <= 0) return;
    if (!begun) {
        const int32_t pan = MEM_H(0x58, voice);
        MEM_H(0x5C, voice) = (int16_t)std::max(1.0, r->now * side(pan));
        MEM_H(0x5E, voice) = (int16_t)std::max(1.0, r->now * side(0x7F - pan));
    }
    r->left -= Step;
    r->now = r->left > 0 ? r->now * r->step : r->to;
    r->wrote = (int16_t)std::lround(std::min(r->now, 32767.0));
    MEM_H(0x5A, voice) = r->wrote;
    MEM_W(0x70, voice) = 0;
    MEM_W(0x74, voice) = Step;
    MEM_W(0x78, voice) = 1;
}

// A few models of the minigames are drawn as the console smooths them, whatever Texture Filtering says: Nearest made square
// blocks of what is nothing but soft edges or a few texels stretched over the whole sky. RT64 takes G_EX_BILERP_ALL
// for that (rt64_state.cpp). mpu_model_soft before such a part, at the list's next command; mpu_model_soft_end after it.
struct SoftFile { int game; uint32_t overlay, file; };
static constexpr SoftFile SoftFiles[] = {
    { 1, 0x2F, 0x3F000A }, // Skateboard Scamper: the Boo
    { 1, 0x1C, 0x2C0014 }, // Sky Pilots: the sky
    { 1, 0x0F, 0x1F0001 }, // Rainbow Run: the pink clouds under the cannons
    { 1, 0x0F, 0x1F0000 }, // and the rainbow
    { 1, 0x0F, 0x1F0004 }, // and the ring at its end
    { 0, 0x0B, 0x1D0000 }, // Musical Mushroom: the ground
};
static bool softly = false;
static std::bitset<256> soft_models; // their places among the models (vm_form_file's log)
static bool soft_place[1024];        // which of the queued parts are theirs
static void mpu_model_soft_none() { soft_models.reset(); }
static void soft_loaded(int32_t model, uint32_t file) {
    static const char* asked = getenv("MPU_LAB_SOFT"); // tests: one file more, or 1: every one
    static const uint32_t more = asked != nullptr ? (uint32_t)strtoul(asked, nullptr, 16) : 0;
    if (model < 0 || model >= 256) return;
    bool soft = more == 1 || (more != 0 && file == more);
    for (const SoftFile& f : SoftFiles) soft = soft || (f.game == game && f.overlay == scene_overlay && f.file == file);
    soft_models[model] = soft;
}
extern "C" void mpu_model_queued_form(uint8_t* rdram, int32_t place, gpr form) {
    if (place < 0 || place >= 1024) return;
    soft_place[place] = false;
    if (soft_models.none() || !mpu_vm_minigame()) return;
    const uint32_t models = (uint32_t)MEM_W(0, (gpr)(int32_t)0x800D03F8);
    for (uint32_t k = 0; k < 256; k++)
        if (soft_models[k] && MEM_W(0, (gpr)(int32_t)(models + k * 0xC0 + 0x64)) == (int32_t)form) soft_place[place] = true;
}
static void soft_commands(uint8_t* rdram, gpr at, uint32_t mode) {
    GfxCommand c[2];
    gEXEnable(&c[0]);
    gEXForceTrueBilerp(&c[1], mode);
    for (int i = 0; i < 2; i++) {
        MEM_W(i * 8, at) = c[i].values.word0;
        MEM_W(i * 8 + 4, at) = c[i].values.word1;
    }
}
extern "C" gpr mpu_model_soft(uint8_t* rdram, gpr at, int32_t place) {
    softly = place >= 0 && place < 1024 && soft_place[place];
    if (!softly) return at;
    soft_commands(rdram, at, G_EX_BILERP_ALL);
    return at + 16;
}
extern "C" void mpu_model_soft_end(uint8_t* rdram, gpr list) {
    if (!softly) return;
    softly = false;
    const gpr at = (gpr)(int32_t)MEM_W(0, list);
    soft_commands(rdram, at, G_EX_BILERP_NONE);
    MEM_W(0, list) = (int32_t)(at + 16);
}

extern "C" void mpu_model_queued_matrix(uint8_t* rdram, int32_t place, gpr mtx) {
    if (mpu_vm_minigame()) mp_model_queued_at(rdram, place, mtx);
    else mp_model_queued_matrix(rdram, place, mtx);
}
// mpu_sound_random(): the sound mixer's random numbers, out of the game's memory (its thread goes with the sound, not the game).
extern "C" void mpu_sound_random(uint8_t* rdram, recomp_context* ctx) {
    static std::atomic<uint32_t> seed{ 1 };
    if (game_thread) {
        const uint32_t x = sound_seed * 4;
        sound_seed = ((x + 2) * (x + 3)) >> 2;
        ctx->r2 = (int32_t)sound_seed;
        return;
    }
    const uint32_t x = seed.load() * 4, next = ((x + 2) * (x + 3)) >> 2;
    seed = next;
    ctx->r2 = (int32_t)next;
}

extern "C" void mpu_vm_log(uint8_t* rdram, recomp_context* ctx) {
    if ((int32_t)ctx->r4 == 23) soft_loaded((int32_t)ctx->r5, (uint32_t)ctx->r6);
    if (const char* dump = getenv("MPU_DUMP_RAM")) { // tests: RDRAM (byte order put right) at each text of a scene
        static int n = 0;
        if ((int32_t)ctx->r4 == 8 && n < 8) {
            std::vector<uint8_t> ram(0x800000);
            for (uint32_t a = 0; a < 0x800000; a++) ram[a] = MEM_B(a, (gpr)(int32_t)0x80000000);
            if (FILE* f = fopen((std::string(dump) + "/ram_" + std::to_string(n++) + ".bin").c_str(), "wb")) {
                fwrite(ram.data(), 1, ram.size(), f);
                fclose(f);
            }
        }
    }
    // (a crash report tells the last of them; 17, 18 and 26, asked for all the time, would push the others out)
    if ((int32_t)ctx->r4 != 17 && (int32_t)ctx->r4 != 18 && (int32_t)ctx->r4 != 26) mp_crash_report::game.note((int32_t)ctx->r4, (int32_t)ctx->r5, (int32_t)ctx->r6);
    if (log_on) {
        fprintf(stderr, "[ultimate-vm] %d: %d %d\n", (int)(int32_t)ctx->r4, (int)(int32_t)ctx->r5, (int)(int32_t)ctx->r6);
        fflush(stderr);
    }
}

// Whether MP1's or MP2's board or one of its scenes is on (omovl, 0x800CE200: 0x47 and 0x48), whose models are the
// other game's (us.toml, func_800260F0_main). MP3's scenes between them, the results after a minigame, aren't.
extern "C" int mpu_vm_models(uint8_t* rdram) {
    const uint32_t scene = rd32(rdram, 0x800CE200u);
    return base != 0 && (scene == 0x47 || scene == 0x48);
}

// MP3's effects' player, about to work on a voice: by the effect's number (voice + 0xE) MP3's tables of waves and curves
// or MP2's (patches/ultimate_sounds.c).
static uint32_t sfx_tables[4];
extern "C" void mpu_sfx_tables(uint8_t* rdram, recomp_context* ctx) {
    sfx_tables[0] = (uint32_t)ctx->r4;
    sfx_tables[1] = (uint32_t)ctx->r5;
    sfx_tables[2] = (uint32_t)ctx->r6;
    sfx_tables[3] = (uint32_t)ctx->r7;
}
extern "C" void mpu_sfx_voice(uint8_t* rdram, uint32_t voice) {
    const uint32_t state = rd32(rdram, 0x800A97BCu);
    if (!sfx_tables[2] || state - K0 >= 0x800000u || rd32(rdram, state + 0x0C) - K0 < 0x800000u) return; // (not joined)
    const bool two = (int16_t)MEM_H(0xE, (gpr)(int32_t)voice) >= 2000;
    wr32(rdram, state + 4, sfx_tables[two ? 2 : 0]);
    wr32(rdram, state + 0x10, sfx_tables[two ? 3 : 1]);
}

// Whether a minigame's page of rules may come before it (tests: MPU_LAB_VMGAME=1 goes straight to the minigame).
extern "C" void mpu_vm_rules(uint8_t* rdram, recomp_context* ctx) {
    const char* v = getenv("MPU_LAB_VMGAME");
    ctx->r2 = v == nullptr || atoi(v) != 1;
}
// mpu_vm_who(file): in a minigame of MP2's, for whom its scene reads this file: 6 Waluigi, 7 Daisy, 0 the one it is of.
extern "C" void mpu_vm_who(uint8_t* rdram, recomp_context* ctx) { ctx->r2 = mini ? who::file((uint32_t)ctx->r4) : 0; }
// mpu_vm_speaks(k): whether a voice of Luigi's (0) or Peach's (1) is Waluigi's or Daisy's now; and the button of the
// dance's step it is for, + 1, from bit 8.
extern "C" void mpu_vm_speaks(uint8_t* rdram, recomp_context* ctx) {
    const int k = (int)ctx->r4 & 1;
    if (!mini) ctx->r2 = who::told(rdram, k); // a board's scene: whom it asked for
    else if (game == 1) {
        const uint32_t whose = rd32(rdram, win(0x802F0064u)); // (its number, where the game said which player's: ultimate_vm.c, says)
        const bool theirs = whose == (uint32_t)(6 + k) || (whose != (uint32_t)(0x11 + k) && who::speaks(k));
        if (getenv("MPU_LOG_SOUNDS")) fprintf(stderr, "[ultimate-vm] voice of %s: said %X, %s\n", k ? "Peach" : "Luigi", whose, theirs ? "swapped" : "own");
        ctx->r2 = theirs ? 1 | (who::dance_button + 1) << 8 : 0;
    }
    else ctx->r2 = 0;
}

// How MP1 colours a material, while its minigame is on: MP3's maker of a part's draw commands (func_8002A358_main,
// us.toml) multiplies a plain part's light by the material's colour, which that light is already made of, and takes a
// see-through picture's alpha for how much of it is seen, where MP1 takes it for how much isn't. A material is marked as
// its file is read, since its commands are made again later: Waluigi's and Daisy's files are MP3's.
static bool loading = false;
// The minigames' records (MP1's func_800594FC, MP2's func_800680D4: 16 bits each), kept in the program's folder in
// ultimate_records.txt, a line a game; as new, those the games start with. mpu_vm_records(1) as a minigame starts, (0) as it
// ends. In a match everybody plays against the same ones, those as new, and nothing is kept.
extern "C" void mpu_vm_records(uint8_t* rdram, recomp_context* ctx) {
    if (!mp_netplay::playing()) mpu_rb_once("the records"); // (in a match they are always those as new: nothing to wait for)
    under_way = ctx->r4 != 0;
    constexpr int Records = 13;
    static const uint16_t fresh[2][Records] = {
        { 0x4650, 0xE10, 0xE10, 0x4650, 0, 0xE10, 0xE10, 0xE10 },
        { 0x4650, 0x1518, 0xE10, 0x1518, 0, 0x4B0, 0x5DC, 0x708 },
    };
    const int many = game == 0 ? 8 : Records; // (MP1 has eight; other things of its save come after them)
    static uint16_t kept[2][Records];
    static bool read = false;
    const auto file = recompui::file::get_app_folder_path() / "ultimate_records.txt";
    if (!read) {
        read = true;
        memcpy(kept, fresh, sizeof(kept));
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);) {
            std::istringstream words(line);
            std::string name;
            words >> name;
            if (name != "mp1" && name != "mp2") continue;
            for (int k = 0, v; k < Records && words >> v; k++) {
                const int g = name == "mp2";
                if (v > 0 && v <= 0xFFFF && (g || k < 8)) kept[g][k] = (uint16_t)v; // (a time of 0 is no record: nobody could beat it)
            }
        }
    }
    const uint32_t at = win(game == 0 ? 0x800ED102u : 0x800F8C62u);
    const bool match = mp_netplay::playing();
    if (ctx->r4 != 0) {
        for (int k = 0; k < many; k++) MEM_H(k * 2, (gpr)(int32_t)at) = (int16_t)(match ? fresh : kept)[game][k];
        return;
    }
    if (match) return;
    bool changed = false;
    for (int k = 0; k < many; k++) {
        const uint16_t v = (uint16_t)MEM_HU(k * 2, (gpr)(int32_t)at);
        if (v == 0) continue;
        changed |= v != kept[game][k];
        kept[game][k] = v;
    }
    if (!changed) return;
    std::ofstream out(file, std::ios::trunc);
    for (int g = 0; g < 2; g++) {
        out << (g ? "mp2" : "mp1");
        for (uint16_t v : kept[g]) out << ' ' << v;
        out << '\n';
    }
}
extern "C" void mpu_vm_loading(uint8_t* rdram, recomp_context* ctx) { loading = (ctx->r4 == 2 || (ctx->r4 != 0 && mini)) && game == 0; } // (2: on a board too)
// Before each model's list: smooth shading on (us.toml, func_800250D4). MP3 only turns it on once a picture.
extern "C" void mpu_vm_smooth(uint8_t* rdram) {
    if (!mini) return;
    const uint32_t gfx = 0x800D1FF4u, at = rd32(rdram, gfx);
    wr32(rdram, at, 0xD9FFFFFFu);
    wr32(rdram, at + 4, 0x00200000u);
    wr32(rdram, gfx, at + 8);
}
// Before a pass of sprites (us.toml, func_80054218 and func_80054658): a projection group of its own, its aspect RT64's choice.
extern "C" void mpu_vm_sprite_pass(uint8_t* rdram, gpr list) {
    if (!mini || !pictures::on) return;
    static const uint32_t words[6] = { 0xE0525464u, 0x10000064u, 0x6400000Cu, 0x0400003Fu, 0x02030AAAu, 0 }; // gEXEnable, gEXMatrixGroup
    const uint32_t at = rd32(rdram, (uint32_t)list);
    for (int k = 0; k < 6; k++) wr32(rdram, at + k * 4, words[k]);
    wr32(rdram, (uint32_t)list, at + 24);
}
// The track whose value is worked out (us.toml, func_8002E8E8) is of a movement of MP1's: its files have 0xCD in their
// tracks' fourth byte, all of them and no other game's; a minigame's models with movements of their own have none.
static bool curve_mp1 = false;
extern "C" void mpu_vm_curve_of(uint8_t* rdram, gpr track) { curve_mp1 = MEM_BU(3, track) == 0xCD || (mini && game == 0); }
extern "C" int mpu_vm_curve(void) { return curve_mp1; }
// A movement's file (MTNX), before MP3 reads it (us.toml, func_8002D3AC): no track of it is turned off.
extern "C" void mpu_vm_motion_read(uint8_t* rdram, gpr file) {
    if ((uint32_t)MEM_W(0, file) != 0x4D544E58u) return;
    const int tracks = MEM_HU(8, file);
    for (int t = 0; t < tracks; t++) {
        const uint32_t at = (uint32_t)MEM_W(24 + 4 * t, file);
        if (at >= 0x100000) return; // (read before: its places are addresses by now)
        if (MEM_HU(at + 4, file) & 0x8000) MEM_H(at + 4, file) = 0;
    }
}
// The room MP3's loader builds a model's lists in (src/us.toml, 0x800227F0; the 4000 every one gets are added after): more for
// theirs. MP3's own models keep theirs.
static uint32_t list_room = 0, list_was = 0, list_faces = 0;
extern "C" gpr mpu_vm_list_more(uint8_t* rdram, gpr room, gpr faces) {
    const uint32_t n = (uint32_t)faces & 0xFFFF;
    list_was = (uint32_t)room + 0xFA0;
    list_faces = n;
    if ((loading || mpu_vm_models(rdram)) && (uint32_t)room < n * 128) room = (gpr)(int32_t)((uint32_t)room + std::min(n * 96, 0xA000u));
    list_room = (uint32_t)room + 0xFA0;
    return room;
}
extern "C" void mpu_vm_list_used(uint32_t size) { // tests: a list that is longer than its room, or would have been
    static const bool on = getenv("MPU_VM_LOG") != nullptr;
    if (on && size > list_was) fprintf(stderr, "[ultimate-vm] list: %X bytes, %d faces, MP3's room %X, now %X%s\n", size, list_faces, list_was, list_room, size > list_room ? " TOO SMALL" : "");
}
extern "C" void mpu_vm_material(uint8_t* rdram, gpr material, gpr picture, gpr* high, gpr* low) {
    if (game != 0) return;
    if (loading && !(MEM_BU(9, material) & 0x80)) {
        // (MP1 keeps how far a material is seen through where MP3 keeps how solid it is, and its colours are mixed so)
        if (MEM_BU(9, material) & 1) MEM_B(0xA, material) = (int8_t)(255 - MEM_BU(0xA, material));
        MEM_B(9, material) = (int8_t)(MEM_BU(9, material) | 0x80);
    }
    if (!(MEM_BU(9, material) & 0x80)) return;
    struct Same { uint32_t high, low, theirs_high, theirs_low; bool picture; };
    static const Same sames[] = {
        { 0xFC327E64, 0xFFFFF7FB, 0xFCFFFFFF, 0xFFFE773B, false }, { 0xFC327E64, 0xFFFFFDFE, 0xFCFFFFFF, 0xFFFE793C, false },
        { 0xFC327FFF, 0xFFFFFC38, 0xFCFFFFFF, 0xFFFE7C38, false },
        { 0xFC121624, 0xFF2FFFFF, 0xFC127624, 0xFFEF93C9, true }, { 0xFC1217FF, 0xFFFFFE38, 0xFC1277FF, 0xFFFF9238, true },
    };
    const bool has = (int32_t)picture != -1;
    if (has && MEM_BU(0x1D, (gpr)MEM_W(0xC, picture)) == 3) return; // (one with an alpha of its own is the same in both)
    for (const Same& s : sames) {
        if (s.picture != has || (uint32_t)*high != s.high || (uint32_t)*low != s.low) continue;
        *high = (gpr)(int32_t)s.theirs_high;
        *low = (gpr)(int32_t)s.theirs_low;
        return;
    }
}

// --- An online minigame that goes back a few frames (the engine's netplay/rollback.h) --------------------------------------

// What of the window a minigame changes: its program's variables, its scene's overlay and what the patches put behind them.
// The instructions `run` marks elsewhere are the same marks whenever it meets them.
constexpr uint32_t ChangedFrom = 0x800B0000u, ChangedTo = 0x80320000u;
void mpu_vm_memory(const std::function<void(uint32_t from, uint32_t to)>& add) {
    if (base == 0) return;
    static const bool say = getenv("MP_ROLLBACK_OWN") != nullptr; // tests: where the window is, for MP_ROLLBACK_WINDOW
    static uint32_t said = 0;
    if (say && said != base) said = base, fprintf(stderr, "[ultimate-vm] the window is at %X\n", base - K0);
    add(win(ChangedFrom) - K0, win(ChangedTo) - K0);
}

namespace {
    // The interpreter's own, written out or read back in one order. What only a scene's load changes isn't here: that waits for the
    // real buttons (mpu_rb_once).
    struct Kept {
        std::vector<uint8_t>* out = nullptr;
        const uint8_t *in = nullptr, *end = nullptr;
        void bytes(void* p, size_t size) {
            if (out != nullptr) out->insert(out->end(), (const uint8_t*)p, (const uint8_t*)p + size);
            else if (size <= (size_t)(end - in)) memcpy(p, in, size), in += size;
        }
        template <class... T> void plain(T&... v) { (bytes(&v, sizeof v), ...); }
        template <class T> void list(std::vector<T>& v) {
            uint32_t n = (uint32_t)v.size();
            plain(n);
            if (out == nullptr) v.resize(n);
            if (n != 0) bytes((void*)v.data(), n * sizeof(T));
        }
        void all() {
            plain(sound_seed, narrow, mini, whole, records_old, scene_overlay, under_way, lone, loading, softly, soft_models, soft_place, curve_mp1, clock_at);
            plain(who::any, who::open, who::duel, who::dance_button, who::open1, mpu_pick::hero, mpu_pick::alone, mpu_pick::each);
            list(records);
            list(pictures::was);
            if (out == nullptr) for (uint32_t w : scaled_words) scaled_map[w] = 0;
            list(scaled_words);
            if (out == nullptr) for (uint32_t w : scaled_words) scaled_map[w] = 1;
            // (field by field: what lies between a Mirror's is anything)
            for (Mirror& m : mirrors) plain(m.last, m.copied);
            for (mpu_pick::Pair& p : mpu_pick::pairs) {
                plain(p.looked_up, p.scan, p.sure, p.spoke, p.current, p.counting);
                list(p.reads);
                list(p.models);
            }
        }
    };
}
void mpu_vm_state_save(std::vector<uint8_t>& out) {
    if (base == 0) return;
    Kept k;
    k.out = &out;
    k.all();
}
void mpu_vm_state_load(const uint8_t* from, size_t size) {
    if (size == 0) return;
    Kept k;
    k.in = from;
    k.end = from + size;
    k.all();
}

// The game starts over in place (a match online): its memory is as at power-on, and the window is not there any more.
void mpu_vm_forget() {
    base = 0;
    game = -1;
    scene_overlay = 0;
    mp_models_carried(false);
    for (auto& k : kept) k.clear();
    pictures::undo.clear();
    pictures::on = false;
    mini = under_way = false;
    sound_seed = 1;
    redirects.clear();
    overlay_redirects.clear();
    mirrors.clear();
    records_old = true;
    whole = lone = loading = softly = curve_mp1 = false;
    narrow = Halves;
    clock_at = 0;
    world = 1.0f;
    records.clear();
    aliases.clear();
    for (uint32_t w : scaled_words) if (w < scaled_map.size()) scaled_map[w] = 0;
    scaled_words.clear();
    soft_models.reset();
    std::fill(std::begin(soft_place), std::end(soft_place), false);
}
