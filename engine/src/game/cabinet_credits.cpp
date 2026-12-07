// AUDIT.ASM keeps operator adjustments and credit totals in the cabinet's battery-backed memory.
#include "game/integer_math.h"
#include "game/cmos.h"
#include "xlat/eq.h"
#include "game/native_entries.h"

namespace wwf::game {
namespace {
namespace L = eq::link;
native::Probe adjustment("GET_ADJ: cabinet adjustment"), valid("CCCC: coin checksum valid"),
    repaired("CCCC: reset corrupt coin bytes"), no_coins("GET_CREDITS: check free play"),
    free_game("CR_STRTP/CR_CONTP: free play"), paid_game("CR_STRTP/CR_CONTP: check price");

void select_page(gsp_t *c, uint32_t page)
{
    save_register(c, c->r[A1]);
    c->r[A1] = page;
    set_result_flags(c, page);
    { Frame call(c); select_cmos_page(c); }
    c->r[A1] = pop_word(c);
}

bool adjustment_address(gsp_t *c)
{
    { Frame call(c); select_page(c, L::ADJUST_SELECT); }
    c->r[A7] = L::ADJ_SIZE;
    c->r[A7] = low_product(c, c->r[A7], c->r[A0]);
    c->r[A7] = gsp_add(c, c->r[A7], L::ADJUSTORG, 0);
    return true;
}

bool write_adjustment(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A0]); save_register(c, r[A7]);
    { Frame call(c); adjustment_address(c); }
    r[A0] = r[A1]; set_result_flags(c, r[A0]);
    { Frame call(c); write_cmos(c, CmosSize::long_word); }
    r[A7] = pop_word(c); r[A0] = pop_word(c);
    return true;
}

bool coin_checksum_valid(gsp_t *c, bool *valid)
{
    auto &r = c->r;
    for (int reg : {A0,A2,A7}) push_word(c, r[reg]);
    { Frame call(c); select_page(c, L::COIN_SELECT); }
    r[A7] = L::COIN_CKSUM_START;
    uint32_t sum = 0;
    for (unsigned byte = 0; byte < L::COIN_CKSUM_BYTES; ++byte) {
        Frame call(c); read_cmos(c, CmosSize::byte, true);
        sum += r[A0];
    }
    r[A1] = ~sum & 0xff;
    r[A7] = L::COIN_CKSUM;
    { Frame call(c); read_cmos(c, CmosSize::byte); }
    gsp_sub(c, r[A1], r[A0], 0);
    *valid = r[A1] == r[A0];
    for (int reg : {A7,A2,A0}) r[reg] = pop_word(c);
    return true;
}

bool coin_checksum(gsp_t *c)
{
    bool valid;
    return coin_checksum_valid(c, &valid);
}

bool store_checksum(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A0,A1,A7}) push_word(c, r[reg]);
    { Frame call(c); coin_checksum(c); }
    r[A7] = L::COIN_CKSUM;
    r[A0] = r[A1]; set_result_flags(c, r[A0]);
    { Frame call(c); write_cmos(c, CmosSize::byte); }
    for (int reg : {A7,A1,A0}) r[reg] = pop_word(c);
    return true;
}

bool check_coin_data(gsp_t *c)
{
    auto &r = c->r;
    for (int reg : {A0,A1,A2,A7}) push_word(c, r[reg]);
    bool checksum_ok = false;
    { Frame call(c); coin_checksum_valid(c, &checksum_ok); }
    if (checksum_ok) native::hit(valid);
    else {
        native::hit(repaired);
        r[A7] = L::COIN_CKSUM_START; r[A0] = 0;
        for (unsigned i = 0; i < L::COIN_CKSUM_BYTES; ++i) {
            Frame call(c); write_cmos(c, CmosSize::byte, true);
        }
        r[A2] = 0;
        { Frame call(c); store_checksum(c); }
    }
    for (int reg : {A7,A2,A1,A0}) r[reg] = pop_word(c);
    return true;
}

bool check_price_answer(gsp_t *c, unsigned adjustment_index, bool *short_of_credits)
{
    auto &r = c->r;
    save_register(c, r[A0]); save_register(c, r[A1]);
    call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJFREPL}});
    gsp_sub(c, r[A0], 1, 0);
    if (r[A0] != 0) {
        native::hit(free_game);
        *short_of_credits = false;
    } else {
        native::hit(paid_game);
        { Frame call(c); check_coin_data(c); }
        { Frame call(c); select_page(c, L::COIN_SELECT); }
        call_cpp<available_credits>(c);
        r[A1] = r[A0];
        call_cpp<read_adjustment>(c, {{A0, adjustment_index}});
        gsp_sub(c, r[A1], r[A0], 0);
        *short_of_credits = r[A1] < r[A0];
    }
    r[A1] = pop_word(c); r[A0] = pop_word(c);
    return true;
}

bool check_price(gsp_t *c, unsigned adjustment_index)
{
    bool short_of_credits;
    return check_price_answer(c, adjustment_index, &short_of_credits);
}

template<bool (*Body)(gsp_t *)>
int entry(gsp_t *c) { return Body(c) ? returns(c) : 1; }
}

// All CMOS pages share the same physical bank on this board. SET_PAGE and DEF_PAGE both immediately return.
bool select_cmos_page(gsp_t *) { return true; }

uint32_t cabinet_adjustment(gsp_t *c, unsigned index)
{
    native::hit(adjustment);
    return read_cmos_value(c, L::ADJUSTORG + index * L::ADJ_SIZE, CmosSize::long_word);
}

bool read_adjustment(gsp_t *c)
{
    auto &r = c->r;
    native::hit(adjustment);
    save_register(c, r[A1]); save_register(c, r[A7]);
    { Frame call(c); adjustment_address(c); }
    { Frame call(c); read_cmos(c, CmosSize::long_word); }
    r[A7] = restore_register(c); r[A1] = restore_register(c);
    set_result_flags(c, r[A0]);
    return true;
}

void finish_credit_session(gsp_t *c, uint32_t fraction)
{
    if (rd_word(c, fraction)) return;
    check_coin_data(c);
    const auto saved_a0 = c->r[A0], saved_a7 = c->r[A7];
    c->r[A7] = L::CREDITS + L::C_BYTE_SIZE;
    c->r[A0] = 0;
    write_cmos(c, CmosSize::word, true);
    write_cmos(c, CmosSize::word, true);
    write_cmos(c, CmosSize::word);
    c->r[A0] = saved_a0;
    c->r[A7] = saved_a7;
    store_checksum(c);
}

bool available_credits(gsp_t *c)
{
    auto &r = c->r;
    save_register(c, r[A7]);
    { Frame call(c); select_page(c, L::COIN_SELECT); }
    r[A7] = L::CREDITS;
    { Frame call(c); read_cmos(c, CmosSize::byte); }
    if (!r[A0]) {
        native::hit(no_coins);
        save_register(c, r[A0]);
        call_cpp<read_adjustment>(c, {{A0, eq::audit::ADJFREPL}});
        r[A0] = pop_word(c);
    }
    r[A7] = pop_word(c);
    return true;
}

bool checked_credits(gsp_t *c)
{
    // CRED_P calls CCCC, then falls through into GET_CREDITS in the caller's stack frame.
    return call_cpp<check_coin_data>(c) && available_credits(c);
}

bool can_start_with_credits(gsp_t *c) { return check_price(c, eq::audit::ADJCSTRT); }
bool can_continue_with_credits(gsp_t *c) { return check_price(c, eq::audit::ADJCCONT); }
bool can_start_short(gsp_t *c, bool *short_of_credits) { return check_price_answer(c, eq::audit::ADJCSTRT, short_of_credits); }
bool can_continue_short(gsp_t *c, bool *short_of_credits) { return check_price_answer(c, eq::audit::ADJCCONT, short_of_credits); }
bool select_adjustment_page(gsp_t *c) { select_page(c, L::ADJUST_SELECT); return true; }

bool register_cabinet_credits(const SymbolLookup &sym, std::string &error)
{
    const Symbols s{sym, error};
    const std::pair<uint32_t,gsp_native_fn> entries[] = {
        {s("SET_PAGE"),entry<select_cmos_page>}, {s("DEF_PAGE"),entry<select_cmos_page>},
        {s("COIN_PAG"),[](gsp_t *c){ select_page(c,L::COIN_SELECT); return returns(c); }},
        {s("ADJ_PAGE"),entry<select_adjustment_page>},
        {s("ADJPOINT"),entry<adjustment_address>}, {s("GET_ADJ"),entry<read_adjustment>}, {s("PUT_ADJ"),entry<write_adjustment>},
        {s("FORM_COIN_CKSUM"),entry<coin_checksum>}, {s("FORM_COIN_CKSUM_AND_STORE"),entry<store_checksum>},
        {s("CCCC"),entry<check_coin_data>}, {s("CRED_P"),entry<checked_credits>},
        {s("GET_CREDITS"),entry<available_credits>},
        {s("CR_STRTP"),entry<can_start_with_credits>}, {s("CR_CONTP"),entry<can_continue_with_credits>}
    };
    if (!error.empty()) return false;
    for (auto [address, routine] : entries) {
        if (!register_native(address,1,routine,"cabinet credits")) {
            error = "cannot register cabinet credits"; return false;
        }
    }
    return true;
}
}
