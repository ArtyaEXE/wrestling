// The game's adjustment block in CMOS (LINK.EQU, AUDIT.ASM FORM_ADC / form_crc32 / F_ADC_S). CMOS holds one byte in
// the low half of each 16-bit word (C_BYTE_SIZE = 10h bits); adjustments are longs, high byte first.
#include "cmos_settings.h"

#include "core.h"
#include "game/cmos.h"
#include "game/ram_access.h"
#include "xlat/eq.h"

namespace wwf {

namespace {

constexpr uint32_t kAdjustOrg = eq::link::ADJUSTORG;
constexpr int kAdjusts = eq::audit::LAST_ADJUST + 1;
constexpr uint32_t kByte = eq::link::C_BYTE_SIZE;
constexpr uint32_t kMessage = kAdjustOrg + kAdjusts * 4 * kByte;   // CUSTOM_MESSAGE
constexpr int kMsgChars = 26, kMsgLines = 3;                   // CMESS_CHARS, CMESS_LINES
constexpr uint32_t kValid = kMessage + kMsgChars * kMsgLines * kByte;   // VALID_CUSTOM (word)
constexpr uint32_t kEndCk = kValid + 2 * kByte;                // END_CK_REGION
constexpr uint32_t kCksum = kEndCk;                            // ADJ_CKSUM (word)
constexpr uint32_t kName = kCksum + 2 * kByte;
constexpr unsigned kNameBytes = 30;
constexpr uint32_t kCrc32 = kName + kNameBytes * kByte;
constexpr int kCheckBytes = static_cast<int>((kEndCk - kAdjustOrg) / kByte);   // ADJ_BYTES_TO_CHECK

uint8_t rd(const Core &c, uint32_t a) { return static_cast<uint8_t>(c.peek32(a) & 0xFF); }
void wr(Core &c, uint32_t a, uint8_t v) { c.poke32(a, (c.peek32(a) & 0xFFFFFF00u) | v); }
uint32_t rd_bytes(const Core &c, uint32_t a, int n)
{
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v = v << 8 | rd(c, a + static_cast<uint32_t>(i) * kByte);
    return v;
}
void wr_bytes(Core &c, uint32_t a, int n, uint32_t v)
{
    for (int i = n - 1; i >= 0; i--, v >>= 8) wr(c, a + static_cast<uint32_t>(i) * kByte, static_cast<uint8_t>(v));
}

// FORM_ADC: the bytes summed, complemented, 16 bits. form_crc32: each byte xored in, then rotated left by 1.
template<class ReadByte>
void adjustment_sums(ReadByte read_byte, uint32_t &cksum, uint32_t &crc)
{
    uint32_t s = 0, r = 0;
    for (int i = 0; i < kCheckBytes; i++) {
        const uint8_t b = read_byte(kAdjustOrg + static_cast<uint32_t>(i) * kByte);
        s += b;
        r ^= b;
        r = r << 1 | r >> 31;
    }
    cksum = ~s & 0xFFFF;
    crc = r;
}

void sums(const Core &c, uint32_t &cksum, uint32_t &crc)
{
    adjustment_sums([&](uint32_t addr) { return rd(c, addr); }, cksum, crc);
}

bool check(const Core &c, std::string &error)
{
    uint32_t s, r;
    sums(c, s, r);
    if (s != rd_bytes(c, kCksum, 2) || r != rd_bytes(c, kCrc32, 4)) {
        error = "CMOS adjustments not valid yet (write them after the game has set them up at power-on)";
        return false;
    }
    return true;
}

void seal(Core &c)                                             // F_ADC_S
{
    uint32_t s, r;
    sums(c, s, r);
    wr_bytes(c, kCksum, 2, s);
    wr_bytes(c, kCrc32, 4, r);
}

}  // namespace

uint32_t game::store_master_volume(gsp_t *c, uint32_t level)
{
    write_cmos_value(c, kAdjustOrg + eq::audit::ADJVOLUME * eq::link::ADJ_SIZE, level, CmosSize::long_word);
    uint32_t sum, crc;
    adjustment_sums([c](uint32_t addr) { return game::read_raw(c, addr, 8); }, sum, crc);
    write_cmos_value(c, kCksum, sum, CmosSize::word);
    write_cmos_value(c, kCrc32, crc, CmosSize::long_word);
    return crc;
}

bool initialize_free_play_cmos(Core &core, uint32_t &checksum, std::string &error)
{
    namespace A = eq::audit;
    namespace L = eq::link;
    const auto rom_name = core.symbol("ROM_NAME");
    if (!rom_name) {
        error = "free-play CMOS: missing ROM_NAME";
        return false;
    }
    const auto valid = [&] {
        uint32_t crc;
        sums(core, checksum, crc);
        if (rd_bytes(core, kCrc32, 4) != crc || rd_bytes(core, kCksum, 2) != checksum) return false;
        for (unsigned i = 0; i < kNameBytes; ++i) {
            const auto ch = rd(core, rom_name + i * 8);
            if (rd(core, kName + i * kByte) != ch) return false;
            if (!ch) break;
        }
        return true;
    };
    if (valid()) return true;

    const auto factory = core.symbol("FACTORY_TABLE"), prices = core.symbol("CSELCT");
    const auto bad_audit = core.symbol("BAD_AUD");
    const auto prices_end = core.symbol("USADIP");  // first table following CSELCT
    constexpr unsigned price_stride = 17 * 16 + 5 * 32 + 16 + 32;  // MENU.EQU CS_SIZE
    if (!factory || !bad_audit || !prices || prices_end <= prices || (prices_end - prices) % price_stride) {
        error = "free-play CMOS: missing factory data or inconsistent CSELCT bounds";
        return false;
    }
    // TEST::opmsg_clr advances once in WC_BYTEI and once by CMESS_LINE_SIZE.
    for (int line = 0; line < kMsgLines; ++line)
        wr(core, kMessage + line * (kMsgChars + 1) * kByte, 0);
    wr_bytes(core, kValid, 2, 0);

    // Preserve the factory image's NO_CREDS marker for compatibility with arcade saves.
    unsigned coins = 0;
    for (unsigned i = 0; i < L::COIN_CKSUM_BYTES; ++i) coins += rd(core, L::COIN_CKSUM_START + i * kByte);
    wr(core, L::COIN_CKSUM, static_cast<uint8_t>(0u - coins));

    const auto set_adjustment = [&](unsigned n, uint32_t value) {
        wr_bytes(core, kAdjustOrg + n * L::ADJ_SIZE, 4, value);
    };
    for (unsigned i = 0; i < kAdjusts; ++i)
        set_adjustment(i, core.peek32(factory + i * 16) & 0xffff);
    const auto price = rd_bytes(core, kAdjustOrg + A::ADJPRICE * L::ADJ_SIZE, 4);
    auto row = prices;
    if (price && price <= (prices_end - prices) / price_stride) row += (price - 1) * price_stride;
    for (unsigned index : {A::ADJLMULT, A::ADJCMULT, A::ADJRMULT, A::ADJXMULT, A::ADJDBVMULT,
                           A::ADJCUNIT, A::ADJBUNIT, A::ADJMUNIT, A::ADJCSTRT, A::ADJCCONT,
                           A::ADJCDIV, A::ADJFRAC, A::ADJLTOTMULT, A::ADJCTOTMULT, A::ADJRTOTMULT,
                           A::ADJXTOTMULT, A::ADJBTOTMULT}) {
        set_adjustment(index, static_cast<int16_t>(core.peek32(row)));
        row += 16;
    }
    set_adjustment(A::ADJVIRGIN, 1);
    set_adjustment(A::ADJ1ST6, 1);
    seal(core);
    for (unsigned i = 0; i < kNameBytes; ++i) {
        const auto ch = rd(core, rom_name + i * 8);
        wr(core, kName + i * kByte, ch);
        if (!ch) break;
    }
    // CLR_AUD clears audit numbers 1 through N_AUDITS-1, including each record's checksum.
    core.poke32(bad_audit, core.peek32(bad_audit) & 0xffff0000u);
    for (unsigned audit = 1; audit < 110; ++audit) {
        const auto record = eq::sys::CMOS + audit * 6 * kByte;
        wr_bytes(core, record, 4, 0);
        wr_bytes(core, record + 4 * kByte, 2, 0xffff);
    }
    // The board maps the write-enable latch to the last word of the persisted CMOS image.
    const auto latch_pair = eq::sys::CMOSWE - 16;
    core.poke32(latch_pair, core.peek32(latch_pair) | 0xffff0000u);
    if (valid()) return true;
    error = "free-play startup: factory adjustments did not validate";
    return false;
}

bool cmos_get_adjust(const Core &core, int n, uint32_t &value, std::string &error)
{
    if (n <= 0 || n >= kAdjusts) {
        error = "adjustment number out of range: " + std::to_string(n);
        return false;
    }
    if (!check(core, error)) return false;
    value = rd_bytes(core, kAdjustOrg + static_cast<uint32_t>(n) * 4 * kByte, 4);
    return true;
}

bool cmos_set_adjust(Core &core, int n, uint32_t value, std::string &error)
{
    if (n <= 0 || n >= kAdjusts) {
        error = "adjustment number out of range: " + std::to_string(n);
        return false;
    }
    if (!check(core, error)) return false;
    wr_bytes(core, kAdjustOrg + static_cast<uint32_t>(n) * 4 * kByte, 4, value);
    seal(core);
    return true;
}

bool cmos_set_message(Core &core, const std::string &text, std::string &error)
{
    if (!check(core, error)) return false;
    std::string lines[kMsgLines];
    int l = 0;
    for (char ch : text) {
        if (ch == '|') {
            if (++l == kMsgLines) break;
        } else if (lines[l].size() < kMsgChars - 1) {
            lines[l] += ch;
        }
    }
    for (int i = 0; i < kMsgLines; i++)
        for (int j = 0; j < kMsgChars; j++)
            wr(core, kMessage + static_cast<uint32_t>(i * kMsgChars + j) * kByte,
               j < static_cast<int>(lines[i].size()) ? static_cast<uint8_t>(lines[i][j]) : 0);
    wr_bytes(core, kValid, 2, 0xEABC);
    seal(core);
    return true;
}

}  // namespace wwf
