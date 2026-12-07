#pragma once
#include "game/game.h"

namespace wwf::game {
enum class CmosSize : unsigned { byte = 1, word = 2, long_word = 4 };
uint32_t read_cmos_value(gsp_t *c, uint32_t address, CmosSize size);
void read_cmos(gsp_t *c, CmosSize size, bool advance = false);
void add_game_counter(gsp_t *c, unsigned id, uint32_t amount, uint32_t bad_audit);
void increment_game_counter(gsp_t *c, unsigned id, uint32_t bad_audit);
uint32_t audit_checksum(uint32_t value);
uint32_t read_game_counter(gsp_t *c, unsigned id, uint32_t bad_audit);
void store_game_counter(gsp_t *c, unsigned id, uint32_t value, unsigned bad);
void write_cmos(gsp_t *c, CmosSize size, bool advance = false);
void write_cmos_value(gsp_t *c, uint32_t address, uint32_t value, CmosSize size);
bool read_adjustment(gsp_t *c);
uint32_t cabinet_adjustment(gsp_t *c, unsigned index);
uint32_t store_master_volume(gsp_t *c, uint32_t level);
void finish_credit_session(gsp_t *c, uint32_t fraction);
bool available_credits(gsp_t *c);
bool checked_credits(gsp_t *c);
bool can_start_with_credits(gsp_t *c);
bool can_continue_with_credits(gsp_t *c);
bool can_start_short(gsp_t *c, bool *short_of_credits);
bool can_continue_short(gsp_t *c, bool *short_of_credits);
bool select_cmos_page(gsp_t *c);
bool select_adjustment_page(gsp_t *c);
bool register_cabinet_credits(const SymbolLookup &sym, std::string &error);
bool register_cmos_access(const SymbolLookup &sym, std::string &error);
}
