#pragma once
#include <cstdint>

#include "cpu/gsp.h"
#include "game/native_entries.h"

namespace wwf::game {

// The game's native entries (docs/AUDIT.md 4): the address of an original routine -> its C++ implementation, with the
// instruction budget a timed entry may spend (it declines when the budget does not hold) and the counters the report
// reads. The game code registers into this table and asks it; the machine's GSP_NATIVE reaches the same table through
// its thin C wrappers, so the game's modules no longer call the CPU's registry.
int register_native(uint32_t address, int32_t max_insns, gsp_native_fn fn, const char *name);
// An unconditional entry: it takes every invocation and accounts for its own slice.
int register_native_entry(uint32_t address, gsp_native_fn fn, const char *name);
void clear_natives();
gsp_native *find_native(uint32_t address);
gsp_native *find_native_entry(uint32_t address);
bool is_direct_native(uint32_t address);
bool has_natives();
// The comparison benches run one side without the natives: this limits what the lookups see without dropping the
// registrations, exactly as the old machine counter did.
int native_count();
void set_native_count(int count);
const gsp_native *native_list(int *count);

}  // namespace wwf::game
