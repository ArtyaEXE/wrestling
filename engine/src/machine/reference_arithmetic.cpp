// Arithmetic instructions used by the translated TMS34010 modules.
#include "cpu/gsp.h"

namespace {
bool is_pair(int r) { return (r & 1) == 0; }  // an even register: the pair r:r+1
}

extern "C" {
// MPYS: the source sign-extended from field 1's size; the product to the pair (even rd) or its low half.
void gsp_mpys(gsp_t *c, int rs, int rd)
{
    const int64_t p = static_cast<int64_t>(static_cast<int32_t>(gsp_sext(c->r[rs], c->fs[1]))) *
                      static_cast<int32_t>(c->r[rd]);
    if (is_pair(rd)) {
        c->r[rd] = static_cast<uint32_t>(static_cast<uint64_t>(p) >> 32);
        c->r[rd + 1] = static_cast<uint32_t>(p);
    } else {
        c->r[rd] = static_cast<uint32_t>(p);
    }
    c->n = static_cast<uint8_t>(p < 0);
    c->z = static_cast<uint8_t>(p == 0);
}

void gsp_mpyu(gsp_t *c, int rs, int rd)
{
    const uint64_t p = static_cast<uint64_t>(gsp_zext(c->r[rs], c->fs[1])) * c->r[rd];
    if (is_pair(rd)) {
        c->r[rd] = static_cast<uint32_t>(p >> 32);
        c->r[rd + 1] = static_cast<uint32_t>(p);
    } else {
        c->r[rd] = static_cast<uint32_t>(p);
    }
    c->z = static_cast<uint8_t>(p == 0);
}

// DIVS: the pair (even rd) by rs, quotient to rd and remainder to rd+1; overflow or 0 sets V and leaves them.
void gsp_divs(gsp_t *c, int rs, int rd)
{
    const int32_t d = static_cast<int32_t>(c->r[rs]);
    if (is_pair(rd)) {
        const int64_t num = static_cast<int64_t>(static_cast<uint64_t>(c->r[rd]) << 32 | c->r[rd + 1]);
        if (d == 0) {
            c->v = 1;
            return;
        }
        const int64_t q = num / d, r = num % d;
        if (q > INT32_MAX || q < INT32_MIN) {
            c->v = 1;
            return;
        }
        c->r[rd] = static_cast<uint32_t>(q);
        c->r[rd + 1] = static_cast<uint32_t>(r);
    } else {
        const int32_t num = static_cast<int32_t>(c->r[rd]);
        if (d == 0 || (num == INT32_MIN && d == -1)) {
            c->v = 1;
            return;
        }
        c->r[rd] = static_cast<uint32_t>(num / d);
    }
    c->v = 0;
    GSP_NZ(c, c->r[rd]);
}

void gsp_divu(gsp_t *c, int rs, int rd)
{
    const uint32_t d = c->r[rs];
    if (d == 0) {
        c->v = 1;
        return;
    }
    if (is_pair(rd)) {
        const uint64_t num = static_cast<uint64_t>(c->r[rd]) << 32 | c->r[rd + 1];
        const uint64_t q = num / d;
        if (q > 0xFFFFFFFFu) {
            c->v = 1;
            return;
        }
        c->r[rd] = static_cast<uint32_t>(q);
        c->r[rd + 1] = static_cast<uint32_t>(num % d);
    } else {
        c->r[rd] /= d;
    }
    c->v = 0;
    c->z = static_cast<uint8_t>(c->r[rd] == 0);
}

void gsp_mods(gsp_t *c, int rs, int rd)
{
    const int32_t d = static_cast<int32_t>(c->r[rs]), num = static_cast<int32_t>(c->r[rd]);
    if (d == 0 || (num == INT32_MIN && d == -1)) {
        c->v = 1;
        return;
    }
    c->r[rd] = static_cast<uint32_t>(num % d);
    c->v = 0;
    GSP_NZ(c, c->r[rd]);
}

void gsp_modu(gsp_t *c, int rs, int rd)
{
    if (c->r[rs] == 0) {
        c->v = 1;
        return;
    }
    c->r[rd] %= c->r[rs];
    c->v = 0;
    c->z = static_cast<uint8_t>(c->r[rd] == 0);
}

}  // extern "C"
