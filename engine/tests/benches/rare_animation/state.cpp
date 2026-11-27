#include "../machine_compare.h"
#include "../sound_writes.h"
#include "xlat/eq.h"
#include <cstdio>
#include <array>
#include <vector>
namespace wwf::game { bool register_anim(const SymbolLookup &,std::string &); }
namespace {
using Diagnostic=std::array<uint32_t,5>;
std::vector<Diagnostic> *log_entries;
int diagnostic(gsp_t *c) {
    using namespace wwf::game;
    log_entries->push_back({c->r[A1],c->r[A2],c->r[SP],rd_long(c,c->r[SP]+128),
                            rd_word(c,c->r[A13]+wwf::eq::plyr::COMBO_COUNT)});
    return 0;
}
uint32_t handler;
unsigned visits;
int finish(gsp_t *c) { c->budget = 0; return 1; }
void observe(gsp_t *c, void *) { if (c->pc == handler) ++visits; }
}

int check_state()
{
    using namespace wwf;
    using namespace game;
    namespace P = eq::plyr;
    namespace N = eq::anim;
    machine::Machine orig, port;
    std::string error;
    if (!orig.init("../../xlat",error) || !port.init("../../xlat",error)) return 2;
    const auto initial = orig.ram;
    unsigned cases = 0, waits = 0, branches = 0, bytes = 0, children = 0, video_landings = 0, missing_victims = 0;
    unsigned pin_timer_writes = 0, skipped_announcers = 0;
    for (unsigned id : {0,9,42,47,54,72,124,125,19,25,43,53,60,61,62,67,85,86,92,103,118,119,120,126,129,130,36,59,63,65,78,87,111,112,121,115})
    for (unsigned mask = 0; mask < 96; ++mask) {
        sound_bench::Output output[2];
        std::vector<Diagnostic> diagnostics[2];
        for (auto *m : {&orig,&port}) {
            m->ram = initial; gsp_ram = m->ram.data(); gsp_native_clear();
            auto &c = m->cpu;
            auto sym = [&](const char *name) { return m->symbol(name); };
            gsp_set_st(&c,mask&1 ? 0xf0000030 : 0x30);
            for (unsigned reg = 0; reg < 32; ++reg) c.r[reg] = 0x765a1230 + reg;
            c.r[SP] = eq::sys::STCKST; m->hcount_seed = 123 + mask;
            const auto fighter = sym("SPRCSTR"), opponent = fighter + eq::mproc::SPRCSIZ;
            c.r[A13] = fighter; c.r[A10] = fighter + (mask&2 ? P::ANIMODE : P::ANIMODE2);
            const auto script = sym("OBJSTR"), table = script + 1280, alternate = script + 1792;
            const auto image = script + 2176, command_pc = c.r[A10] + 48, count = c.r[A10] + 80;
            wr_word(&c,fighter+P::ANIMODE,mask&4 ? N::MODE_STATUS : N::MODE_NORMAL);
            wr_long(&c,command_pc,script); wr_word(&c,count,0x6a73);
            wr_word(&c,fighter+P::WRESTLERNUM,mask%9); wr_word(&c,fighter+P::ANI_SPEED,256);
            wr_word(&c,fighter+P::CLOSEST_NUM,2); wr_long(&c,sym("process_ptrs")+64,opponent);
            wr_word(&c,opponent+P::WRESTLERNUM,mask%9);
            wr_word(&c,fighter+P::INRING,mask&1); wr_word(&c,opponent+P::INRING,(mask>>1)&1);
            wr_long(&c,fighter+P::ATTACH_PROC,mask%3 ? opponent : 0);
            wr_long(&c,opponent+P::ATTACH_PROC,mask%4 == 2 ? fighter : mask%4 == 3 ? opponent : 0);
            wr_word(&c,opponent+P::OBJ_CONTROL,mask&4 ? eq::display::M_FLIPH : 0);
            wr_word(&c,opponent+P::NEW_FACING_DIR,(mask%4)+5);
            wr_word(&c,fighter+P::HITBLOCKER,mask&1); wr_word(&c,fighter+P::GETUP_TIME,mask&1);
            wr_long(&c,fighter+P::STATUS_FLAGS,0x10014002);
            wr_long(&c,sym("RAND"),0x45eace71u*mask);
            wr_long(&c,table+32*(mask%9),alternate); wr_long(&c,image,0x12345678);
            output[m == &port].attach(*m);
            sound_bench::prepare(*m);
            if (mask&16) wr_word(&c,sym("SOUNDSUP"),1);
            c.r[A12] = fighter + eq::mproc::SPRCSIZ - 192;
            c.r[A11] = opponent;
            wr_word(&c,opponent + P::PLYRMODE,mask%5);
            wr_word(&c,fighter + P::FACING_DIR,mask%2 ? 8 : 4);
            wr_word(&c,fighter + P::NEW_FACING_DIR,mask&2 ? 8 : 4);
            wr_word(&c,fighter + P::PLYR_HIT_SIDE,mask&4 ? 8 : 4);
            wr_word(&c,fighter + P::OBJ_CONTROL,mask&8 ? eq::display::M_FLIPH : 0);
            wr_long(&c,fighter + P::OBJ_YVEL,mask%3 == 0 ? 65536 : mask%3 == 1 ? 0 : -65536);
            wr_word(&c,fighter + P::GROUND_Y,9); wr_word(&c,fighter + P::OBJ_YPOSINT,5+mask%12);
            wr_word(&c,opponent + P::GROUND_Y,16); wr_word(&c,opponent + P::OBJ_YPOSINT,13+mask%8);
            if (id == 42) {
                const auto announcer = opponent + eq::mproc::SPRCSIZ;
                wr_word(&c,fighter+P::STATUS_FLAGS,mask&1 ? 1u<<P::B_PINNED : 0);
                wr_long(&c,sym("ACTIVE"),mask&2 ? announcer : 0);
                wr_long(&c,announcer,0);
                wr_word(&c,announcer+eq::mproc::PROCID,eq::game::ANNC_PID);
                wr_long(&c,announcer+eq::mproc::PWAKE,sym("arw_bwait"));
                wr_word(&c,announcer+eq::mproc::PTIME,37);
                wr_word(&c,sym("p1rounds"),mask&8 ? 2 : 0);
                wr_word(&c,sym("p2rounds"),mask&16 ? 2 : 0);
                std::fill(m->fb.begin(),m->fb.end(),0);
                wr_word(&c,eq::mproc::PTIME,37);
                wr_long(&c,eq::mproc::PWAKE,mask&4 ? sym("arw_bwait") : 0);
            }
            wr_long(&c,fighter+P::ATTIMG_CUR_FRAME,image+512);
            wr_word(&c,fighter+P::STARS_FLAG,31);
            if (id==115) {
                std::fill(m->fb.begin(),m->fb.end(),0x5aa5);
                wr_word(&c,fighter+P::COMBO_COUNT,mask&1);
                wr_long(&c,fighter+P::WHOIHIT,mask&4 ? opponent : 0);
                wr_word(&c,sym("PCNT"),0x4627+mask);
                log_entries=&diagnostics[m==&port];
                if (!gsp_native_register(sym("ERRORLOG"),1,diagnostic,"missing combo victim")) return 2;
            }
            if (id==111) {
                std::fill(m->fb.begin(),m->fb.end(),0x5aa5);
                wr_word(&c,fighter+P::ANIMODE,(mask&1) ? 1u<<N::MODE_KEEPATTACHED_BIT : 0);
                wr_word(&c,opponent+P::ANIMODE,(mask&8) ? 1u<<N::MODE_GHOST_BIT : 0);
            }
            wr_word(&c,sym("PSTATUS"),mask%4);
            wr_long(&c,sym("switches_down"),mask&4 ? 0xfedc3217u : 0);
            wr_long(&c,sym("switches_down")+32,mask&8 ? 0x5132712fu : 0);
            if (id==87) wr_long(&c,sym("FREE"),opponent+eq::mproc::SPRCSIZ);
            if (id==36 && (mask&2)) for (unsigned side=0;side<4;++side)
                wr_long(&c,sym("front_rproc")+32*side,opponent+(side+1)*eq::mproc::SPRCSIZ);
            unsigned pos = script;
            auto word = [&](uint32_t value) { wr_word(&c,pos,value); pos += 16; };
            auto wide = [&](uint32_t value) { wr_long(&c,pos,value); pos += 32; };
            word(0x8000 | id);
            switch (id) {
            case 9: wide(0xfe921357u + mask); break;
            case 72: wide(alternate); break;
            case 124: wide(image); wide(0xff528134u + mask); word(mask-32); break;
            case 36: word(mask%8); break;
            case 59: word(mask%5); break;
            case 63: {
                const auto row = table + 640, held_image = row + 640;
                wr_long(&c,table+32*(mask%9),row);
                const auto sample = row + 80*(mask%3);
                wr_long(&c,sample,held_image); wr_long(&c,held_image,0x28173042);
                wr_word(&c,sample+32,mask-40); wr_word(&c,sample+48,40-mask); wr_word(&c,sample+64,mask&1);
                wide(table); word(mask%3); break;
            }
            case 65: word(0x723e + mask); break;
            case 87: wide(sym("SUCIDE")); for (unsigned i=0;i<4;++i) word(mask+i); break;
            case 111: word(mask%5 - 2); break;
            case 112: wide(0x0abc1234); word(mask%4); break;
            case 19: case 129: word(mask%3 ? mask : -4); break;
            case 67: word(mask%3 == 0 ? 0 : mask%3 == 1 ? 500 : 1000); wide(alternate); break;
            case 86:
                for (unsigned i = 0; i < mask%6; ++i) word(i);
                word(0xffff); break;
            case 92: wide(alternate); break;
            case 103: word(mask%3); word(1+mask%2); word(mask%2); break;
            case 118: wide(table); break;
            case 119: case 120:
                wr_word(&c,fighter+P::RPT_COUNT,mask%5 - 2); word(mask%3 - 1); wide(alternate); break;
            case 130: wide(0x80010187u^(mask<<16)); break;
            }
            word(5); wide(image); pos=alternate; word(9); wide(image);
            c.r[A4] = script;
            const auto entry = sym("_next_command1");
            handler = rd_long(&c,sym("__blk185#ani_commands")+32*id);
            if (!entry || !handler || (m==&port && !register_anim(sym,error))) return 2;
            visits = 0; c.trace = observe;
            const auto done = sym("PRCSLP");
            if (!gsp_native_register(done,1,finish,"end of animation script")) return 2;
            c.pc = entry;
            gsp_push(&c,done);
            gsp_run(&c,20000);
            const bool ok = !c.stop && c.pc == done && gsp_native_find(done)->calls == 1;
            c.trace = nullptr;
            if (!ok || visits != (m==&orig ? 1u : 0u)) {
                std::fprintf(stderr,"animation %u mask %u visits %u fault %08x\n",id,mask,visits,c.fault_pc);
                return m==&orig ? 2 : 1;
            }
            if (m==&orig) {
                if (id == 42 && (mask & 1) && !(mask & 24)) {
                    if (mask & 2) {
                        const auto announcer = opponent + eq::mproc::SPRCSIZ;
                        if (rd_word(&c,announcer+eq::mproc::PTIME) != 37) return 2;
                        ++skipped_announcers;
                    } else if (mask & 4) {
                        if (rd_word(&c,eq::mproc::PTIME) != 1) return 2;
                        ++pin_timer_writes;
                    }
                }
                children += id==87 && rd_long(&c,fighter)!=0;
                if (id==111) video_landings += std::any_of(m->fb.begin(),m->fb.end(),[](uint16_t v){return v!=0x5aa5;});
                waits += rd_long(&c,command_pc)==script;
                branches += rd_long(&c,command_pc)==alternate+48;
            }
        }
        bytes += unsigned(output[0].writes.size());
        missing_victims += unsigned(diagnostics[0].size());
        if (!machine_comparison::same(orig,port) || output[0].writes!=output[1].writes || (diagnostics[0]!=diagnostics[1]) || ((id==42 || id==111 || id==115) && orig.fb!=port.fb)) {
            std::fprintf(stderr,"animation %u mask %u status %08x/%08x\n",id,mask,gsp_get_st(&orig.cpu),gsp_get_st(&port.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u animation scripts matched, %u retained PCs and %u branch frames\n",cases,waits,branches);
    std::printf("%u children, %u sound bytes, %u landings writing bitmap memory\n",children,bytes,video_landings);
    std::printf("%u missing combo victims reached the diagnostic handler\n",missing_victims);
    std::printf("%u LOOP low-memory timer writes and %u active announcers skipped\n",pin_timer_writes,skipped_announcers);
    return pin_timer_writes && skipped_announcers && waits && branches && children && bytes && video_landings && missing_victims ? 0 : 2;
}
