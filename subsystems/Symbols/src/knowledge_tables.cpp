// cb-unity: alone (helpers named for what they do here)
// symbols/knowledge_tables.cpp -- see knowledge_tables.hpp.
#include "symbols/knowledge_tables.hpp"

#include <mutex>
#include <set>

#include "core/error.hpp"
#include "knowledge/reads.hpp"

namespace cb::symbols {

using knowledge::Origin;
using knowledge::Rows;
using knowledge::Store;
using knowledge::Value;

// ---- the prototypes as rows of the base ---------------------------------------------------------------------------------

namespace {

Value row_of(const prototypes::Prototype& p) {
    Value::List parameters;
    for (const prototypes::Parameter& a : p.parameters) parameters.push_back(Value(Value::List{Value(a.type), Value(a.name)}));
    Value::Map m;
    m.insert_or_assign("returns", Value(p.returns));
    m.insert_or_assign("convention", Value(p.convention));
    m.insert_or_assign("marker", Value(p.marker));
    m.insert_or_assign("parameters", Value(std::move(parameters)));
    m.insert_or_assign("header", Value(p.header));
    return Value(std::move(m));
}

std::string text_field(const Value& row, std::string_view key) {
    const Value* v = row.get(key);
    const std::string* s = v != nullptr ? v->text() : nullptr;
    return s != nullptr ? *s : std::string();
}

prototypes::Prototype prototype_of(const Value& row) {
    prototypes::Prototype p;
    p.returns = text_field(row, "returns");
    p.convention = text_field(row, "convention");
    p.marker = text_field(row, "marker");
    p.header = text_field(row, "header");
    const Value* parameters = row.get("parameters");
    const Value::List* list = parameters != nullptr ? parameters->list() : nullptr;
    if (list != nullptr) {
        for (const Value& a : *list) {
            const Value::List* pair = a.list();
            if (pair == nullptr || pair->size() != 2) continue;
            const std::string* type = (*pair)[0].text();
            const std::string* name = (*pair)[1].text();
            p.parameters.push_back({type != nullptr ? *type : std::string(), name != nullptr ? *name : std::string()});
        }
    }
    return p;
}

prototypes::PrototypeMap map_of(const Rows& rows) {
    prototypes::PrototypeMap out;
    out.reserve(rows.size());
    for (const auto& [name, row] : rows) out.insert_or_assign(name, prototype_of(row));
    return out;
}

Rows rows_of(const prototypes::PrototypeMap& map) {
    Rows out;
    out.reserve(map.size());
    for (const auto& [name, p] : map) out.insert_or_assign(name, row_of(p));
    return out;
}

std::string text_cell(const Value& list, std::size_t at) {
    const Value::List* items = list.list();
    const std::string* s = items != nullptr && at < items->size() ? (*items)[at].text() : nullptr;
    return s != nullptr ? *s : std::string();
}

std::optional<std::uint32_t> bytes_of(const Value& v) {
    const std::optional<std::int64_t> n = v.integer();
    if (!n || *n < 0) return std::nullopt;
    return static_cast<std::uint32_t>(*n);
}

Value value_of(std::optional<std::uint32_t> bytes) { return bytes ? Value(static_cast<std::int64_t>(*bytes)) : Value(); }

// ---- the memories the argument-size readers take ----------------------------------------------------------------------------

class Win32Kinds : public api_arguments::Win32Memory {
public:
    explicit Win32Kinds(Store& store) : store_(store) {}

    std::optional<std::uint32_t> header_bytes(std::string_view name) override {
        record("win32", "argument_bytes.header", name);
        const std::optional<Value> v = store_.authored_value({"win32", "argument_bytes.header"}, name);   // (asked for every import)
        return v ? bytes_of(*v) : std::nullopt;
    }
    std::optional<api_arguments::Known> scanned(std::string_view stem, std::string_view name) override {
        const std::string key = code_key(stem, name);
        record("win32", "argument_bytes.code", key);
        const std::optional<Value> v = store_.get("win32", "argument_bytes.code", key);
        const std::optional<std::uint32_t> bytes = v ? bytes_of(*v) : std::nullopt;
        if (bytes) return api_arguments::Known{bytes};
        // (an "unknown" in the base is not an answer: older builds kept one when the module could not be read that once, and KERNEL32's
        // calls then lost their arguments in every later run)
        if (std::lock_guard hold(lock_); undecided_.contains(key)) return api_arguments::Known{};
        return std::nullopt;
    }
    // A size is kept in the base; that none was found is kept for this run alone.
    void remember(std::string_view stem, std::string_view name, std::optional<std::uint32_t> bytes) override {
        const std::string key = code_key(stem, name);
        if (!bytes) {
            std::lock_guard hold(lock_);
            undecided_.insert(key);
            return;
        }
        store_.put("win32", "argument_bytes.code", key, value_of(bytes), "the exporting module's code", Origin::Learned);
        record("win32", "argument_bytes.code", key);
    }

private:
    // (by way of reading the code, as the 16-bit table's: "2" knows the kernel's gate for driver calls, KERNEL32.#1 to #9, read before as taking one word)
    static std::string code_key(std::string_view stem, std::string_view name) { return "2:" + std::string(stem) + "." + std::string(name); }
    static void record(std::string_view platform_name, std::string_view kind, std::string_view key) {
        knowledge::record(platform_name, kind, key);
    }
    Store& store_;
    std::mutex lock_;
    std::set<std::string> undecided_;   // looked for in this run, and not found
};

class Win16Kinds : public api_arguments::Win16Memory {
public:
    Win16Kinds(Store& store, std::string scope) : store_(store), scope_(std::move(scope)) {}

    std::optional<api_arguments::Known> remembered(std::string_view key) override {
        const std::string scoped = scope_ + std::string(key);
        knowledge::record("win16", "argument_bytes", scoped);
        const std::optional<Value> v = store_.get("win16", "argument_bytes", scoped);
        if (!v) return std::nullopt;
        return api_arguments::Known{bytes_of(*v)};
    }
    std::map<std::string, std::optional<std::uint32_t>> table() override {
        std::map<std::string, std::optional<std::uint32_t>> out;
        for (const auto& [key, value] : store_.table("win16", "argument_bytes"))
            if (key.starts_with(scope_)) out[key.substr(scope_.size())] = bytes_of(value);
        return out;
    }
    void remember(std::string_view key, std::optional<std::uint32_t> bytes, std::string_view source) override {
        const std::string scoped = scope_ + std::string(key);
        store_.put("win16", "argument_bytes", scoped, value_of(bytes), source, Origin::Learned);
        knowledge::record("win16", "argument_bytes", scoped);
    }

private:
    Store& store_;
    std::string scope_;   // "" or the product's prefix
};


}  // namespace

// ---- prototypes -------------------------------------------------------------------------------------------------------------

const prototypes::PrototypeTable& prototypes_of(knowledge::Knowledge& kb) {
    const std::shared_ptr<void> made = kb.cached("symbols:prototypes", [&kb]() -> std::shared_ptr<void> {
        const prototypes::HeaderFolders& folders = kb.header_folders();
        Store& store = kb.store();
        const std::string stamp = prototypes::stamp(folders);
        // the headers are read once, whichever width asks first, and only when the base has none made from these folders
        std::optional<prototypes::Headers> read;
        const auto headers = [&]() -> const prototypes::Headers& {
            if (!read) read = prototypes::read_headers(folders);
            return *read;
        };
        const Rows w32 = store.ensure({"win32", "prototype"}, stamp, [&] { return rows_of(headers().w32); }, "the headers", Origin::Derived);
        const Rows w16 = store.ensure({"win16", "prototype"}, stamp, [&] { return rows_of(headers().w16); }, "the headers", Origin::Derived);
        // (the Windows SDK's declarations, for 64-bit modules, kept apart: read only when the SDK changes, and never with the period headers)
        const Rows w64 = folders.w64.empty() ? Rows{}
                                             : store.ensure({"win64", "prototype"}, prototypes::stamp64(folders),
                                                            [&] { return rows_of(prototypes::read_headers64(folders)); }, "the Windows SDK", Origin::Derived);
        return std::make_shared<prototypes::PrototypeTable>(prototypes::Headers{map_of(w32), map_of(w16), map_of(w64)});
    });
    return *static_cast<const prototypes::PrototypeTable*>(made.get());
}

const prototypes::Prototype* prototype(knowledge::Knowledge& kb, std::string_view platform_name, std::string_view name) {
    const std::string p = knowledge::platform(platform_name);
    return prototypes_of(kb).of(knowledge::bare_name(name), p == "win16" ? prototypes::Bits::W16 : p == "win64" ? prototypes::Bits::W64 : prototypes::Bits::W32);
}

std::optional<std::string> declaration(knowledge::Knowledge& kb, std::string_view platform_name, std::string_view name) {
    const bool sixteen = knowledge::platform(platform_name) == "win16";
    return prototypes_of(kb).declaration(knowledge::bare_name(name), sixteen ? prototypes::Bits::W16 : prototypes::Bits::W32);
}

std::string spelling(knowledge::Knowledge& kb, std::string_view name) { return prototypes_of(kb).spelling(name); }

// ---- signatures -------------------------------------------------------------------------------------------------------------

std::vector<runtime_library::SignatureRow> signatures(knowledge::Knowledge& kb, std::string_view platform_name) {
    std::vector<runtime_library::SignatureRow> out;
    for (const auto& [key, row] : kb.table(platform_name, "signature")) {
        const Value::List* f = row.list();
        if (f == nullptr || f->size() != 6) throw FormatError("knowledge signature", 0, "row " + key + " is not six fields");
        const std::optional<std::int64_t> size = (*f)[1].integer();
        out.push_back({text_cell(row, 0), size && *size > 0 ? static_cast<std::size_t>(*size) : 0, text_cell(row, 2),
                       text_cell(row, 3), text_cell(row, 4), text_cell(row, 5)});
    }
    return out;
}

std::optional<runtime_library::Identified> signature_match(knowledge::Knowledge& kb, std::string_view platform_name, ByteView code) {
    const std::string p = knowledge::platform(platform_name);
    const std::shared_ptr<void> made = kb.cached("symbols:signatures:" + p, [&]() -> std::shared_ptr<void> {
        return std::make_shared<runtime_library::SignatureTable>(runtime_library::SignatureTable::from_rows(signatures(kb, p)));
    });
    return static_cast<const runtime_library::SignatureTable*>(made.get())->match(code);
}

// ---- what the argument-size readers remember --------------------------------------------------------------------------------

std::unique_ptr<api_arguments::Win32Memory> win32_memory(knowledge::Knowledge& kb) { return std::make_unique<Win32Kinds>(kb.store()); }

std::unique_ptr<api_arguments::Win16Memory> win16_memory(knowledge::Knowledge& kb, std::string_view scope) {
    return std::make_unique<Win16Kinds>(kb.store(), std::string(scope));
}

}  // namespace cb::symbols
