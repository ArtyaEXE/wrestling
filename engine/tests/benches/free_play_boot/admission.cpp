#include "cmos_settings.h"
#include "core.h"
#include "xlat/eq.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>

namespace {
using namespace wwf;
namespace L = eq::link;
constexpr auto record = L::STREAK_TABLE_ORIGIN + L::HS_SIZE;  // first visible win streak
constexpr auto custom_record = [] {
    std::array<uint8_t, 10> bytes{0, 0, 0, 0x42, 'L', 'O', 'C', 'A', 'L', 0};
    unsigned sum = 0;
    for (auto byte : bytes) sum += byte;
    bytes.back() = static_cast<uint8_t>(~sum);  // HSTD::FORM_HS_CKSUM
    return bytes;
}();

void write_byte(Core &core, uint32_t at, uint8_t value)
{
    core.poke32(at, (core.peek32(at) & 0xffffff00u) | value);
}

uint32_t read_value(const Core &core, uint32_t at, unsigned bytes)
{
    uint32_t value = 0;
    for (unsigned i = 0; i < bytes; ++i)
        value = (value << 8) | (core.peek32(at + i * L::C_BYTE_SIZE) & 255);
    return value;
}

bool saved_values(const Core &core)
{
    if (read_value(core, L::ADJUSTORG + eq::audit::ADJDIFF * L::ADJ_SIZE, 4) != 7 ||
        read_value(core, L::ADJUSTORG + eq::audit::ADJPRICE * L::ADJ_SIZE, 4) != 3 ||
        read_value(core, L::COIN_CKSUM, 1) != 0x61) return false;
    for (unsigned i = 0; i < custom_record.size(); ++i)
        if (read_value(core, record + i * L::C_BYTE_SIZE, 1) != custom_record[i]) return false;
    return true;
}

bool play(Core &core, unsigned first, std::string &error)
{
    const auto status = core.symbol("PSTATUS"), previous = core.symbol("OLD_PSTATUS");
    const auto mask = 1u << first;
    // AUD_CONTTAKN records accepted continues. Each CMOS audit holds a long and a word checksum.
    const auto continues = eq::sys::CMOS + eq::audit::AUD_CONTTAKN * 6 * L::C_BYTE_SIZE;
    if (!core.step({})) { error = core.error(); return false; }
    if (!status || !previous || read_value(core, L::ADJUSTORG + eq::audit::ADJFREPL * L::ADJ_SIZE, 4) != 1 ||
        (first == 1 && !saved_values(core))) {
        error = "free-play adjustment or saved data at boot";
        return false;
    }
    const auto initial_continues = read_value(core, continues, 4);
    bool solo_match = false, offered = false, continued = false;
    for (int frame = 1; frame < 24000; ++frame) {
        const auto players = core.peek32(status) & 3;
        const auto state = core.game_state();
        if (state == eq::game::INGAME && players == mask) solo_match = true;
        if (solo_match && state == eq::game::INSELECT && !players && (core.peek32(previous) & mask)) offered = true;
        if (offered && players == mask && read_value(core, continues, 4) == initial_continues + 1) continued = true;
        if (continued && state == eq::game::INGAME && players == 3) {
            if (first == 1 && !saved_values(core)) { error = "saved data after Continue"; return false; }
            std::printf("P%u continued and P%u joined at zero credits, two-player match by frame %d\n",
                        first + 1, 2 - first, frame);
            return true;
        }
        if (read_value(core, L::CREDITS, 1)) { error = "unexpected credit"; return false; }
        ArcadeInput in;
        if (frame == 300 || (offered && !continued && frame % 12 == 0)) in.player[first] = BTN_START;
        if (continued && players == mask && frame % 12 == 0) in.player[1 - first] = BTN_START;
        if (state == eq::game::INSELECT && frame % 48 == 6) {
            for (unsigned p = 0; p < 2; ++p) if (players & (1u << p)) in.player[p] |= BTN_PUNCH;
        }
        if (!core.step(in)) { error = core.error(); return false; }
    }
    std::fprintf(stderr, "P%u solo %d offered %d continued %d state %d players %u\n", first + 1, solo_match,
                 offered, continued, core.game_state(), core.peek32(status) & 3);
    error = "two-player match after Continue timed out";
    return false;
}
}

int check_admission()
{
    const auto dir = "entry-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    if (!std::filesystem::create_directory(dir)) return 2;
    CoreConfig cfg;
    cfg.prog_dir = "../../xlat";
    cfg.gen_dir = "../../xlat/gen";
    cfg.img_dir = WWF_BENCH_IMAGES;
    cfg.cmos_path = dir + "/players.cmos";
    for (unsigned first = 0; first < 2; ++first) {
        Core core;
        std::string error;
        if (!core.init(cfg, error) || !play(core, first, error)) {
            std::fprintf(stderr, "%s (%s)\n", error.c_str(), dir.c_str());
            return 1;
        }
        if (first == 0) {
            if (!cmos_set_adjust(core, eq::audit::ADJDIFF, 7, error) ||
                !cmos_set_adjust(core, eq::audit::ADJPRICE, 3, error) ||
                !cmos_set_adjust(core, eq::audit::ADJFREPL, 0, error)) return 2;
            write_byte(core, L::COIN_CKSUM, 0x61);  // a credit check would repair this
            for (unsigned i = 0; i < custom_record.size(); ++i)
                write_byte(core, record + i * L::C_BYTE_SIZE, custom_record[i]);
            cfg.dip_on = 0x0100;  // DPUSECMOS: the cabinet would select the saved paid settings
        }
    }
    {
        Core reopened;
        std::string error;
        if (!reopened.init(cfg, error) || !saved_values(reopened)) {
            std::fprintf(stderr, "saved settings, score or coin data after shutdown (%s) %s\n", dir.c_str(), error.c_str());
            return 1;
        }
    }
    std::filesystem::remove(cfg.cmos_path);
    std::filesystem::remove(dir);
    return 0;
}
