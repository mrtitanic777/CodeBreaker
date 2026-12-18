// sdk/l2.cpp -- l2.h over the L2 library (translate/ir, translate/l2) and the decompiler's documents (Decompiler::raw). A node record is
// made the first time a call reaches the node, and kept with the document: a walk costs one record per node it visits.
#include <cstddef>
#include <deque>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

#include "cb/l2.h"
#include "core/arena.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/text.hpp"
#include "decompile/decompiler.hpp"
#include "engine/lane_kit.hpp"
#include "sdk/runtime.hpp"
#include "translate/ir.hpp"
#include "translate/l2.hpp"

namespace ir = cb::translate::ir;

struct cb_l2_node {
    cb_l2_doc* doc = nullptr;
    const ir::Node* node = nullptr;
    std::optional<std::vector<cb_l2_node*>> children;   // made on first use
    std::optional<std::string> name, type;
};

struct cb_l2_doc {
    std::shared_ptr<cb::Arena> arena;   // the nodes are its (the decompiler's own arena, for a decompiled function)
    const ir::Node* root = nullptr;
    std::deque<cb_l2_node> records;
    std::unordered_map<const ir::Node*, cb_l2_node*> by_node;

    cb_l2_node* record(const ir::Node* n) {
        if (n == nullptr) return nullptr;
        auto [at, made] = by_node.try_emplace(n, nullptr);
        if (made) at->second = &records.emplace_back(cb_l2_node{this, n, std::nullopt, std::nullopt, std::nullopt});
        return at->second;
    }
};

namespace cb::sdk_impl {
namespace {

// The name a node declares or uses: its own `name`, else its symbol's.
std::string l2_name_of(const ir::Node& node) {
    return ir::visit(node, [](const auto& kind) -> std::string {
        if constexpr (requires { kind.name; }) {
            using Name = std::remove_cvref_t<decltype(kind.name)>;
            if constexpr (std::is_same_v<Name, std::string>) {
                if (!kind.name.empty()) return kind.name;
            } else if constexpr (std::is_same_v<Name, std::optional<std::string>>) {
                if (kind.name && !kind.name->empty()) return *kind.name;
            }
        }
        if constexpr (requires { kind.sym; }) {
            using Sym = std::remove_cvref_t<decltype(kind.sym)>;
            if constexpr (std::is_same_v<Sym, ir::SymP>)
                if (kind.sym) return kind.sym->name;
        }
        return {};
    });
}

std::vector<cb_l2_node*>& l2_children_of(cb_l2_node& n) {
    if (!n.children) {
        std::vector<cb_l2_node*> made;
        for (const ir::Node* c : ir::children(*n.node)) made.push_back(n.doc->record(c));
        n.children = std::move(made);
    }
    return *n.children;
}

bool x86_pe_of(const cb_binary& b) {
    const auto* pe = std::get_if<formats::inspect::PeHeaders>(&b.description.headers);
    return pe != nullptr && pe->machine_id == 0x014C;
}

}  // namespace
}  // namespace cb::sdk_impl

using namespace cb::sdk_impl;

extern "C" {

cb_status cb_l2_open_function(const cb_function* function, const cb_work* work_given, cb_l2_doc** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_l2_open_function", [&]() -> cb_status {
        if (const cb_status s = require_init("cb_l2_open_function"); s != CB_OK) return s;
        if (function == nullptr || out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_l2_open_function", "the function or the out pointer is NULL");
        if (const cb_status s = Work::check("cb_l2_open_function", work_given); s != CB_OK) return s;
        cb_binary& b = *function->owner;
        if (!x86_pe_of(b) || function->address.style != CB_ADDRESS_LINEAR)
            return fail(CB_ERROR_UNSUPPORTED, "cb_l2_open_function",
                        std::format("{}: this version gives the L2 documents of 32-bit x86 PE functions alone (this is {})", b.path, b.arch));
        std::lock_guard hold(decompile_lock());
        cb::decompile::decompiler::Decompiler& d = kit().decompiler();
        if (!d.available())
            return fail(CB_ERROR_NOT_FOUND, "cb_l2_open_function", "the native decompiler cannot run (cb_decompiler_check says what is missing)");
        Work work(work_given);
        if (work.stopped()) return work.cancelled("cb_l2_open_function", "nothing was started");
        d.set_progress([&work](std::size_t done, std::size_t total) { work.tell("decompile", done, total); });
        const std::vector<cb::decompile::decompiler::Va> starts{static_cast<cb::decompile::decompiler::Va>(function->address.offset)};
        cb::decompile::c_text::Decompiled made;
        try {
            made = d.raw(on_disk(b), starts, state_dir() / "l2" / cb::text::lower(cb::fs::to_text(on_disk(b).filename())));
        } catch (...) {
            d.set_progress(nullptr);
            throw;
        }
        d.set_progress(nullptr);
        if (work.stopped()) return work.cancelled("cb_l2_open_function", "what the decompiler made is kept in the state folder");
        const auto name = made.by_va.find(starts.front());
        const auto notes = name == made.by_va.end() ? made.notes.end() : made.notes.find(name->second);
        if (notes == made.notes.end() || notes->second.l2 == nullptr)
            return fail(CB_ERROR_NOT_FOUND, "cb_l2_open_function",
                        std::format("{}: the decompiler made no L2 document at 0x{:x} (is it the start of a function?)", b.path, function->address.offset));
        auto doc = std::make_unique<cb_l2_doc>();
        doc->arena = made.arena;
        doc->root = notes->second.l2;
        *out = doc.release();
        return CB_OK;
    });
}

cb_status cb_l2_read(const char* json, size_t size, cb_l2_doc** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_l2_read", [&]() -> cb_status {
        if (json == nullptr || out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_l2_read", "the text or the out pointer is NULL");
        const cb::Json parsed = cb::json::parse(std::string_view(json, size));
        auto doc = std::make_unique<cb_l2_doc>();
        doc->arena = std::make_shared<cb::Arena>();
        if (parsed.is_array()) {   // (a front end's units, one document each: the module that holds them)
            std::vector<ir::Node*> units;
            for (const cb::Json& unit : parsed) units.push_back(cb::translate::l2::from_json(*doc->arena, unit));
            doc->root = cb::translate::l2::module_node(*doc->arena, units);
        } else {
            doc->root = cb::translate::l2::from_json(*doc->arena, parsed);
        }
        *out = doc.release();
        return CB_OK;
    });
}

cb_status cb_l2_write(const cb_l2_doc* doc, const cb_l2_node* node, cb_string* out) {
    if (out != nullptr) *out = cb_string{nullptr, 0};
    return guarded("cb_l2_write", [&]() -> cb_status {
        if (doc == nullptr || out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_l2_write", "the document or the out string is NULL");
        if (node != nullptr && node->doc != doc) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_l2_write", "the node is not one of this document's");
        const ir::Node* from = node != nullptr ? node->node : doc->root;
        *out = make_string(cb::json::dump(cb::translate::l2::to_json(*from), cb::json::Style::Pretty));
        return CB_OK;
    });
}

void cb_l2_free(cb_l2_doc* doc) { delete doc; }

const cb_l2_node* cb_l2_root(const cb_l2_doc* doc) {
    if (doc == nullptr) return nullptr;
    return const_cast<cb_l2_doc*>(doc)->record(doc->root);   // (records are made on first use)
}

const char* cb_l2_node_kind(const cb_l2_node* node) { return node == nullptr ? "" : ir::kind_name(*node->node).data(); }

cb_l2_category cb_l2_node_category(const cb_l2_node* node) {
    if (node == nullptr) return CB_L2_DECLARATION;
    switch (ir::category(*node->node)) {
        case ir::Category::Declaration: return CB_L2_DECLARATION;
        case ir::Category::Statement: return CB_L2_STATEMENT;
        case ir::Category::Expression: return CB_L2_EXPRESSION;
    }
    return CB_L2_DECLARATION;
}

size_t cb_l2_node_child_count(const cb_l2_node* node) {
    if (node == nullptr) return 0;
    try {
        return l2_children_of(*const_cast<cb_l2_node*>(node)).size();
    } catch (...) {
        return 0;   // (out of memory)
    }
}

const cb_l2_node* cb_l2_node_child(const cb_l2_node* node, size_t index) {
    if (node == nullptr) return nullptr;
    try {
        const std::vector<cb_l2_node*>& c = l2_children_of(*const_cast<cb_l2_node*>(node));
        return index < c.size() ? c[index] : nullptr;
    } catch (...) {
        return nullptr;
    }
}

const char* cb_l2_node_name(const cb_l2_node* node) {
    if (node == nullptr) return "";
    auto& n = *const_cast<cb_l2_node*>(node);
    try {
        if (!n.name) n.name = l2_name_of(*n.node);
    } catch (...) {
        return "";
    }
    return n.name->c_str();
}

const char* cb_l2_node_type(const cb_l2_node* node) {
    if (node == nullptr) return "";
    auto& n = *const_cast<cb_l2_node*>(node);
    try {
        if (!n.type) n.type = n.node->type ? ir::to_text(*n.node->type) : std::string();
    } catch (...) {
        return "";
    }
    return n.type->c_str();
}

uint32_t cb_l2_node_line(const cb_l2_node* node) { return node == nullptr ? 0 : node->node->line; }

}  // extern "C"
