// cb-unity: alone (helpers named for what they do here)
// symbols/knowledge_tables.cpp -- see knowledge_tables.hpp.
#include "symbols/knowledge_tables.hpp"

#include <mutex>
#include <set>

#include "core/error.hpp"
#include "core/parallel.hpp"
#include "core/text.hpp"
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

// One row at a time, so that they are never all held as values.
void tell_rows(const prototypes::PrototypeMap& map, const Store::RowTold& tell) {
    for (const auto& [name, p] : map) tell(name, row_of(p));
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
    Win32Kinds(Store& store, std::string scope) : store_(store), scope_(std::move(scope)) {}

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
    std::string code_key(std::string_view stem, std::string_view name) const { return "2:" + scope_ + std::string(stem) + "." + std::string(name); }
    static void record(std::string_view platform_name, std::string_view kind, std::string_view key) {
        knowledge::record(platform_name, kind, key);
    }
    Store& store_;
    std::string scope_;   // "" or the product's prefix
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


// The Windows SDK's declarations, for 64-bit modules, kept apart: read only when the SDK changes, and never with the period headers.
void make_win64(Store& store, const prototypes::HeaderFolders& folders) {
    store.ensure_told({"win64", "prototype"}, prototypes::stamp64(folders),
                      [&](const Store::RowTold& tell) { tell_rows(prototypes::read_headers64(folders), tell); }, "the Windows SDK", Origin::Derived);
}

// The base's declarations, a name at a time. The 64-bit ones are the most by far and are made when the first is asked for: a 16- or 32-bit module
// needs none of them.
class KeptPrototypes : public prototypes::PrototypeSource {
public:
    KeptPrototypes(Store& store, prototypes::HeaderFolders folders) : store_(store), folders_(std::move(folders)) {}
    std::optional<prototypes::Prototype> find(const std::string& name, prototypes::Bits bits) const override {
        if (bits == prototypes::Bits::W64 && !has_win64()) return std::nullopt;
        const std::optional<Value> row = store_.get(bits == prototypes::Bits::W16 ? "win16" : bits == prototypes::Bits::W64 ? "win64" : "win32", "prototype", name);
        return row ? std::optional(prototype_of(*row)) : std::nullopt;
    }
    std::optional<std::string> spelling(const std::string& capitals) const override {
        const std::optional<Value> name = store_.get("windows", "prototype.spelling", capitals);
        const std::string* text = name ? name->text() : nullptr;
        return text != nullptr ? std::optional(*text) : std::nullopt;
    }
    prototypes::Headers all() const override {
        return {map_of(store_.table("win32", "prototype")), map_of(store_.table("win16", "prototype")),
                has_win64() ? map_of(store_.table("win64", "prototype")) : prototypes::PrototypeMap()};
    }

private:
    bool has_win64() const {
        if (folders_.w64.empty()) return false;
        std::call_once(win64_made_, [&] { make_win64(store_, folders_); });
        return true;
    }

    Store& store_;
    prototypes::HeaderFolders folders_;
    mutable std::once_flag win64_made_;
};

// {NAME: as the headers write it}: the 16-bit headers' before the 32-bit ones'.
Rows spellings(const prototypes::Headers& headers) {
    Rows out;
    for (const prototypes::PrototypeMap* map : {&headers.w32, &headers.w16})
        for (const auto& [name, p] : *map) out.insert_or_assign(text::upper(name), Value(name));
    return out;
}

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
        store.ensure_told({"win32", "prototype"}, stamp, [&](const Store::RowTold& tell) { tell_rows(headers().w32, tell); }, "the headers", Origin::Derived);
        store.ensure_told({"win16", "prototype"}, stamp, [&](const Store::RowTold& tell) { tell_rows(headers().w16, tell); }, "the headers", Origin::Derived);
        store.ensure_made({"windows", "prototype.spelling"}, stamp, [&] { return spellings(headers()); }, "the headers", Origin::Derived);
        read.reset();
        // (rows of an SDK that has changed are made again now: what was made from them is judged by them before anything asks for one)
        if (!folders.w64.empty() && store.stamp_of("win64", "prototype")) make_win64(store, folders);
        return std::make_shared<prototypes::PrototypeTable>(std::make_unique<const KeptPrototypes>(store, folders));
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

namespace {

void each_signature(knowledge::Knowledge& kb, std::string_view platform_name, const std::function<void(const runtime_library::SignatureRow&)>& take) {
    kb.each(platform_name, "signature", [&](std::string_view key, const Value& row) {
        const Value::List* f = row.list();
        if (f == nullptr || f->size() != 6) throw FormatError("knowledge signature", 0, std::format("row {} is not six fields", key));
        const std::optional<std::int64_t> size = (*f)[1].integer();
        take({text_cell(row, 0), size && *size > 0 ? static_cast<std::size_t>(*size) : 0, text_cell(row, 2), text_cell(row, 3), text_cell(row, 4), text_cell(row, 5)});
    });
}

}  // namespace

std::vector<runtime_library::SignatureRow> signatures(knowledge::Knowledge& kb, std::string_view platform_name) {
    std::vector<runtime_library::SignatureRow> out;
    each_signature(kb, platform_name, [&](const runtime_library::SignatureRow& row) { out.push_back(row); });
    return out;
}

namespace {
std::shared_ptr<const runtime_library::SignatureTable> table_of(knowledge::Knowledge& kb, std::string_view platform_name, bool keep) {
    const std::string p = knowledge::platform(platform_name);
    return std::static_pointer_cast<const runtime_library::SignatureTable>(kb.cached("symbols:signatures:" + p, [&]() -> std::shared_ptr<void> {
        return std::make_shared<runtime_library::SignatureTable>(
            runtime_library::SignatureTable::from([&](const auto& take) { each_signature(kb, p, take); }));
    }, keep));
}
}  // namespace

const runtime_library::SignatureTable& signature_table(knowledge::Knowledge& kb, std::string_view platform_name) {
    return *table_of(kb, platform_name, true);   // (the base keeps it)
}

std::shared_ptr<const runtime_library::SignatureTable> signature_table_for_one(knowledge::Knowledge& kb, std::string_view platform_name) {
    return table_of(kb, platform_name, !parallel::little_memory());
}

std::optional<runtime_library::Identified> signature_match(knowledge::Knowledge& kb, std::string_view platform_name, ByteView code) {
    return signature_table(kb, platform_name).match(code);
}

// ---- what the argument-size readers remember --------------------------------------------------------------------------------

std::unique_ptr<api_arguments::Win32Memory> win32_memory(knowledge::Knowledge& kb, std::string_view scope) {
    return std::make_unique<Win32Kinds>(kb.store(), std::string(scope));
}

std::unique_ptr<api_arguments::Win16Memory> win16_memory(knowledge::Knowledge& kb, std::string_view scope) {
    return std::make_unique<Win16Kinds>(kb.store(), std::string(scope));
}

}  // namespace cb::symbols
