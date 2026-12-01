#pragma once

#include <cstdint>

// Bit-exact emulation of the hardware FPU
namespace fpu {
    uint32_t fadd(uint32_t a, uint32_t b);
    uint32_t fsub(uint32_t a, uint32_t b);
    uint32_t fmul(uint32_t a, uint32_t b);
    uint32_t fdiv(uint32_t a, uint32_t b);
    uint32_t fsqrt(uint32_t a);
    uint32_t itof(uint32_t a);
    uint32_t ftoi(uint32_t a);
}
