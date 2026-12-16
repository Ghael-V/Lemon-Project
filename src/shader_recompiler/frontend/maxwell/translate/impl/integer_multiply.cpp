// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/bit_field.h"
#include "common/common_types.h"
#include "shader_recompiler/exception.h"
#include "shader_recompiler/frontend/maxwell/translate/impl/impl.h"

namespace Shader::Maxwell {
namespace {
/// Upper 32 bits of the 64-bit product of two 32-bit values, each read as signed or unsigned.
/// The IR has no widening multiply, so the unsigned product is built from 16-bit halves (every
/// partial product fits in 32 bits) and then corrected for the operands read as negative.
IR::U32 MultiplyHigh(TranslatorVisitor& v, const IR::U32& a, const IR::U32& b, bool a_signed,
                     bool b_signed) {
    IR::IREmitter& ir{v.ir};
    const IR::U32 low_mask{ir.Imm32(0xffffu)};
    const IR::U32 sixteen{ir.Imm32(16u)};
    const auto low_half{[&](const IR::U32& value) { return ir.BitwiseAnd(value, low_mask); }};
    const auto high_half{
        [&](const IR::U32& value) { return IR::U32{ir.ShiftRightLogical(value, sixteen)}; }};
    const auto add{[&](const IR::U32& x, const IR::U32& y) { return IR::U32{ir.IAdd(x, y)}; }};

    const IR::U32 a_lo{low_half(a)};
    const IR::U32 a_hi{high_half(a)};
    const IR::U32 b_lo{low_half(b)};
    const IR::U32 b_hi{high_half(b)};

    const IR::U32 lo_lo{ir.IMul(a_lo, b_lo)};
    const IR::U32 lo_hi{ir.IMul(a_lo, b_hi)};
    const IR::U32 hi_lo{ir.IMul(a_hi, b_lo)};
    const IR::U32 hi_hi{ir.IMul(a_hi, b_hi)};

    // Bits 16..31 of the product plus what they carry into bit 32 (at most 3 * 0xffff).
    const IR::U32 middle{add(add(high_half(lo_lo), low_half(lo_hi)), low_half(hi_lo))};
    IR::U32 result{add(add(add(hi_hi, high_half(lo_hi)), high_half(hi_lo)), high_half(middle))};

    // Reading an operand as signed subtracts 2^32 from it when its top bit is set, which takes the
    // other (unsigned) operand off the upper half of the product.
    const IR::U32 zero{ir.Imm32(0u)};
    if (a_signed) {
        const IR::U1 a_negative{ir.ILessThan(a, zero, true)};
        result = IR::U32{ir.ISub(result, IR::U32{ir.Select(a_negative, b, zero)})};
    }
    if (b_signed) {
        const IR::U1 b_negative{ir.ILessThan(b, zero, true)};
        result = IR::U32{ir.ISub(result, IR::U32{ir.Select(b_negative, a, zero)})};
    }
    return result;
}

void IntegerMultiply(TranslatorVisitor& v, IR::Reg dest_reg, const IR::U32& op_a,
                     const IR::U32& op_b, bool high, bool a_signed, bool b_signed,
                     bool write_cc) {
    if (write_cc) {
        throw NotImplementedException("IMUL CC");
    }
    // The low half of the product doesn't depend on how the operands are read.
    const IR::U32 result{high ? MultiplyHigh(v, op_a, op_b, a_signed, b_signed)
                              : v.ir.IMul(op_a, op_b)};
    v.X(dest_reg, result);
}
} // Anonymous namespace

void TranslatorVisitor::IMUL32I(u64 insn) {
    // Register A times a 32-bit immediate. HI keeps the upper 32 bits of the 64-bit product.
    union {
        u64 raw;
        BitField<0, 8, IR::Reg> dest_reg;
        BitField<8, 8, IR::Reg> src_reg_a;
        BitField<52, 1, u64> cc;
        BitField<53, 1, u64> high;
        BitField<54, 1, u64> a_signed;
        BitField<55, 1, u64> b_signed;
    } const imul32i{insn};

    IntegerMultiply(*this, imul32i.dest_reg, X(imul32i.src_reg_a), GetImm32(insn),
                    imul32i.high != 0, imul32i.a_signed != 0, imul32i.b_signed != 0,
                    imul32i.cc != 0);
}

} // namespace Shader::Maxwell
