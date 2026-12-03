#include <cmath>

#include "inst.h"
#include "const.h"
#include "util.h"
#include "fpu.h"


Inst::Inst(uint32_t raw) : raw(raw), imm(0) {
    decode();
}

void Inst::decode(){
    // parse type
    unit_type = get_bits(raw, 31, 31);
    eff_type = get_bits(raw, 29, 30);
    imm_type = get_bits(raw, 27, 28);
    op_id = get_bits(raw, 25, 26);  

    // get reg
    rd = get_bits(raw, 20, 24);
    rs1 = get_bits(raw, 15, 19);
    rs2 = get_bits(raw, 10, 14);

    // build imm
    switch (imm_type){
        case IMM_A: 
            // {instr[19:0], 12'b0}
            set_bits(imm, 12, 31, get_bits(raw, 0, 19));
            break;
        case IMM_B:
            // {{12{instr[19]}}, instr[19:0]}
            if (get_bits(raw, 19, 19) == 1) set_bits(imm, 20, 31, 0xFFF);
            set_bits(imm, 0, 19, get_bits(raw, 0, 19));
            break;
        case IMM_C:
            // {{17{instr[14]}}, instr[14:0]
            if (get_bits(raw, 14, 14) == 1) set_bits(imm, 15, 31, 0x1FFFF);
            set_bits(imm, 0, 14, get_bits(raw, 0, 14));
            break;
        case IMM_D:
            // {{17{instr[24]}}, instr[24:20], instr[9:0]}
            if (get_bits(raw, 24, 24) == 1) set_bits(imm, 15, 31, 0x1FFFF);
            set_bits(imm, 10, 14, get_bits(raw, 20, 24));
            set_bits(imm, 0, 9, get_bits(raw, 0, 9));
            break;
    }
}

BranchPredictor::Type Inst::branch_type() const {
    using T = BranchPredictor::Type;
    if (eff_type == EFF_NONE && imm_type == IMM_D) return T::Branch;
    if (unit_type == UNIT_ALU && eff_type == EFF_WI && op_id == 0){
        if (imm_type == IMM_B) return T::Jal;
        if (imm_type == IMM_C) return T::Jalr;
    }
    return T::None;
}

Uop Inst::uop() const {
    switch (unit_type){
        case UNIT_ALU:
            switch (eff_type){
                case EFF_NONE:
                    if (imm_type == IMM_D){
                        switch (op_id){
                            case 0: return Uop::BEQ;
                            case 1: return Uop::BNE;
                            case 2: return Uop::BLT;
                            case 3: return Uop::BGE;
                        }
                    }
                    break;
                case EFF_WI:
                    if (imm_type == IMM_B && op_id == 0) return Uop::JAL;
                    if (imm_type == IMM_C){
                        switch (op_id){
                            case 0: return Uop::JALR;
                            case 1: return Uop::ADDI;
                            case 2: return Uop::LOAD; // lw
                            case 3: return Uop::SRA;
                        }
                    }
                    if (imm_type == IMM_D){
                        switch (op_id){
                            case 0: return Uop::ADD;
                            case 1: return Uop::SUB;
                        }
                    }
                    break;
                case EFF_WF:
                    if (imm_type == IMM_C && op_id == 0) return Uop::LOAD; // flw
                    break;
                case EFF_MEM:
                    if (imm_type == IMM_D){
                        switch (op_id){
                            case 0: return Uop::STORE; // sw
                            case 1: return Uop::STORE; // fsw
                        }
                    }
                    break;
            }
            break;
        case UNIT_FPU:
            switch (eff_type){
                case EFF_NONE:
                    if (imm_type == IMM_D){
                        switch (op_id){
                            case 0: return Uop::FBEQ;
                            case 1: return Uop::FBNE;
                            case 2: return Uop::FBLT;
                            case 3: return Uop::FBGE;
                        }
                    }
                    break;
                case EFF_WI:
                    if (imm_type == IMM_C && op_id == 0) return Uop::FTOI;
                    break;
                case EFF_WF:
                    if (imm_type == IMM_A && op_id == 0) return Uop::FLI;
                    if (imm_type == IMM_B && op_id == 0) return Uop::FLHI;
                    if (imm_type == IMM_C){
                        switch (op_id){
                            case 0: return Uop::ITOF;
                            case 1: return Uop::FCSIGN;
                            case 2: return Uop::FSQRT;
                        }
                    }
                    if (imm_type == IMM_D){
                        switch (op_id){
                            case 0: return Uop::FADD;
                            case 1: return Uop::FSUB;
                            case 2: return Uop::FMUL;
                            case 3: return Uop::FDIV;
                        }
                    }
                    break;
            }
            break;
    }
    return Uop::NONE; // nop, halt
}

bool Inst::exec(Reg &reg, Mem &mem){
    // execute instrutions
    bool jumped = false;
    switch (unit_type){
        case UNIT_ALU: 
            switch (eff_type){
                case EFF_NONE:
                    switch (imm_type){
                        case IMM_A:
                            switch (op_id){
                                case 0: // nop
                                    /* nop */
                                    break;
                            }
                            break;
                        case IMM_B:
                            break;
                        case IMM_C:
                            break;
                        case IMM_D:
                            switch (op_id){
                                case 0: // beq rs1, rs2, imm
                                    /* if rs1 == rs2, jump to imm */
                                    if (reg.read_x(rs1) == reg.read_x(rs2)){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                                case 1: // bne rs1, rs2, imm
                                    /* if rs1 != rs2, jump to imm */
                                    if (reg.read_x(rs1) != reg.read_x(rs2)){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                                case 2: // blt rs1, rs2, imm
                                    /* if rs1 < rs2, jump to imm */
                                    if (reg.read_x_signed(rs1) < reg.read_x_signed(rs2)){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                                case 3: // bge rs1, rs2, imm
                                    /* if rs1 >= rs2, jump to imm */
                                    if (reg.read_x_signed(rs1) >= reg.read_x_signed(rs2)){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                            }
                            break;
                    }
                    break;
                case EFF_WI:
                    switch (imm_type){
                        case IMM_A:
                            break;
                        case IMM_B:
                            switch (op_id){
                                case 0: // jal rd, imm
                                    /* jump to imm, store ret addr to rd */
                                    reg.write_x(rd, reg.read_pc() + 1);
                                    reg.write_pc_relative(imm);
                                    jumped = true;
                                    break;
                            }
                            break;
                        case IMM_C:
                            switch (op_id){
                                case 0: {// jalr rd, rs1, imm
                                    /* jump to rs1+imm, store ret addr to rd */
                                    uint32_t ret = reg.read_pc() + 1;
                                    reg.write_pc(reg.read_x(rs1) + imm);
                                    reg.write_x(rd, ret);
                                    jumped = true;
                                    break;
                                }
                                case 1: // addi rd rs1 imm
                                    /* rd = rs1 + imm */
                                    reg.write_x(rd, reg.read_x(rs1) + imm);
                                    break;
                                case 2: // lw rd, rs1, imm
                                    /* rd = mem[rs1+imm] */
                                    reg.write_x(rd, mem.read_data(reg.read_x(rs1) + imm));
                                    break;
                                case 3: { // sra rd, rs1, shift
                                    /* rd = rs1 >>a shift (下位6bit符号付き, 負なら左シフト) */
                                    int32_t sh = (int32_t)(imm & 0x3F);
                                    if (sh >= 32) sh -= 64;
                                    int32_t v = (int32_t)reg.read_x(rs1);
                                    if (sh >= 0) reg.write_x(rd, (uint32_t)(v >> sh));
                                    else reg.write_x(rd, sh == -32 ? 0u : (uint32_t)v << (-sh));
                                    break;
                                }
                            }
                            break;
                        case IMM_D:
                            switch (op_id){
                                case 0: // add rd, rs1, rs2
                                    /* rd = rs1 + rs2 */ // NOTE: unsignedで良い
                                    reg.write_x(rd, reg.read_x(rs1) + reg.read_x(rs2));
                                    break;
                                case 1: // sub rd, rs1, rs2
                                    /* rd = rs1 - rs2 */
                                    reg.write_x(rd, reg.read_x(rs1) - reg.read_x(rs2));
                                    break;
                            }
                            break;
                    }
                    break;
                case EFF_WF:
                    switch (imm_type){
                        case IMM_A:
                            break;
                        case IMM_B:
                            break;
                        case IMM_C:
                            switch (op_id){
                                case 0: // flw rd, rs1, imm
                                    /* rd(f) = mem[rs1+imm] */
                                    reg.write_f(rd, mem.read_data(reg.read_x(rs1) + imm));
                                    break;
                            }
                            break;
                        case IMM_D:
                            break;
                    }
                    break;
                case EFF_MEM:
                     switch (imm_type){
                        case IMM_A:
                            break;
                        case IMM_B:
                            break;
                        case IMM_C:
                            break;
                        case IMM_D:
                            switch (op_id){
                                case 0: // sw rs1, rs2, imm
                                    /* mem[rs1+imm] = rs2 */
                                    mem.write_data(reg.read_x(rs1) + imm, reg.read_x(rs2));
                                    break;
                                case 1: // fsw rs1, rs2, imm
                                    /* mem[rs1+imm] = rs2(f) */
                                    mem.write_data(reg.read_x(rs1) + imm, reg.read_f(rs2));
                            }
                            break;
                    }
                    break;
            }
            break;
        case UNIT_FPU: // TODO: emulate hardware FPU eventually
            switch (eff_type){
                case EFF_NONE:
                    switch (imm_type){
                        case IMM_A:
                            break;
                        case IMM_B:
                            break;
                        case IMM_C:
                            break;
                        case IMM_D:
                            switch (op_id){
                                case 0: // fbeq rs1(f), rs2(f), imm
                                    /* if rs1(f) == rs2(f), jump to imm */
                                    if (to_float(reg.read_f(rs1)) == to_float(reg.read_f(rs2))){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                                case 1: // fbne rs1(f), rs2(f), imm
                                    /* if rs1(f) != rs2(f), jump to imm */
                                    if (to_float(reg.read_f(rs1)) != to_float(reg.read_f(rs2))){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                                case 2: // fblt rs1(f), rs2(f), imm
                                    /* if rs1(f) < rs2(f), jump to imm */
                                    if (to_float(reg.read_f(rs1)) < to_float(reg.read_f(rs2))){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                                case 3: // fbge rs1(f), rs2(f), imm
                                    /* if rs1(f) >= rs2(f), jump to imm */
                                    if (to_float(reg.read_f(rs1)) >= to_float(reg.read_f(rs2))){
                                        reg.write_pc_relative(imm);
                                        jumped = true;
                                    }
                                    break;
                            }
                            break;
                    }
                    break;
                case EFF_WI:
                    switch (imm_type){
                        case IMM_A:
                            break;
                        case IMM_B:
                            break;
                        case IMM_C:
                            switch (op_id){
                                case 0: // ftoi  rd, rs1(f)
                                    /* rd = int(rs1(f)) */ // NOTE: 四捨五入
                                    reg.write_x(rd, fpu::ftoi(reg.read_f(rs1)));
                                    break;
                            }
                            break;
                    }
                    break;
                case EFF_WF:
                    switch (imm_type){
                        case IMM_A:
                            switch (op_id){
                                case 0: // fli rd(f), imm(f[31:12])
                                    /* rd(f) =  imm | 12'b0' */ 
                                    reg.write_f(rd, imm);
                                    break;
                            }
                            break;
                        case IMM_B:
                            switch (op_id){
                                case 0: // flhi rd(f), imm
                                    /* rd(f) = table[imm[4:0]] (same as flhi.sv) */
                                    static const uint32_t flhi_table[14] = {
                                        0xbe4ccccd, 0xbdcccccd, 0x38d1b717, 0x3c23d70a, 0x3c8efa35, 0x3d4ccccd, 0x3dcccccd,
                                        0x3e19999a, 0x3e4ccccd, 0x3e99999a, 0x3f666666, 0x40490fdb, 0x4cbebc20, 0x4e6e6b28
                                    };
                                    uint32_t k = imm & 0x1f;
                                    reg.write_f(rd, k < 14 ? flhi_table[k] : 0);
                                    break;
                            }
                            break;
                        case IMM_C:
                            switch (op_id){
                                case 0: // itof rd(f), rs1
                                    /* rd(f) = float(rs1) */
                                    reg.write_f(rd, fpu::itof(reg.read_x(rs1)));
                                    break;
                                case 1: { // fcsign rd(f), rs1(f), flag (fmv = flag 0)
                                    /* rd(f) = {sign, rs1(f)[30:0]}, sign = (rs1.sign & ~flag[1]) ^ flag[0] */
                                    uint32_t v = reg.read_f(rs1);
                                    uint32_t sign = (((v >> 31) & ~(imm >> 1)) ^ imm) & 1;
                                    reg.write_f(rd, (sign << 31) | (v & 0x7FFFFFFFu));
                                    break;
                                }
                                case 2: // fsqrt rd(f), rs1(f)
                                    /* rd(f) = sqrt(rs1(f)) */
                                    reg.write_f(rd, fpu::fsqrt(reg.read_f(rs1)));
                                    break;
                            }
                            break;
                        case IMM_D:
                            switch (op_id){
                                case 0: // fadd rd(f), rs1(f), rs2(f)
                                    /* rd(f) = rs1(f) + rs2(f) */
                                    reg.write_f(rd, fpu::fadd(reg.read_f(rs1), reg.read_f(rs2)));
                                    break;
                                case 1: // fsub rd(f), rs1(f), rs2(f)
                                    /* rd(f) = rs1(f) - rs2(f) */
                                    reg.write_f(rd, fpu::fsub(reg.read_f(rs1), reg.read_f(rs2)));
                                    break;
                                case 2: // fmul rd(f), rs1(f), rs2(f)
                                    /* rd(f) = rs1(f) * rs2(f) */
                                    reg.write_f(rd, fpu::fmul(reg.read_f(rs1), reg.read_f(rs2)));
                                    break;
                                case 3: // fdiv rd(f), rs1(f), rs2(f)
                                    /* rd(f) = rs1(f) / rs2(f) */
                                    reg.write_f(rd, fpu::fdiv(reg.read_f(rs1), reg.read_f(rs2)));
                                    break;  
                            }
                            break;
                    }
                    break;
                case EFF_MEM:
                    switch (imm_type){
                        case IMM_A:
                            break;
                        case IMM_B:
                            break;
                        case IMM_C:
                            break;
                        case IMM_D:
                            switch (op_id){
                                case 0:
                                    break;
                                case 1:
                                    break;
                                case 2:
                                    break;
                                case 3: // halt
                                    /* stop */
                                    return false;
                            }
                    }
                    break;
            }
            break;
    }
    // TODO: calc timing?
    // incr pc if not jumped
    if (!jumped) reg.incr_pc();
    return true;
}

InstInfo Inst::info(uint32_t pc, Reg &reg) const {
    InstInfo in;
    in.pc = pc;
    in.uop = uop();
    auto x = [](uint32_t r) { return r ? (int)r : -1; };
    auto f = [](uint32_t r) { return r ? (int)r + 32 : -1; };
    switch (in.uop) {
        case Uop::BEQ: case Uop::BNE: case Uop::BLT: case Uop::BGE: in.rs1 = x(rs1); in.rs2 = x(rs2); break;
        case Uop::JAL: in.rd = x(rd); break;
        case Uop::JALR: case Uop::ADDI: case Uop::SRA: in.rd = x(rd); in.rs1 = x(rs1); break;
        case Uop::ADD: case Uop::SUB: in.rd = x(rd); in.rs1 = x(rs1); in.rs2 = x(rs2); break;
        case Uop::LOAD: in.rd = eff_type == EFF_WF ? f(rd) : x(rd); in.rs1 = x(rs1); break;
        case Uop::STORE: in.rs1 = x(rs1); in.rs2 = op_id == 1 ? f(rs2) : x(rs2); break;
        case Uop::FBEQ: case Uop::FBNE: case Uop::FBLT: case Uop::FBGE: in.rs1 = f(rs1); in.rs2 = f(rs2); break;
        case Uop::FLI: case Uop::FLHI: in.rd = f(rd); break;
        case Uop::FTOI: in.rd = x(rd); in.rs1 = f(rs1); break;
        case Uop::ITOF: in.rd = f(rd); in.rs1 = x(rs1); break;
        case Uop::FCSIGN: case Uop::FSQRT: in.rd = f(rd); in.rs1 = f(rs1); break;
        case Uop::FADD: case Uop::FSUB: case Uop::FMUL: case Uop::FDIV: in.rd = f(rd); in.rs1 = f(rs1); in.rs2 = f(rs2); break;
        default: break;
    }
    if (in.uop == Uop::LOAD || in.uop == Uop::STORE) {
        in.addr = reg.read_x(rs1) + imm;
    }
    return in;
}
