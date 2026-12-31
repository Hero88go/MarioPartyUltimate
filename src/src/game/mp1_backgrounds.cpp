// Mario Party's board pictures, decoded in this program by the game's own decoder (RecompiledPatches/mp1_hvq.c), where the
// Mario Party helper that makes them elsewhere can't be started (Android). The file is the helper's, byte for byte
// (engines/mp1/src/game/ultimate_helper.cpp says what is in it).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>
extern "C" {
#include "recomp.h"
void mp1hvq_init(uint8_t* rdram, recomp_context* ctx);
void mp1hvq_tile(uint8_t* rdram, recomp_context* ctx);
}

namespace fs = std::filesystem;

bool mpu_make_mp1_backgrounds(const fs::path& rom_file, const fs::path& out_file) {
    constexpr size_t RomSize = 0x2000000;
    std::vector<uint8_t> rom(RomSize);
    if (!std::ifstream(rom_file, std::ios::binary).read(reinterpret_cast<char*>(rom.data()), RomSize)) return false;
    if (rom[0] == 0x37) for (size_t i = 0; i < RomSize; i += 2) std::swap(rom[i], rom[i + 1]);
    if (rom[0] == 0x40) for (size_t i = 0; i < RomSize; i += 4) { std::swap(rom[i], rom[i + 3]); std::swap(rom[i + 1], rom[i + 2]); }

    std::vector<uint8_t> memory(0x800000);
    uint8_t* rdram = memory.data();
    auto put = [&](uint32_t to, uint32_t from, uint32_t size) { for (uint32_t i = 0; i < size; i++) MEM_B(i, (gpr)(int32_t)to) = (int8_t)rom[from + i]; };
    auto word = [&](uint32_t at) { return uint32_t(rom[at]) << 24 | rom[at + 1] << 16 | rom[at + 2] << 8 | rom[at + 3]; };
    const uint32_t entry = word(8);
    put(entry, 0x1000, 0x100000);  // the game's code and data, as its boot loads it
    constexpr uint32_t Tile = 0x80600000, Pixels = 0x80610000, Work = 0x80620000, Stack = 0x80700000;
    recomp_context ctx{};
    auto start = [&] { ctx = {}; ctx.r29 = (gpr)(int32_t)Stack; ctx.f_odd = &ctx.f0.u32h; };
    start();
    mp1hvq_init(rdram, &ctx);

    constexpr uint32_t Store = 0xFE2310;
    constexpr int Pictures = 105, Boards[8] = { 0, 7, 18, 27, 39, 47, 56, 68 };
    std::vector<uint8_t> out{ 'M', 'P', 'U', '1', 'B', 'G', '0', '2' };
    auto put32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) out.push_back(uint8_t(v >> (8 * i))); };
    put32(0);
    uint32_t count = 0;
    for (int b = 0; b < 8 + Pictures; b++) {
        const int picture = b < 8 ? Boards[b] : b - 8;
        bool had = false;
        for (int k = 0; b >= 8 && k < 8; k++) had = had || Boards[k] == picture;
        if (had) continue;
        const uint32_t base = Store + word(Store + 4 * (1 + picture)), n = word(base);
        if (n < 3 || n > 500) continue;
        put32(uint32_t(picture));
        put32(n - 2);
        const uint32_t header = base + word(base + 4);
        out.insert(out.end(), rom.begin() + header, rom.begin() + header + 0x40);
        for (uint32_t t = 1; t <= n - 2; t++) {
            const uint32_t from = word(base + 4 * (t + 1)), size = std::min<uint32_t>(word(base + 4 * (t + 2)) - from, 0x4000);
            put(Tile, base + from, (size + 15) & ~15u);
            start();
            ctx.r4 = (gpr)(int32_t)Tile; ctx.r5 = (gpr)(int32_t)Pixels; ctx.r6 = 0x40; ctx.r7 = (gpr)(int32_t)Work;
            mp1hvq_tile(rdram, &ctx);
            for (int i = 0; i < 64 * 48; i++) {
                const uint16_t v = MEM_HU(i * 2, (gpr)(int32_t)Pixels);
                out.push_back(uint8_t(v >> 8));
                out.push_back(uint8_t(v));
            }
        }
        count++;
    }
    for (int i = 0; i < 4; i++) out[8 + i] = uint8_t(count >> (8 * i));
    std::error_code ec;
    fs::create_directories(out_file.parent_path(), ec);
    fs::path tmp = out_file;
    tmp += ".tmp";
    if (!std::ofstream(tmp, std::ios::binary | std::ios::trunc).write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()))) return false;
    fs::rename(tmp, out_file, ec);
    return !ec;
}
#ifdef MP1_HVQ_TEST
extern "C" void do_break(uint32_t) {}
int main(int, char** v) { return mpu_make_mp1_backgrounds(v[1], v[2]) ? 0 : 1; }
#endif
