// translate/backends/cpp17_tree/entry.hpp -- the C++17 back end on the typed tree, called typed: a Python unit's header and source
// (unit), a Java program's whole text (whole_program), each from L2 documents as JSON; native_l2::Library calls these.
//
//     const cpp17tree::Unit u = cpp17tree::unit(doc, api_maps_text);
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "core/json_fwd.hpp"
#include "core/ordered_map.hpp"

namespace cb::translate::cpp17tree {

// A Python unit's C++: its header, its source, and each function's lines in the source (first, last).
struct Unit {
    std::string header;
    std::string source;
    OrderedMap<std::string, std::pair<std::int64_t, std::int64_t>> spans;
};

// A call that failed: `type` "Cpp17Decline" (the back end does not write this), else the failure's word.
struct Fault : std::runtime_error {
    std::string type;
    Fault(std::string t, const std::string& message) : std::runtime_error(message), type(std::move(t)) {}
};

// The C++ of one Python unit's document; `api_maps`: the API maps' folder, as text.
Unit unit(const Json& doc, std::string_view api_maps);
// The whole C++ of a Java program's units; `main`: the class whose main runs, when said.
std::string whole_program(std::span<const Json> units, const std::optional<std::string>& main);

}  // namespace cb::translate::cpp17tree
