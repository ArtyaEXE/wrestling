// The game's adjustment block in CMOS (LINK.EQU, AUDIT.ASM FORM_ADC / form_crc32 / F_ADC_S). CMOS holds one byte in
// the low half of each 16-bit word (C_BYTE_SIZE = 10h bits); adjustments are longs, high byte first.
#include "cmos_settings.h"

#include "core.h"

namespace wwf {

namespace {

constexpr uint32_t kAdjustOrg = 0x01404000u;                   // ADJUSTORG = CMOS + HALF_PAGE
constexpr int kAdjusts = 35;                                   // N_ADJUSTS
constexpr uint32_t kByte = 0x10;                               // C_BYTE_SIZE
constexpr uint32_t kMessage = kAdjustOrg + kAdjusts * 4 * kByte;   // CUSTOM_MESSAGE
constexpr int kMsgChars = 26, kMsgLines = 3;                   // CMESS_CHARS, CMESS_LINES
constexpr uint32_t kValid = kMessage + kMsgChars * kMsgLines * kByte;   // VALID_CUSTOM (word)
constexpr uint32_t kEndCk = kValid + 2 * kByte;                // END_CK_REGION
constexpr uint32_t kCksum = kEndCk;                            // ADJ_CKSUM (word)
constexpr uint32_t kCrc32 = kCksum + 2 * kByte + 30 * kByte;   // ADJ_CRC32 = END_ADJ (after NAME_REV, 30 bytes)
constexpr int kCheckBytes = static_cast<int>((kEndCk - kAdjustOrg) / kByte);   // ADJ_BYTES_TO_CHECK

uint8_t rd(const Core &c, uint32_t a) { return static_cast<uint8_t>(c.peek32(a) & 0xFF); }
void wr(Core &c, uint32_t a, uint8_t v) { c.poke32(a, (c.peek32(a) & 0xFFFF0000u) | v); }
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
void sums(const Core &c, uint32_t &cksum, uint32_t &crc)
{
    uint32_t s = 0, r = 0;
    for (int i = 0; i < kCheckBytes; i++) {
        const uint8_t b = rd(c, kAdjustOrg + static_cast<uint32_t>(i) * kByte);
        s += b;
        r ^= b;
        r = r << 1 | r >> 31;
    }
    cksum = ~s & 0xFFFF;
    crc = r;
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
