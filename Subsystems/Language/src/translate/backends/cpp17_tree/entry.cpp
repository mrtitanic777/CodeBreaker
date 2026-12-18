// translate/backends/cpp17_tree/entry.cpp -- the C++17 back end called typed (entry.hpp): each unit's document made a tree
// (l2::from_json), the answer read from the back end's values, a failure thrown as a Fault.
#include "translate/backends/cpp17_tree/entry.hpp"

#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/big_stack.hpp"
#include "core/json.hpp"
#include "translate/backends/cpp17_tree/cpp17tree.hpp"
#include "translate/l2.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 3)
#endif
#include "translate/support/pyjson.hpp"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif


namespace cb::translate::cpp17tree {

namespace {

// The back end called on a large stack (it recurses as the Python did: core/big_stack.hpp), its failure thrown here as a Fault.
template <class F>
auto deep(F&& f) -> decltype(f()) {
    std::optional<decltype(f())> out;
    std::exception_ptr failed;
    run_on_big_stack([&] {
        try {
            out.emplace(f());
        } catch (Decline& e) {
            failed = std::make_exception_ptr(Fault("Cpp17Decline", e.what()));
        } catch (py::PyError& e) {
            failed = std::make_exception_ptr(Fault(e.type, e.what()));
        } catch (std::exception& e) {
            failed = std::make_exception_ptr(Fault("failed", std::string("native: ") + e.what()));
        }
    });
    if (failed) std::rethrow_exception(failed);
    return std::move(*out);
}

std::string text_or_empty(const V& v) { return v.is_str() ? v.str() : std::string(); }

}  // namespace

Unit unit(const Json& doc, std::string_view api_maps) {
    return deep([&] {
        Arena arena;
        Made made(arena);
        const V r = write_unit(l2::from_json(arena, doc), std::string(api_maps));
        Unit out;
        out.header = text_or_empty(r.seq().at(0));
        out.source = text_or_empty(r.seq().at(1));
        for (const auto& [name, span] : r.seq().at(2).items())
            out.spans.insert_or_assign(text_or_empty(name), std::make_pair(span.seq().at(0).as_int(), span.seq().at(1).as_int()));
        return out;
    });
}

std::string whole_program(std::span<const Json> units, const std::optional<std::string>& main) {
    return deep([&] {
        Arena arena;
        Made made(arena);
        std::vector<NodeP> trees;
        for (const Json& d : units) trees.push_back(l2::from_json(arena, d));
        return program(trees, main ? V(*main) : V());
    });
}

}  // namespace cb::translate::cpp17tree
