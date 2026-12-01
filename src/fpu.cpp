#include "fpu.h"
#include "fpu_rom.h"

namespace fpu {

static inline uint32_t pack(uint32_t s, uint32_t e, uint32_t f) {
    return (s << 31) | ((e & 0xFF) << 23) | (f & 0x7FFFFF);
}

uint32_t fmul(uint32_t a, uint32_t b) {
    uint32_t s1 = a >> 31, s2 = b >> 31;
    int e1 = (a >> 23) & 0xFF, e2 = (b >> 23) & 0xFF;
    uint64_t m1 = (1u << 23) | (a & 0x7FFFFF), m2 = (1u << 23) | (b & 0x7FFFFF);
    uint32_t s = s1 ^ s2;
    bool is_zero = e1 == 0 || e2 == 0;
    uint64_t prod = m1 * m2; // 48 bit
    int exp_sum = e1 + e2;
    int exp0 = exp_sum - 127, exp1 = exp_sum - 126;
    bool zero0 = is_zero || exp0 <= 0;
    bool zero1 = is_zero || exp1 <= 0;
    if ((prod >> 47) & 1) return zero1 ? 0 : pack(s, exp1, (prod >> 24) & 0x7FFFFF);
    return zero0 ? 0 : pack(s, exp0, (prod >> 23) & 0x7FFFFF);
}

static uint32_t fadd_impl(uint32_t x, uint32_t y, bool aux) {
    uint32_t s1 = x >> 31, s2 = y >> 31;
    uint32_t e1 = (x >> 23) & 0xFF, e2 = (y >> 23) & 0xFF;
    uint32_t f1 = x & 0x7FFFFF, f2 = y & 0x7FFFFF;
    uint32_t s2_eff = s2 ^ (aux ? 1 : 0);
    bool eff_sub = (s1 ^ s2_eff) & 1;
    uint32_t m1 = e1 == 0 ? 0 : ((1u << 23) | f1);
    uint32_t m2 = e2 == 0 ? 0 : ((1u << 23) | f2);

    uint32_t e1_e2 = (e1 - e2) & 0x1FF; // 9 bit
    uint32_t e2_e1 = (e2 - e1) & 0x1FF;
    bool swap = (e1_e2 >> 8) & 1;
    uint32_t d = (swap ? e2_e1 : e1_e2) & 0xFF;
    uint32_t e_L = swap ? e2 : e1;

    // ---- far path ----
    uint32_t s_L = swap ? s2_eff : s1;
    uint32_t m_L = swap ? m2 : m1;
    uint32_t m_S = swap ? m1 : m2;
    bool sticky = false;
    uint32_t shifted = m_S << 2; // 26 bit
    if (d >= 26) {
        sticky = m_S != 0;
        shifted = 0;
    } else {
        if (d & 16) { sticky |= (shifted & 0xFFFF) != 0; shifted >>= 16; }
        if (d & 8)  { sticky |= (shifted & 0xFF) != 0;   shifted >>= 8; }
        if (d & 4)  { sticky |= (shifted & 0xF) != 0;    shifted >>= 4; }
        if (d & 2)  { sticky |= (shifted & 0x3) != 0;    shifted >>= 2; }
        if (d & 1)  { sticky |= (shifted & 0x1) != 0;    shifted >>= 1; }
    }
    uint32_t M_L = m_L << 3;
    uint32_t M_S = (shifted << 1) | (sticky ? 1 : 0);
    uint32_t sum_far = (eff_sub ? (M_L - M_S) : (M_L + M_S)) & 0xFFFFFFF; // 28 bit

    // ---- close path ----
    bool d_is_1 = (e1 ^ e2) & 1;
    uint32_t M26 = 0x3FFFFFF;
    uint32_t diff_12 = (((1u << 24) | (f1 << 1)) - (d_is_1 ? ((1u << 23) | f2) : ((1u << 24) | (f2 << 1)))) & M26;
    uint32_t diff_21 = (((1u << 24) | (f2 << 1)) - (d_is_1 ? ((1u << 23) | f1) : ((1u << 24) | (f1 << 1)))) & M26;
    bool use_21 = ((e1_e2 >> 8) & 1) || (!((e2_e1 >> 8) & 1) && ((diff_12 >> 25) & 1));
    uint32_t s_close = use_21 ? s2_eff : s1;
    uint32_t diff_close = use_21 ? diff_21 : diff_12;

    uint32_t lzc = 0, norm = diff_close & 0xFFFFFF;
    if ((norm >> 8) == 0)        { lzc |= 16; norm = (norm << 16) & 0xFFFFFF; }
    if ((norm >> 16) == 0)       { lzc |= 8;  norm = (norm << 8) & 0xFFFFFF; }
    if ((norm >> 20) == 0)       { lzc |= 4;  norm = (norm << 4) & 0xFFFFFF; }
    if ((norm >> 22) == 0)       { lzc |= 2;  norm = (norm << 2) & 0xFFFFFF; }
    if (((norm >> 23) & 1) == 0) { lzc |= 1;  norm = (norm << 1) & 0xFFFFFF; }

    bool use_close = eff_sub && d <= 1 && !((diff_close >> 24) & 1) && e1 != 0 && e2 != 0;

    if (!use_close) {
        // far path stage 2
        uint32_t exp_norm, frac_norm, G, S;
        if ((sum_far >> 27) & 1) {
            exp_norm = (e_L + 1) & 0xFF; frac_norm = (sum_far >> 4) & 0x7FFFFF;
            G = (sum_far >> 3) & 1;      S = (sum_far & 0x7) != 0;
        } else if ((sum_far >> 26) & 1) {
            exp_norm = e_L;              frac_norm = (sum_far >> 3) & 0x7FFFFF;
            G = (sum_far >> 2) & 1;      S = (sum_far & 0x3) != 0;
        } else {
            exp_norm = (e_L - 1) & 0xFF; frac_norm = (sum_far >> 2) & 0x7FFFFF;
            G = (sum_far >> 1) & 1;      S = sum_far & 1;
        }
        uint32_t round_up = G & (S | (frac_norm & 1));
        uint32_t ef = ((exp_norm << 23) | frac_norm) + round_up; // 31 bit
        ef &= 0x7FFFFFFF;
        return e_L == 0 ? 0 : ((s_L << 31) | ef);
    } else {
        int exp_close = (int)e_L - 1 - (int)lzc;
        bool close_zero = (diff_close & 0xFFFFFF) == 0;
        bool underflow = exp_close <= 0;
        return (close_zero || underflow) ? 0 : pack(s_close, exp_close, norm & 0x7FFFFF);
    }
}

uint32_t fadd(uint32_t a, uint32_t b) { return fadd_impl(a, b, false); }
uint32_t fsub(uint32_t a, uint32_t b) { return fadd_impl(a, b, true); }

uint32_t itof(uint32_t x) {
    uint32_t s = x >> 31;
    bool is_zero = x == 0;
    uint32_t abs_val = s ? (0u - x) : x;
    uint32_t lzc = 0, norm = abs_val;
    if ((norm >> 16) == 0)       { lzc |= 16; norm <<= 16; }
    if ((norm >> 24) == 0)       { lzc |= 8;  norm <<= 8; }
    if ((norm >> 28) == 0)       { lzc |= 4;  norm <<= 4; }
    if ((norm >> 30) == 0)       { lzc |= 2;  norm <<= 2; }
    if (((norm >> 31) & 1) == 0) { lzc |= 1;  norm <<= 1; }
    uint32_t exp_base = (158 - lzc) & 0xFF;
    uint32_t guard = (norm >> 7) & 1;
    uint32_t sticky = (norm & 0x7F) != 0;
    uint32_t round_up = guard & (sticky | ((norm >> 8) & 1));
    uint32_t frac = (norm >> 8) & 0x7FFFFF;
    uint32_t ef = (((exp_base << 23) | frac) + round_up) & 0x7FFFFFFF;
    return is_zero ? 0 : ((s << 31) | ef);
}

uint32_t ftoi(uint32_t x) {
    uint32_t s = x >> 31;
    uint32_t exp = (x >> 23) & 0xFF;
    uint32_t frac = x & 0x7FFFFF;
    uint32_t m_ext = (1u << 31) | (frac << 8);
    uint32_t exp_diff = (157 - exp) & 0xFF;
    uint32_t rshift = exp_diff & 0x1F;
    uint32_t shifted = m_ext >> rshift;
    uint32_t abs_int = shifted >> 1;
    uint32_t r = shifted & 1;
    bool is_small = exp < 126;
    uint32_t base = is_small ? 0 : (abs_int ^ (s ? 0xFFFFFFFFu : 0));
    uint32_t cin = is_small ? 0 : (s ^ r);
    return base + cin;
}

uint32_t fdiv(uint32_t a, uint32_t b) {
    uint32_t s1 = a >> 31, s2 = b >> 31;
    int e1 = (a >> 23) & 0xFF, e2 = (b >> 23) & 0xFF;
    uint32_t f1 = a & 0x7FFFFF;
    uint64_t rom = fdiv_rom[(b >> 13) & 0x3FF];
    uint64_t bb = (rom >> 13) & 0x7FFFFF, aa = rom & 0x1FFF;
    uint64_t dx = b & 0x1FFF;
    uint64_t prod_inv = aa * dx; // 26 bit
    uint64_t p_inv = (((bb << 12) | 0x800) - prod_inv) & 0x7FFFFFFFFULL; // 35 bit
    uint32_t s = s1 ^ s2;

    int exp_diff = e1 - e2;
    int exp0 = exp_diff + 126, exp1 = exp_diff + 127;
    bool is_zero = e1 == 0;
    bool exp0_lt0 = is_zero || exp0 < 0;
    bool exp0_eq0 = !is_zero && exp0 == 0;
    bool uf1 = is_zero || exp1 <= 0;

    uint64_t m_a = (1u << 23) | f1;
    uint64_t inv_b = (1u << 23) | ((p_inv >> 12) & 0x7FFFFF);
    uint64_t prod = m_a * inv_b; // 48 bit

    if ((prod >> 47) & 1) return uf1 ? 0 : pack(s, exp1, (prod >> 24) & 0x7FFFFF);
    if (exp0_lt0) return 0;
    if (exp0_eq0) return pack(s, 1, 0);
    return pack(s, exp0, (prod >> 23) & 0x7FFFFF);
}

uint32_t fsqrt(uint32_t x) {
    uint32_t e = (x >> 23) & 0xFF;
    uint64_t rom = fsqrt_rom[(x >> 14) & 0x3FF];
    uint64_t bb = (rom >> 13) & 0x7FFFFF, aa = rom & 0x1FFF;
    uint64_t dx = x & 0x3FFF;
    uint64_t prod = aa * dx; // 27 bit
    uint64_t p = (((bb << 13) | 0x1000) + prod) & 0xFFFFFFFFFULL; // 36 bit
    uint32_t exp_sum = e + 127;
    uint32_t exp_out = (exp_sum >> 1) & 0xFF;
    return e == 0 ? 0 : pack(0, exp_out, (p >> 13) & 0x7FFFFF);
}

} // namespace fpu
