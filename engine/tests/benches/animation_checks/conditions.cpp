#include "../machine_compare.h"
#include "game/animation_checks.h"
#include "xlat/eq.h"

namespace wwf::game { bool register_anim(const SymbolLookup &,std::string &); }

int check_conditions()
{
    using namespace wwf;
    using namespace game;
    namespace P=eq::plyr;
    namespace L=eq::lifebar_asm;
    machine::Machine original,port,direct;
    std::string error;
    if (!original.init("../../xlat",error) || !port.init("../../xlat",error) ||
        !direct.init("../../xlat",error)) return 2;
    const auto initial=original.ram;
    const char *names[]={
        "no_bk_xvel", "__blk231#no_bk_xvel", "halve_bk_xvel", "ckzpos", "set_xdrift",
        "check_xvel", "__blk1502#check_xvel", "skick_delay", "fling_delay", "hiptoss_delay",
        "am_I_dead", "__blk429#ko_if_drone", "__blk429#set_pinable_bit", "check_raisearm_bit", "clear_opp_counts"
    };
    unsigned cases=0, direct_cases=0;
    constexpr uint32_t reference_scratch = (1u<<A0) | (1u<<A1) | (1u<<A14);
    for (auto name : names) for (unsigned i=0;i<144;++i) for (bool script : {false,true}) {
        for (auto *m : {&original,&port,&direct}) {
            if (script && m==&direct) continue;
            m->ram=initial; game_ram_bytes=m->ram.data(); gsp_native_clear();
            auto sym=[&](const char *n){ return m->symbol(n); };
            auto &c=m->cpu;
            gsp_set_st(&c,i&1 ? 0xf0000030 : 0x30);
            for (unsigned r=0;r<32;++r) c.r[r]=0x58430100+r;
            const auto fighter=sym("SPRCSTR"), other=fighter+eq::mproc::SPRCSIZ;
            const auto program=sym("OBJSTR"), target=sym(name);
            c.r[SP]=eq::sys::STCKST; c.r[A13]=fighter;
            c.r[A10]=fighter+P::ANIMODE; c.r[A4]=program;
            wr_word(&c,fighter+P::CLOSEST_NUM,2); wr_long(&c,sym("process_ptrs")+64,other);
            wr_long(&c,fighter+P::ATTACH_PROC,other);
            for (auto k : {P::PUNCHB_COUNT,P::BLOCKB_COUNT,P::SPUNCHB_COUNT,P::KICKB_COUNT,P::SKICKB_COUNT})
                wr_word(&c,other+k,0x9173);
            wr_word(&c,fighter+P::ANI_SPEED,256);
            wr_word(&c,fighter+P::PLYRNUM,i%4); wr_word(&c,fighter+P::PLYR_TYPE,i>>1&1);
            wr_word(&c,fighter+P::PLYRMODE,(i&8) ? P::MODE_DEAD : P::MODE_NORMAL);
            wr_word(&c,fighter+P::ANIMODE,(i&1 ? eq::anim::MODE_STATUS : 0)|(i&2 ? 0x8020 : 0));
            wr_long(&c,fighter+P::STATUS_FLAGS,0x80020000|(i&16 ? 1u<<P::B_NO_KO : 0)|
                    (i&32 ? 1u<<P::B_PINNED : 0)|(i&64 ? 1u<<P::B_DID_RAISEARM : 0));
            wr_word(&c,sym("royal_rumble"),i&4); wr_word(&c,sym("wrestler_count"),i&1);
            wr_word(&c,sym("belt_type"),i&1);
            wr_long(&c,sym("CURRENT_LADDER"),sym("LADDER")+(eq::progress_asm::FINAL_BATTLE-1)*32+(i&2 ? 0 : 32));
            wr_word(&c,sym("life_data")+L::PLT_SIZE*(i%4)+L::PLT_LIFE,i&4 ? 80 : 0);
            wr_word(&c,fighter+P::INRING,i&8); wr_word(&c,other+P::INRING,i&16);
            const int xs[]={-97,-96,-95,0,95,96,97};
            wr_word(&c,fighter+P::OBJ_XPOSINT,eq::display::RING_X_MID+xs[i%7]);
            const unsigned zs[]={0x441,0x442,0x443,0x50f,0x510,0x511};
            wr_word(&c,fighter+P::OBJ_ZPOSINT,zs[i%6]);
            const uint32_t speeds[]={0,1,0xffffffff,0x76233,0x80000000,0xfffcfffd};
            wr_long(&c,fighter+P::OBJ_XVEL,speeds[i%6]); wr_long(&c,fighter+P::OBJ_ZVEL,0x4a311);
            wr_word(&c,fighter+P::FACING_DIR,i&8 ? eq::game::MOVE_RIGHT : eq::game::MOVE_LEFT);
            const uint32_t now=i&16 ? 27 : 0x80000039;
            wr_long(&c,sym("PCNT"),now);
            const uint32_t delta[]={0,119,120,121,179,180,181,0x80000000};
            for (auto stamp : {P::LAST_SKICK,P::LAST_FLING,P::LAST_HIPTOSS}) wr_long(&c,fighter+stamp,now-delta[i%8]);
            wr_word(&c,program,0x801e); wr_long(&c,program+16,target);
            wr_word(&c,program+48,4); wr_long(&c,program+64,program+320); wr_long(&c,program+320,0x27916420);
            if (m==&direct) {
                const auto check=animation_check_at(target);
                if (!check) return 2;
                uint32_t registers[32];
                std::copy_n(c.r,32,registers);
                gsp_set_st(&c,0xf0000048);  // Field widths must not affect fighter data.
                const auto status=gsp_get_st(&c);
                apply_animation_check(&c,fighter,*check);
                if (!std::equal(registers,registers+32,c.r) || gsp_get_st(&c)!=status) return 1;
                continue;
            }
            if (m==&port && !register_anim(sym,error)) { std::fprintf(stderr,"%s\n",error.c_str()); return 2; }
            if (!target || !call(&c,script ? sym("_next_command1") : target)) return m==&original ? 2 : 1;
            if (m==&port && gsp_native_find(target)->calls!=(script ? 0u : 1u)) return 1;
        }
        if (!machine_comparison::same(original,port)) {
            std::fprintf(stderr,"%s sample %u script %u status %08x/%08x\n",name,i,script,gsp_get_st(&original.cpu),gsp_get_st(&port.cpu));
            return 1;
        }
        if (!script) {
            if (!machine_comparison::same(original,direct,256,reference_scratch,0)) {
                std::fprintf(stderr,"%s sample %u direct\n",name,i);
                return 1;
            }
            ++direct_cases;
        }
        ++cases;
    }
    std::printf("%u animation callback cases matched at their entries and through ANI_CODE\n",cases);
    std::printf("%u direct animation checks matched without register or status changes\n",direct_cases);
    return 0;
}
