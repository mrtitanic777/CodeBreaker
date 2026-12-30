// The words that are no names: C's, C++'s and Microsoft's.
#pragma once

#include <cstdint>
#include <unordered_map>

#include "build/front/target.hpp"
#include "build/front/token.hpp"

namespace cb::build::front {

enum class Word : std::uint8_t {
    None,
    // C
    Auto, Break, Case, Char, Const, Continue, Default, Do, Double, Else, Enum, Extern, Float, For, Goto, If, Int, Long, Register, Return, Short, Signed, Sizeof, Static, Struct,
    Switch, Typedef, Union, Unsigned, Void, Volatile, While,
    // Microsoft's; each with one or two underscores in front, some without
    Near, Far, Huge, Near32, Based, SegmentType, SegmentName, Self, Cdecl, Pascal, Fastcall, Stdcall, Syscall, Interrupt, Export, LoadDs, SaveRegs, Declspec, Asm, Emit, Inline, ForceInline,
    Int8, Int16, Int32, Int64, Unaligned, Try, Except, Finally, Leave, Packed, SingleInheritance, MultipleInheritance, VirtualInheritance,
    Obsolete,       // those of 16 bits in 32: an error, or left out
    // C++
    CatchCpp, Class, Delete, Friend, New, Operator, Private, Protected, Public, Template, This, Throw, TryCpp, Virtual,
    // C++, later (from version 900, 1000 and 1100 on)
    Bool, ConstCast, DynamicCast, Explicit, False, Mutable, Namespace, ReinterpretCast, StaticCast, True, TypeId, TypeName, Using,
};

class Words {
public:
    Words(Arena& arena, const Target& target);
    Word of(const Token& t) const {
        if (t.kind != TokenKind::Name) return Word::None;
        const auto it = words_.find(t.text);
        return it == words_.end() ? Word::None : it->second;
    }

private:
    std::unordered_map<Name, Word> words_;
};

}  // namespace cb::build::front
