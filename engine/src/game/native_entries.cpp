// The game's native entries: the table the game modules register into and the machine's dispatch asks.
#include "game/native_entries.h"
#include "game/execution.h"

#include <cstring>
#include <unordered_set>

namespace wwf::game {
namespace {

constexpr int kMaxNativeEntries = 4096;
gsp_native entries[kMaxNativeEntries];  // by address
int entry_count = 0;
int visible_count = 0;
std::unordered_set<uint32_t> direct_entries;

}

int register_native(uint32_t address, int32_t max_insns, gsp_native_fn fn, const char *name)
{
    if (entry_count >= kMaxNativeEntries || !fn || max_insns < 1) return 0;
    int i = entry_count;
    while (i > 0 && entries[i - 1].addr > address) i--;
    if (i > 0 && entries[i - 1].addr == address) return 0;
    std::memmove(&entries[i + 1], &entries[i], static_cast<size_t>(entry_count - i) * sizeof entries[0]);
    entries[i] = gsp_native{address, max_insns, fn, name, 0, 0};
    entry_count++;
    visible_count = entry_count;
    // The standalone player has no generated code to fall back to: every game entry is entered
    // directly there (a timed hook was only ever reached from the generated code it replaced).
    if (!translated_modules()) direct_entries.insert(address);
    return 1;
}

int register_native_entry(uint32_t address, gsp_native_fn fn, const char *name)
{
    if (!register_native(address, 1, fn, name)) return 0;
    direct_entries.insert(address);
    return 1;
}

void clear_natives()
{
    entry_count = 0;
    visible_count = 0;
    direct_entries.clear();
}

gsp_native *find_native(uint32_t address)
{
    int lo = 0, hi = visible_count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (entries[mid].addr < address) lo = mid + 1;
        else if (entries[mid].addr > address) hi = mid - 1;
        else return &entries[mid];
    }
    return nullptr;
}

gsp_native *find_native_entry(uint32_t address)
{
    return direct_entries.count(address) ? find_native(address) : nullptr;
}

bool is_direct_native(uint32_t address)
{
    return direct_entries.count(address) != 0;
}

bool has_natives()
{
    return visible_count != 0;
}

int native_count()
{
    return visible_count;
}

void set_native_count(int count)
{
    visible_count = count < 0 ? 0 : count > entry_count ? entry_count : count;
}

const gsp_native *native_list(int *count)
{
    *count = visible_count;
    return entries;
}

}  // namespace wwf::game
