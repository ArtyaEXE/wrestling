// The operator's settings, written into the game's CMOS the way its own adjustment pages do (instead of the service
// menu, which the port leaves out): adjustment values and the custom message, then the two checksums (F_ADC_S).
#pragma once

#include <cstdint>
#include <string>

namespace wwf {

class Core;
// Cold boot validates adjustments and ROM identity, repairing factory settings and audits when necessary.
// Returns the adjustment checksum produced by CMOS_VAL.
bool initialize_free_play_cmos(Core &core, uint32_t &checksum, std::string &error);

// Adjustment n (AUDIT.EQU ADJ...: 14 difficulty, 19 free play, ...) = value. Fails (message in error) if the CMOS
// does not hold a valid adjustment block where expected (checked before writing).
bool cmos_set_adjust(Core &core, int n, uint32_t value, std::string &error);
// The adjustment's value, after the same validity check.
bool cmos_get_adjust(const Core &core, int n, uint32_t &value, std::string &error);
// The custom message shown in the attract mode (show_operatormsg): up to 3 lines of 25 characters, '|' between
// lines; marks it valid (VALID_CUSTOM = 0EABCh).
bool cmos_set_message(Core &core, const std::string &text, std::string &error);

}  // namespace wwf
