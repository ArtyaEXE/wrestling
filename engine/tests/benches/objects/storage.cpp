#include "../machine_compare.h"
#include "xlat/eq.h"

int check_storage()
{
    using namespace wwf;
    using namespace game;
    machine::Machine reference, candidate;
    std::string error;
    if (!reference.init("../../xlat", error) || !candidate.init("../../xlat", error) ||
        !candidate.bind_process_pool(error) || !candidate.bind_object_pool(error)) return 2;
    const auto start = candidate.cpu.object_ram_base;
    const auto at = (start - machine::kRamBase) / 8;
    const auto shadow = candidate.ram.begin() + at;
    const auto head_length = ProcessPool::head_bytes + ObjectPool::head_bytes;
    std::fill_n(shadow, ObjectPool::bytes, uint8_t{0xb9});
    std::fill_n(candidate.ram.begin(), head_length, uint8_t{0xb9});
    unsigned cases = 0;
    const auto check = [&](uint32_t address, int width) {
        const auto value = address * 0x9273819du + uint32_t(width * 23);
        game_ram_bytes = reference.ram.data();
        gsp_wr(&reference.cpu, address, width, value);
        const auto expected = gsp_rd(&reference.cpu, address, width);
        game_ram_bytes = candidate.ram.data();
        gsp_wr(&candidate.cpu, address, width, value);
        if (gsp_rd(&candidate.cpu, address, width) != expected) {
            std::fprintf(stderr, "Scene object field differs at %08x width %d\n", address, width);
            return false;
        }
        ++cases;
        return true;
    };
    for (auto *m : {&reference, &candidate}) m->cpu.r[SP] = eq::sys::STCKST;
    for (uint32_t bit = 0; bit < head_length * 8 + 8; ++bit)
        for (int width : {1, 7, 8, 16, 23, 32})
            if (!check(machine::kRamBase + bit, width)) return 1;
    for (unsigned i = 0; i <= ObjectPool::count; ++i) {
        const auto address = start + i * eq::display::OBSIZ;
        for (int bit : {-31, -24, -9, -8, -1, 0, 4, 17, 80, 144, 225, 261, 273, 341, 416, 523, 575, 607})
            for (int width : {1, 7, 8, 16, 23, 32})
                if (!check(address + bit, width)) return 1;
    }
    const auto marker = [](uint8_t byte) { return byte == 0xb9; };
    if (!std::all_of(shadow, shadow + ObjectPool::bytes, marker) ||
        !std::all_of(candidate.ram.begin(), candidate.ram.begin() + head_length, marker) ||
        !machine_comparison::same(reference, candidate)) {
        std::fputs("Scene object projection differs or used the old RAM backing\n", stderr);
        return 1;
    }
    const char *file = "scene_object_projection.state";
    for (auto *source : {&reference, &candidate}) {
        if (!source->save_state(file)) return 2;
        for (unsigned mode = 0; mode < 4; ++mode) {
            machine::Machine loaded;
            if (!loaded.init("../../xlat", error) || ((mode & 1) && !loaded.bind_process_pool(error)) ||
                ((mode & 2) && !loaded.bind_object_pool(error)) || !loaded.load_state(file)) return 2;
            if (!machine_comparison::same(reference, loaded)) {
                std::fputs("Scene objects differ after FWM3 load\n", stderr);
                return 1;
            }
        }
    }
    std::remove(file);
    std::printf("%u field accesses matched over all 350 sprite slots and adjacent list heads across eight FWM3 loads\n", cases);
    return 0;
}
