#include "build/front/words.hpp"

#include <string>
#include <string_view>

namespace cb::build::front {
namespace {

struct Spelled {
    std::string_view text;
    Word word;
};

constexpr Spelled kC[] = {
    {"auto", Word::Auto}, {"break", Word::Break}, {"case", Word::Case}, {"char", Word::Char}, {"const", Word::Const}, {"continue", Word::Continue}, {"default", Word::Default}, {"do", Word::Do},
    {"double", Word::Double}, {"else", Word::Else}, {"enum", Word::Enum}, {"extern", Word::Extern}, {"float", Word::Float}, {"for", Word::For}, {"goto", Word::Goto}, {"if", Word::If}, {"int", Word::Int},
    {"long", Word::Long}, {"register", Word::Register}, {"return", Word::Return}, {"short", Word::Short}, {"signed", Word::Signed}, {"sizeof", Word::Sizeof}, {"static", Word::Static},
    {"struct", Word::Struct}, {"switch", Word::Switch}, {"typedef", Word::Typedef}, {"union", Word::Union}, {"unsigned", Word::Unsigned}, {"void", Word::Void}, {"volatile", Word::Volatile}, {"while", Word::While},
};
// With one underscore or two.
constexpr Spelled kMicrosoft[] = {
    {"cdecl", Word::Cdecl}, {"fastcall", Word::Fastcall}, {"asm", Word::Asm}, {"emit", Word::Emit}, {"inline", Word::Inline}, {"based", Word::Based},
    {"try", Word::Try}, {"except", Word::Except}, {"finally", Word::Finally}, {"leave", Word::Leave}, {"stdcall", Word::Stdcall},
};
constexpr Spelled kMicrosoft16[] = {
    {"near", Word::Near}, {"far", Word::Far}, {"huge", Word::Huge}, {"segment", Word::SegmentType}, {"segname", Word::SegmentName}, {"self", Word::Self}, {"pascal", Word::Pascal},
    {"fortran", Word::Pascal}, {"interrupt", Word::Interrupt}, {"export", Word::Export}, {"loadds", Word::LoadDs}, {"saveregs", Word::SaveRegs},
};
constexpr Spelled kMicrosoft32[] = {
    {"int8", Word::Int8}, {"int16", Word::Int16}, {"int32", Word::Int32}, {"int64", Word::Int64},
    {"unaligned", Word::Unaligned}, {"forceinline", Word::ForceInline}, {"declspec", Word::Declspec},
};
constexpr Spelled kCpp[] = {
    {"asm", Word::Asm}, {"catch", Word::CatchCpp}, {"class", Word::Class}, {"delete", Word::Delete}, {"friend", Word::Friend}, {"inline", Word::Inline}, {"new", Word::New}, {"operator", Word::Operator},
    {"private", Word::Private}, {"protected", Word::Protected}, {"public", Word::Public}, {"template", Word::Template}, {"this", Word::This}, {"throw", Word::Throw}, {"try", Word::TryCpp}, {"virtual", Word::Virtual},
    {"__single_inheritance", Word::SingleInheritance}, {"__multiple_inheritance", Word::MultipleInheritance}, {"__virtual_inheritance", Word::VirtualInheritance},
};
constexpr Spelled kCppOf4[] = {
    {"const_cast", Word::ConstCast}, {"dynamic_cast", Word::DynamicCast}, {"mutable", Word::Mutable}, {"namespace", Word::Namespace}, {"reinterpret_cast", Word::ReinterpretCast},
    {"static_cast", Word::StaticCast}, {"typeid", Word::TypeId}, {"using", Word::Using},
};
constexpr Spelled kCppOf5[] = {
    {"bool", Word::Bool}, {"explicit", Word::Explicit}, {"false", Word::False}, {"true", Word::True}, {"typename", Word::TypeName},
};

}  // namespace

Words::Words(Arena& arena, const Target& target) {
    const auto add = [&](const Spelled& s, std::string_view before = {}) { words_[arena.name(std::string(before) + std::string(s.text))] = s.word; };
    for (const Spelled& s : kC) add(s);
    const auto microsoft = [&](const Spelled& s) {
        add(s, "_");
        add(s, "__");
    };
    for (const Spelled& s : kMicrosoft) microsoft(s);
    add({"_Packed", Word::Packed});     // (not Microsoft's: `_Packed struct` is one with /Zp1)
    if (target.extensions) add({"cdecl", Word::Cdecl});     // (the one of these words that every version knows without an underscore)
    if (target.is_16()) {
        add({"__near32", Word::Near32});
        for (const Spelled& s : kMicrosoft16) microsoft(s);
        if (target.extensions)
            for (const Spelled& s : kMicrosoft16)
                if (s.word == Word::Near || s.word == Word::Far || s.word == Word::Huge || s.word == Word::Pascal || s.word == Word::Interrupt) add(s);
    } else {
        // (1.10 had no __int8 ... __int64; a rebuild's C is written with them)
        const auto is_new = [](Word w) { return w == Word::Int8 || w == Word::Int16 || w == Word::Int32 || w == Word::Int64; };
        for (const Spelled& s : kMicrosoft32)
            if (target.version >= 900 || target.in_omf || !is_new(s.word)) microsoft(s);
        if (target.in_omf) microsoft({"segname", Word::SegmentName});
        if (!target.is_rebuild)
            for (const Spelled s : {Spelled{"near", Word::Obsolete}, Spelled{"far", Word::Obsolete}, Spelled{"huge", Word::Obsolete}, Spelled{"pascal", Word::Obsolete}, Spelled{"fortran", Word::Obsolete}, Spelled{"export", Word::Obsolete}}) {
                microsoft(s);
                if (target.extensions && s.text != "export") add(s);
            }
    }
    if (!target.is_cpp()) return;
    for (const Spelled& s : kCpp) add(s);
    if (target.version >= 1000)
        for (const Spelled& s : kCppOf4) add(s);
    if (target.version >= 1100)
        for (const Spelled& s : kCppOf5) add(s);
}

}  // namespace cb::build::front
