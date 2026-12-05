// The compatibility destinations for the reset, DMA, display and trap entry points (the machine's
// trap targets). With translated code the original's vector word in ROM is the answer; without it
// the standalone game's bound symbol is.
#include "game/vector_table.h"

#include "game/io_access.h"

#include <iterator>
#include "game/state_access.h"
#include "game/execution.h"

namespace wwf::game {

namespace {

constexpr const char *kNames[] = {
    "init_prog", "dma_irq", "wrom_int", "trap3_handler", "badtrap4", "badtrap5", "badtrap6", "badtrap7",
    "badtrap8", "badtrap9", "DIRQ", "badtrap11", "badtrap12", "badtrap13", "badtrap14", "badtrap15",
    "badtrap16", "badtrap17", "badtrap18", "badtrap19", "badtrap20", "badtrap21", "badtrap22", "badtrap23",
    "badtrap24", "badtrap25", "badtrap26", "badtrap27", "badtrap28", "badtrap29", "badtrap30", "badtrap31",
};

}  // namespace

uint32_t trap_target(machine::Machine &m, int number)
{
    const auto index = static_cast<uint32_t>(number);
    if (translated_modules() && index < std::size(kNames)) return read_device(m, 0xffffffe0u - 32u * index, 32);
    if (index < std::size(kNames)) {
        if (const auto target = symbol(m, kNames[index])) return target;
    }
    return read_device(m, 0xffffffe0u - 32u * index, 32);
}

}  // namespace wwf::game
