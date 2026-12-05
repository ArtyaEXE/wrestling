#include "cmos_settings.h"
#include "core.h"
#include "game/game.h"
#include "machine/machine.h"
#include "xlat/eq.h"
#include <cstdio>
#include <vector>

namespace {
using namespace wwf;
using namespace game;
using Image = std::vector<uint32_t>;
constexpr auto base = machine::kCmosBase;

Image snapshot(const Core &core)
{
    Image words(machine::kCmosBytes / 4);
    for (unsigned i = 0; i < words.size(); ++i) words[i] = core.peek32(base + 32 * i);
    return words;
}

bool compare(const char *name, const Image &input, bool expect_repair, const CoreConfig &cfg, std::string &error)
{
    machine::Machine original;
    if (!original.init(cfg.prog_dir, error)) return false;
    auto *cpu = &original.cpu;
    gsp_native_clear();
    game_ram_bytes = original.ram.data();
    gsp_set_st(cpu, 0x30);
    cpu->r[SP] = eq::sys::STCKST;
    for (unsigned i = 0; i < input.size(); ++i) gsp_wr(cpu, base + i * 32, 32, input[i]);
    const auto bad_audit = original.symbol("BAD_AUD");
    wr_long(cpu, bad_audit, 0xa53c1234);
    const auto run = [&](const char *routine) { return call(cpu, original.symbol(routine)); };
    if (!run("CMOS_VAL") || (!cpu->z) != expect_repair) {
        error = std::string(name) + ": unexpected original validation result";
        return false;
    }
    if (expect_repair) {
        cpu->r[A0] = 0;
        if (!run("FAC_SET") || !run("CLR_AUD") || !run("CMOS_VAL") || !cpu->z) {
            error = std::string(name) + ": original recovery failed";
            return false;
        }
    }
    const auto expected_flag = rd_long(cpu, bad_audit);
    Core port;
    if (!port.init(cfg, error)) return false;
    for (unsigned i = 0; i < input.size(); ++i) port.poke32(base + i * 32, input[i]);
    port.poke32(bad_audit, 0xa53c1234);
    uint32_t checksum;
    if (!initialize_free_play_cmos(port, checksum, error)) return false;
    if (checksum != cpu->r[A1] || port.peek32(bad_audit) != expected_flag) {
        error = std::string(name) + ": checksum register or audit flag differs";
        return false;
    }
    for (unsigned i = 0; i < input.size(); ++i) {
        const auto at = base + 32 * i;
        const auto expected = gsp_rd(cpu, at, 32), actual = port.peek32(at);
        if (actual != expected) {
            std::fprintf(stderr, "%s CMOS at %08x original %08x C++ %08x\n", name, at, expected, actual);
            error = "CMOS image differs";
            return false;
        }
    }
    return true;
}
}

int check_free_play_settings()
{
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.natives = false;
    std::string error;
    Image custom;
    {
        Core source;
        if (!source.init(cfg, error) || !source.step({}) ||
            !cmos_set_adjust(source, eq::audit::ADJDIFF, 7, error) ||
            !cmos_set_message(source, "FIRST|SECOND|THIRD", error)) {
            std::fprintf(stderr, "custom settings fixture: %s %s\n", error.c_str(), source.error().c_str());
            return 2;
        }
        custom = snapshot(source);
    }
    // Mark unused upper bytes, audit endpoints, other records, coin data and the write-enable word.
    for (auto &word : custom) word |= 0xa5005a00;
    for (unsigned i : {0u, 3u, 327u, 330u, 2048u, (eq::link::COIN_CKSUM_START - base) / 32})
        custom[i] ^= 0x00390061;
    custom.back() = 0x33221100;
    struct Case { const char *name; int byte; };
    // Byte positions below count the low bytes at 16-bit intervals from ADJUSTORG (LINK.EQU).
    for (Case test : {Case{"empty", -2}, {"custom", -1}, {"adjustment", 0}, {"message", 140},
                      {"valid-custom", 219}, {"stored sum", 220}, {"revision", 222},
                      {"revision terminator", 222 + 29}, {"stored CRC", 252}}) {
        auto input = test.byte == -2 ? Image(custom.size()) : custom;
        if (test.byte >= 0) {
            const auto addr = eq::link::ADJUSTORG + test.byte * 16;
            input[(addr - base) / 32] ^= 1u << ((addr - base) % 32);
        }
        if (!compare(test.name, input, test.byte != -1, cfg, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
    }
    std::puts("Free-play validation and recovery matched original CMOS images in nine cases");
    return 0;
}
