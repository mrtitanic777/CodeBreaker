// A translation unit: one source file with all it includes, read.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "build/front/arena.hpp"
#include "build/front/declarations.hpp"
#include "build/front/diagnostics.hpp"
#include "build/front/target.hpp"
#include "build/front/tree.hpp"
#include "build/front/types.hpp"

namespace cb::build::front {

// #pragma comment(lib, "x"), comment(user, ...) and so on, for the object file.
struct LinkerComment {
    enum class Kind : std::uint8_t { Library, User, Compiler, Executable, Linker };
    Kind kind = Kind::Library;
    std::string text;
};

// What is said of a function only when it is made: one nobody calls may be left out.
struct HeldWarning {
    const FunctionDeclaration* function = nullptr;
    Diagnostic said;
};

// A segment of 16-bit code that the source names: #pragma data_seg, code_seg and alloc_text, _segname("X").
struct NamedSegment {
    enum class Kind : std::uint8_t { Unknown, Data, Code };     // (only the pragmas say it)
    Name name = nullptr;
    Kind kind = Kind::Unknown;
    Name class_name = nullptr;      // the first a pragma gives it holds for all of it; null: the usual one
};

struct Unit {
    explicit Unit(const Target& t) : target(t), diagnostics(files), types(arena, target), file_scope(arena.make<Scope>(ScopeKind::File, nullptr)) {}
    Unit(const Unit&) = delete;
    Unit& operator=(const Unit&) = delete;

    Target target;
    Files files;
    Diagnostics diagnostics;
    Arena arena;
    TypeTable types;
    Scope* file_scope;
    std::vector<ValueDeclaration*> defined;     // the functions and variables of the object file, in the order of the source
    std::vector<LinkerComment> comments;
    std::vector<HeldWarning> held_warnings;
    std::vector<NamedSegment> segments;         // in the order in which the source first names them
    NamedSegment& segment(Name name) {
        const auto known = std::ranges::find(segments, name, &NamedSegment::name);
        return known != segments.end() ? *known : segments.emplace_back(NamedSegment{name});
    }
    Name initializers_segment = nullptr;        // #pragma init_seg: where the addresses of the functions stand that make the objects
    std::size_t initializers_from = 0;          // how many of `defined` there were before it
    std::vector<Name> return_twice;             // #pragma returns_twice: functions that are setjmp by another name
    bool member_pointers_are_said = false;      // there was a #pragma pointers_to_members
    bool has_displacements = target.has_displacements();        // ... or what #pragma vtordisp says
    std::uint32_t registered_ends = 0;          // 16-bit C++: how many places the file calls _fatexit in; the library wants room for each
    std::unordered_map<Name, const CallRules*> call_rules;      // #pragma aux with the name of a function or a variable
};

}  // namespace cb::build::front
