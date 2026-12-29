#include "build/codegen16/long_shifts.hpp"

#include <cstdint>

namespace cb::build::codegen16 {

std::vector<Ins> shifted_by(int n, bool left, bool with_sign) {
    std::vector<Ins> code;
    const auto emit = [&](Mop op, int size, const Operand& a = {}, const Operand& b = {}) -> Ins& {
        Ins& ins = code.emplace_back();
        ins.op = op;
        ins.size = size;
        ins.a = a;
        ins.b = b;
        return ins;
    };
    const Operand ax = in(AX), dx = in(DX), al = in(AX, Operand::Part::Low), ah = in(AX, Operand::Part::High), dl = in(DX, Operand::Part::Low), dh = in(DX, Operand::Part::High);
    if (n >= 12 && (left || !with_sign)) {   // the other way round, through the carry, and the halves exchanged
        if (left) emit(Mop::Shr, 2, dx, immediate(1));
        else emit(Mop::Add, 2, ax, ax);
        for (int i = n; i < 16; ++i) {
            if (left) {
                emit(Mop::Rcr, 2, ax, immediate(1));
                emit(Mop::Rcr, 2, dx, immediate(1));
            } else {
                emit(Mop::Adc, 2, dx, dx);
                emit(Mop::Adc, 2, ax, ax);
            }
        }
        emit(Mop::Xchg, 2, ax, dx);
        emit(Mop::And, 2, left ? ax : dx, immediate(left ? static_cast<std::int16_t>(0xFFFF << n) : 0xFFFF >> n));
        return code;
    }
    if (n >= 8) {   // by bytes first
        if (left) {
            emit(Mop::Mov, 1, dh, dl);
            emit(Mop::Mov, 1, dl, ah);
            emit(Mop::Mov, 1, ah, al);
            emit(Mop::Sub, 1, al, al);
        } else {
            emit(Mop::Mov, 1, al, ah);
            emit(Mop::Mov, 1, ah, dl);
            emit(Mop::Mov, 1, dl, dh);
            if (with_sign) {
                emit(Mop::Add, 1, dh, dh);
                emit(Mop::Sbb, 1, dh, dh);
            } else emit(Mop::Sub, 1, dh, dh);
        }
        n -= 8;
    }
    for (; n > 0; --n) {
        if (left) {
            emit(Mop::Add, 2, ax, ax);
            emit(Mop::Adc, 2, dx, dx);
        } else {
            emit(with_sign ? Mop::Sar : Mop::Shr, 2, dx, immediate(1));
            emit(Mop::Rcr, 2, ax, immediate(1));
        }
    }
    return code;
}

std::vector<Ins> shifted_by_cl(bool left, bool with_sign, int again, int end) {
    std::vector<Ins> code;
    const auto emit = [&](Mop op, int size, const Operand& a = {}, const Operand& b = {}) -> Ins& {
        Ins& ins = code.emplace_back();
        ins.op = op;
        ins.size = size;
        ins.a = a;
        ins.b = b;
        return ins;
    };
    const Operand count = in(CX, Operand::Part::Low);
    emit(Mop::Or, 1, count, count);
    Ins& none = emit(Mop::JumpIf, 0);
    none.condition = Condition::Equal;
    none.label = end;
    emit(Mop::Label, 0).label = again;
    if (left) {
        emit(Mop::Add, 2, in(AX), in(AX));
        emit(Mop::Adc, 2, in(DX), in(DX));
    } else {
        emit(with_sign ? Mop::Sar : Mop::Shr, 2, in(DX), immediate(1));
        emit(Mop::Rcr, 2, in(AX), immediate(1));
    }
    emit(Mop::Dec, 1, count);
    Ins& more = emit(Mop::JumpIf, 0);
    more.condition = Condition::NotEqual;
    more.label = again;
    emit(Mop::Label, 0).label = end;
    return code;
}

std::vector<Ins> rotated_by_cl(bool left, int again, int next, int end) {
    std::vector<Ins> code;
    const auto emit = [&](Mop op, int size, const Operand& a = {}, const Operand& b = {}) {
        Ins& ins = code.emplace_back();
        ins.op = op;
        ins.size = size;
        ins.a = a;
        ins.b = b;
    };
    const auto label = [&](int number) {
        emit(Mop::Label, 0);
        code.back().label = number;
    };
    const auto jump_if = [&](Condition c, int to) {
        emit(Mop::JumpIf, 0);
        code.back().condition = c;
        code.back().label = to;
    };
    const Operand count = in(CX, Operand::Part::Low);
    if (end >= 0) {
        emit(Mop::Or, 1, count, count);
        jump_if(Condition::Equal, end);
    }
    label(again);
    if (left) {
        emit(Mop::Add, 2, in(AX), in(AX));
        emit(Mop::Adc, 2, in(DX), in(DX));
        emit(Mop::Adc, 2, in(AX), immediate(0));
    } else {
        emit(Mop::Shr, 2, in(DX), immediate(1));
        emit(Mop::Rcr, 2, in(AX), immediate(1));
        jump_if(Condition::AboveEqual, next);
        emit(Mop::Or, 1, in(DX, Operand::Part::High), immediate(0x80));
        label(next);
    }
    emit(Mop::Dec, 1, count);
    jump_if(Condition::NotEqual, again);
    if (end >= 0) label(end);
    return code;
}

}  // namespace cb::build::codegen16
