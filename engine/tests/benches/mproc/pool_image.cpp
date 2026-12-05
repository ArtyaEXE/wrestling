#include "../machine_compare.h"
#include "xlat/eq.h"

int check_pool_image()
{
    using namespace wwf;
    using namespace game;
    machine::Machine original, native;
    std::string error;
    if (!original.init("../../xlat", error) || !native.init("../../xlat", error) || !native.bind_process_pool(error)) return 2;
    const auto pool = native.cpu.process_ram_base;
    const auto fill_shadow = [&](uint32_t start, size_t length) {
        std::fill_n(native.ram.data() + (start - machine::kRamBase) / 8, length, uint8_t{0xd6});
    };
    const auto intact_shadow = [&](uint32_t start, size_t length) {
        const auto *bytes = native.ram.data() + (start - machine::kRamBase) / 8;
        return std::all_of(bytes, bytes + length, [](uint8_t byte) { return byte == 0xd6; });
    };
    unsigned cases = 0;
    const auto check = [&](uint32_t addr, int width) {
        const auto value = (addr * 0x846ca68bu) ^ (uint32_t(width) * 13u);
        game_ram_bytes = original.ram.data();
        gsp_wr(&original.cpu, addr, width, value);
        const auto expected = gsp_rd(&original.cpu, addr, width);
        game_ram_bytes = native.ram.data();
        gsp_wr(&native.cpu, addr, width, value);
        if (gsp_rd(&native.cpu, addr, width) != expected) {
            std::fprintf(stderr, "Process RAM field differs at %08x width %d\n", addr, width);
            return false;
        }
        ++cases;
        return true;
    };
    for (auto *m : {&original, &native}) m->cpu.r[SP] = eq::sys::STCKST;
    fill_shadow(machine::kRamBase, ProcessPool::head_bytes);
    for (uint32_t bit = 0; bit <= GSP_PROCESS_HEADS_BITS + 7; ++bit)
        for (int width : {1, 7, 8, 16, 23, 32})
            if (!check(machine::kRamBase + bit, width)) return 1;
    for (unsigned index = 0; index < ProcessPool::count; ++index) {
        const auto start = pool + ProcessPool::offset_of(index);
        fill_shadow(start, ProcessSlot::bytes);
        for (int bit : {-31, -24, -9, -8, -1, 0, 4, 16, 31, 32, 48, 51, 64, 127, 191, 224, 239, 255, 256})
            for (int width : {1, 7, 8, 16, 23, 32})
                if (!check(start + bit, width)) return 1;
        if (!intact_shadow(start, ProcessSlot::bytes)) {
            std::fprintf(stderr, "Process slot %u used the old RAM backing\n", index);
            return 1;
        }
        if (index < ProcessPool::normal_count) {
            const auto taunt = start + eq::plyr::PLYR_TYPE;
            fill_shadow(taunt, sizeof(uint32_t));
            for (int bit = -31; bit < 32; ++bit)
                for (int width : {1, 7, 8, 16, 23, 32})
                    if (!check(taunt + bit, width)) return 1;
            if (!intact_shadow(taunt, sizeof(uint32_t))) {
                std::fprintf(stderr, "Reused taunt word in slot %u used the old RAM backing\n", index);
                return 1;
            }
        }
    }
    if (!intact_shadow(machine::kRamBase, ProcessPool::head_bytes) || !machine_comparison::same(original, native)) return 1;

    const char *file = "mproc_pool_projection.state";
    for (auto *source : {&original, &native}) {
        if (!source->save_state(file)) return 2;
        for (bool cpp : {false, true}) {
            machine::Machine restored;
            if (!restored.init("../../xlat", error) || (cpp && !restored.bind_process_pool(error)) || !restored.load_state(file)) return 2;
            if (!machine_comparison::same(original, restored)) {
                std::fputs("Process pool differs after FWM3 restore\n", stderr);
                return 1;
            }
        }
    }
    std::remove(file);
    std::printf("%u process fields across 150 normal and 7 special slots matched all four FWM3 round trips\n", cases);
    return 0;
}
