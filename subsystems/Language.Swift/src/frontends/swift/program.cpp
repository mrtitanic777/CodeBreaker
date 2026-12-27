// program.cpp -- see program.hpp.
#include "translate/frontends/swift/program.hpp"

#include <utility>

#include "core/arena.hpp"
#include "translate/backends/c_l2.hpp"
#include "translate/frontends/swift/parser.hpp"

namespace cb::translate::frontends::swift {

extern const char kPrelude[];     // swift_*_embedded.cpp, generated from config/swift
extern const char kRuntimeH[];
extern const char kRuntimeC[];

std::string to_c(const std::vector<SourceText>& sources, const LowerOptions& options) {
    Arena arena;
    std::vector<Source> read;
    read.push_back({parse(arena, kPrelude, "prelude.swift"), "prelude.swift", true});
    for (const SourceText& s : sources) {
        std::vector<const Decl*> types;
        Body body = parse(arena, s.text, s.file, types);
        read.push_back({std::move(body), s.file, false, std::move(types)});
    }
    Sema sema(arena, std::move(read));
    return backends::c_l2::write(*lower(arena, sema, options));
}

std::string_view runtime_h() { return kRuntimeH; }
std::string_view runtime_c() { return kRuntimeC; }

}  // namespace cb::translate::frontends::swift
