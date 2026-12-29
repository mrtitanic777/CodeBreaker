// Sources in C++, read for tests.
#pragma once

#include <optional>
#include <string>

#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/parser.hpp"
#include "build/front/preprocessor.hpp"

namespace cb::build::front::cplusplus {

inline Target target_of(int version) {
    Target t = version == 800 ? Target::bits16() : Target::bits32();
    t.version = version;
    t.language = Language::Cpp;
    return t;
}

struct Reading {
    Unit unit;
    std::unique_ptr<CppParts> cpp;
    explicit Reading(const std::string& source, Target target = target_of(1000), bool makes_c = false) : unit(target) {
        try {
            Preprocessor p(unit, [](const std::string&) { return std::nullopt; });
            cpp = make_cpp_parts(unit, "a.cpp", makes_c);
            Parser parser(unit, p.run(source, "a.cpp"), cpp.get());
            parser.parse_unit();
        } catch (const FatalError&) {
            // (it is among what was said)
        }
    }
    std::string said() const {
        std::string out;
        for (const Diagnostic& d : unit.diagnostics.all())
            out += (out.empty() ? "" : " | ") + unit.diagnostics.text_of(d);
        return out;
    }
    // The numbers of all that was said: "2248 2065".
    std::string numbers() const {
        std::string out;
        for (const Diagnostic& d : unit.diagnostics.all()) out += (out.empty() ? "" : " ") + std::to_string(d.number);
        return out;
    }
    Declaration* find(const char* name) { return unit.file_scope->find(unit.arena.name(name)); }
};

} // namespace cb::build::front::cplusplus
