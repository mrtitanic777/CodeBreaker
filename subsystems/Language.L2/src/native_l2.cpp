// translate/native_l2.cpp -- the typed client of the back ends (see native_l2.hpp).
#include "l2/native_l2.hpp"

#include <mutex>
#include <nlohmann/json.hpp>

#include "core/arena.hpp"
#include "core/json.hpp"
#include "l2/backends/c/entry.hpp"
#include "l2/backends/cpp17_tree/entry.hpp"
#include "l2/l2.hpp"

#if defined(_MSC_VER)
#pragma warning(push, 3)   // (Python's value semantics: compiled under their own flags)
#endif
#include "l2/support/l2schema.hpp"
#include "l2/support/pyjson.hpp"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace cb::translate::native_l2 {
namespace {

// A document's text as the C back end keys the trees it holds: ASCII only (every non-ASCII character escaped).
std::string text_of_doc(const Json& doc) { return doc.dump(-1, ' ', true); }

[[noreturn]] void not_stood_in(std::string_view entry) {
    throw LibraryError(std::string(fault::no_entry), "the stand-in has no entry " + std::string(entry));
}

// A back end called, its failure thrown as the library's (Declined, Cpp17Declined, LibraryError).
template <class F>
auto called(F&& f) -> decltype(f()) {
    try {
        return f();
    } catch (const ctree::Fault& e) {
        if (e.type == "Decline") throw Declined(e.what());
        throw LibraryError(fault_word(e.type), e.what());
    } catch (const cpp17tree::Fault& e) {
        if (e.type == "Cpp17Decline") throw Cpp17Declined(e.what());
        throw LibraryError(fault_word(e.type), e.what());
    }
}

}  // namespace

std::string fault_word(std::string_view word) {
    static const std::pair<std::string_view, std::string_view> words[] = {
        {"KeyError", fault::missing},          {"ValueError", fault::bad_value}, {"TypeError", fault::wrong_type},
        {"IndexError", fault::out_of_range},   {"AttributeError", fault::no_entry}, {"RuntimeError", fault::failed},
    };
    for (const auto& [theirs, ours] : words)
        if (word == theirs) return std::string(ours);
    return std::string(word);
}

std::vector<ir::Node*> handed_order(ir::Node* function) {
    std::vector<ir::Node*> out;
    auto* m = function != nullptr ? ir::get<ir::MethodDecl>(function) : nullptr;
    if (m == nullptr) return out;
    auto into = [&out](auto& self, ir::Node* x) -> void {   // (translate/backends/c's walk_into)
        out.push_back(x);
        ir::visit(*x, [&](auto& k) { k.each_child([&](ir::Node*& c) { self(self, c); }); });
    };
    for (ir::Node* n : ir::statements(m->body))
        if (n != nullptr) into(into, n);
    return out;
}

// ---- what a stand-in answers by default: nothing ------------------------------------------------------------------------------

std::string StandIn::function(const Json&, const ctree::Given*, ctree::Left*) const { not_stood_in("function"); }
OrderedMap<std::string, std::string> StandIn::prototypes(const std::vector<std::pair<std::string, const ctree::HeadingFacts*>>&) const {
    not_stood_in("prototypes");
}
ctree::Plans StandIn::segment_plan(const ctree::SegmentPlanInput&) const { not_stood_in("segment_plan"); }
ctree::Plans StandIn::caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>&, const OrderedMap<std::string, bool>&) const {
    not_stood_in("caller_frame_plan");
}
std::optional<std::vector<std::string>> StandIn::seg_layout(const OrderedMap<std::int64_t, std::string>&) const { not_stood_in("seg_layout"); }
std::string StandIn::signature(const Json&) const { not_stood_in("signature"); }
std::string StandIn::type_text(const Json&, std::string_view, bool) const { not_stood_in("type_text"); }
std::optional<std::int64_t> StandIn::takes32(std::string_view) const { not_stood_in("takes32"); }
ModuleNames StandIn::module_names32(const Json&) const { not_stood_in("module_names32"); }
std::set<std::string> StandIn::type_names(const Json&) const { not_stood_in("type_names"); }
std::vector<std::string> StandIn::parameter_names(const Json&) const { not_stood_in("parameter_names"); }
std::vector<StructAccess> StandIn::struct_accesses(const Json&, std::string_view) const { not_stood_in("struct_accesses"); }
std::set<std::string> StandIn::flags(const Json&, const ctree::Given*) const { not_stood_in("flags"); }

// ---- the library ----------------------------------------------------------------------------------------------------------------

struct Library::Impl {
    std::shared_ptr<const StandIn> stand_in;   // a test's; null: the back ends in this program
    std::mutex lock;
    std::string schema_text;                   // the schema validate was last given, and what it made of it
    std::shared_ptr<const l2schema::Schema> schema;
};

Library::Library(std::shared_ptr<const StandIn> stand_in) : impl_(std::make_shared<Impl>()) { impl_->stand_in = std::move(stand_in); }

Library Library::builtin() { return Library(); }

// ---- the C back end ---------------------------------------------------------------------------------------------------------------

std::string Library::function(const Json& doc, std::span<const std::string> moved, const std::optional<std::set<std::string>>& far,
                              std::vector<Handed>* handed) const {
    if (impl_->stand_in) return impl_->stand_in->function(doc, nullptr, nullptr);
    return called([&] { return ctree::function_text(text_of_doc(doc), moved, far, nullptr, nullptr, handed); });
}

std::string Library::function(const Json& doc, std::span<const std::string> moved, const ctree::Given& given, ctree::Left* left,
                              std::vector<Handed>* handed) const {
    if (impl_->stand_in) return impl_->stand_in->function(doc, &given, left);
    return called([&] { return ctree::function_text(text_of_doc(doc), moved, std::nullopt, &given, left, handed); });
}

ModuleText Library::module(const Json& doc, std::span<const std::string> moved) const {
    return called([&] { return ctree::module_of(doc, moved); });
}

std::string Library::fragment(const Json& node) const {
    return called([&] { return ctree::fragment_of(node); });
}

std::string Library::type_text(const Json& type, std::string_view name, bool far) const {
    if (impl_->stand_in) return impl_->stand_in->type_text(type, name, far);
    return called([&] { return ctree::type_of(type, std::string(name), far); });
}

std::string Library::expr(const Json& expression) const {
    return called([&] { return ctree::expression(expression); });
}

std::string Library::condition(const Json& expression, bool inner) const {
    return called([&] { return ctree::branch_condition(expression, inner); });
}

std::set<std::string> Library::flags(const Json& doc, const ctree::Given* given) const {
    if (impl_->stand_in) return impl_->stand_in->flags(doc, given);
    return called([&] { return ctree::flags(text_of_doc(doc), given); });
}

std::string Library::signature(const Json& doc) const {
    if (impl_->stand_in) return impl_->stand_in->signature(doc);
    return called([&] { return ctree::signature(text_of_doc(doc)); });
}

std::optional<std::int64_t> Library::takes32(std::string_view heading) const {
    if (impl_->stand_in) return impl_->stand_in->takes32(heading);
    return called([&] { return ctree::takes_of(std::string(heading)); });
}

ModuleNames Library::module_names32(const Json& doc) const {
    if (impl_->stand_in) return impl_->stand_in->module_names32(doc);
    return called([&] { return ctree::module_names32(text_of_doc(doc)); });
}

std::set<std::string> Library::type_names(const Json& doc) const {
    if (impl_->stand_in) return impl_->stand_in->type_names(doc);
    return called([&] { return ctree::type_names(text_of_doc(doc)); });
}

std::vector<std::string> Library::parameter_names(const Json& doc) const {
    if (impl_->stand_in) return impl_->stand_in->parameter_names(doc);
    return called([&] { return ctree::parameter_names(text_of_doc(doc)); });
}

std::vector<StructAccess> Library::struct_accesses(const Json& doc, std::string_view param) const {
    if (impl_->stand_in) return impl_->stand_in->struct_accesses(doc, param);
    return called([&] { return ctree::struct_accesses(text_of_doc(doc), std::string(param)); });
}

// ... of a tree (a stand-in is told its document)

std::string Library::function(ir::Node& tree, std::span<const std::string> moved) const {
    if (impl_->stand_in) return impl_->stand_in->function(l2::to_json(tree), nullptr, nullptr);
    return called([&] { return ctree::function_text(tree, moved, std::nullopt, nullptr, nullptr, nullptr); });
}

std::string Library::function(ir::Node& tree, std::span<const std::string> moved, const ctree::Given& given, ctree::Left* left) const {
    if (impl_->stand_in) return impl_->stand_in->function(l2::to_json(tree), &given, left);
    return called([&] { return ctree::function_text(tree, moved, std::nullopt, &given, left, nullptr); });
}

std::string Library::signature(ir::Node& tree) const {
    if (impl_->stand_in) return impl_->stand_in->signature(l2::to_json(tree));
    return called([&] { return ctree::signature(tree); });
}

ModuleNames Library::module_names32(ir::Node& tree) const {
    if (impl_->stand_in) return impl_->stand_in->module_names32(l2::to_json(tree));
    return called([&] { return ctree::module_names32(tree); });
}

std::set<std::string> Library::type_names(ir::Node& tree) const {
    if (impl_->stand_in) return impl_->stand_in->type_names(l2::to_json(tree));
    return called([&] { return ctree::type_names(tree); });
}

std::vector<std::string> Library::parameter_names(ir::Node& tree) const {
    if (impl_->stand_in) return impl_->stand_in->parameter_names(l2::to_json(tree));
    return called([&] { return ctree::parameter_names(tree); });
}

std::vector<StructAccess> Library::struct_accesses(ir::Node& tree, std::string_view param) const {
    if (impl_->stand_in) return impl_->stand_in->struct_accesses(l2::to_json(tree), param);
    return called([&] { return ctree::struct_accesses(tree, std::string(param)); });
}

OrderedMap<std::string, std::string> Library::prototypes(const std::vector<std::pair<std::string, const ctree::HeadingFacts*>>& headings) const {
    if (impl_->stand_in) return impl_->stand_in->prototypes(headings);
    return called([&] { return ctree::prototypes(headings); });
}

ctree::Plans Library::segment_plan(const ctree::SegmentPlanInput& in) const {
    if (impl_->stand_in) return impl_->stand_in->segment_plan(in);
    return called([&] { return ctree::segment_plan(in); });
}

ctree::Plans Library::caller_frame_plan(const OrderedMap<std::string, std::optional<std::string>>& reports, const OrderedMap<std::string, bool>& frames) const {
    if (impl_->stand_in) return impl_->stand_in->caller_frame_plan(reports, frames);
    return called([&] { return ctree::caller_frame_plan(reports, frames); });
}

std::optional<std::vector<std::string>> Library::seg_layout(const OrderedMap<std::int64_t, std::string>& fields) const {
    if (impl_->stand_in) return impl_->stand_in->seg_layout(fields);
    std::vector<std::pair<std::int64_t, std::string>> in;
    for (const auto& [offset, type] : fields) in.emplace_back(offset, type);
    return called([&] { return ctree::seg_layout(in); });
}

ArgumentList Library::arguments_at(std::string_view text, std::int64_t open_paren) const {
    return called([&] { return ctree::call_arguments(std::string(text), open_paren); });
}

std::optional<std::int64_t> Library::words(std::string_view type) const {
    return called([&] { return ctree::stack_words(std::string(type)); });
}

std::optional<Definition> Library::parameters(std::string_view text) const {
    return called([&] { return ctree::definition_of(std::string(text)); });
}

std::optional<std::int64_t> Library::argument_words(std::string_view argument, const Json& types) const {
    return called([&] { return ctree::argument_stack_words(std::string(argument), types); });
}

// ---- the C++17 back end -------------------------------------------------------------------------------------------------------------

Cpp17Unit Library::cpp17_unit(const Json& unit, std::string_view api_maps) const {
    return called([&] { return cpp17tree::unit(unit, api_maps); });
}

std::string Library::cpp17_program(std::span<const Json> units, const std::optional<std::string>& main) const {
    return called([&] { return cpp17tree::whole_program(units, main); });
}

// ---- the L2 core ------------------------------------------------------------------------------------------------------------------

std::string Library::roundtrip_text(const Json& doc) const {
    try {
        Arena arena;
        const Json back = l2::to_json(*l2::from_json(arena, doc));
        return py::json_dump(py::json_parse(back.dump(-1, ' ', true)));
    } catch (const py::PyError& e) {
        throw LibraryError(fault_word(e.type), e.what());
    } catch (const LibraryError&) {
        throw;
    } catch (const std::exception& e) {
        throw LibraryError(std::string(fault::failed), std::string("native: ") + e.what());
    }
}

Validation Library::validate(const Json& doc, std::string_view schema_text) const {
    try {
        std::shared_ptr<const l2schema::Schema> schema;
        {
            std::lock_guard hold(impl_->lock);
            if (!impl_->schema || impl_->schema_text != schema_text) {
                impl_->schema = std::make_shared<const l2schema::Schema>(py::json_parse(std::string(schema_text), true));
                impl_->schema_text = std::string(schema_text);
            }
            schema = impl_->schema;
        }
        Validation out;
        out.valid = schema->valid(py::json_parse(text_of_doc(doc), true), &out.why);
        return out;
    } catch (const py::PyError& e) {
        throw LibraryError(fault_word(e.type), e.what());
    } catch (const LibraryError&) {
        throw;
    } catch (const std::exception& e) {
        throw LibraryError(std::string(fault::failed), std::string("native: ") + e.what());
    }
}

}  // namespace cb::translate::native_l2
