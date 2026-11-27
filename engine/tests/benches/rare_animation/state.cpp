#include "../machine_compare.h"
#include "xlat/eq.h"
#include <cstdio>
namespace wwf::game { bool register_anim(const SymbolLookup &,std::string &); }
namespace {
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
    unsigned cases = 0, waits = 0, branches = 0;
    for (unsigned id : {19,25,43,53,60,61,62,67,85,86,92,103,118,119,120,126,129,130})
    for (unsigned mask = 0; mask < 96; ++mask) {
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
            unsigned pos = script;
            auto word = [&](uint32_t value) { wr_word(&c,pos,value); pos += 16; };
            auto wide = [&](uint32_t value) { wr_long(&c,pos,value); pos += 32; };
            word(0x8000 | id);
            switch (id) {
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
                waits += rd_long(&c,command_pc)==script;
                branches += rd_long(&c,command_pc)==alternate+48;
            }
        }
        if (!machine_comparison::same(orig,port)) {
            std::fprintf(stderr,"animation %u mask %u status %08x/%08x\n",id,mask,gsp_get_st(&orig.cpu),gsp_get_st(&port.cpu));
            return 1;
        }
        ++cases;
    }
    std::printf("%u animation scripts matched, %u retained PCs and %u branch frames\n",cases,waits,branches);
    return waits && branches ? 0 : 2;
}
