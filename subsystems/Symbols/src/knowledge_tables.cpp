// cb-unity: alone (helpers named for what they do here)
// symbols/knowledge_tables.cpp -- see knowledge_tables.hpp.
#include "symbols/knowledge_tables.hpp"

#include <mutex>
#include <set>
#include <utility>
#include <vector>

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

Value row_of(prototypes::Prototype p) {
    Value::List parameters;
    parameters.reserve(p.parameters.size());
    for (prototypes::Parameter& a : p.parameters) parameters.push_back(Value(Value::List{Value(std::move(a.type)), Value(std::move(a.name))}));
    Value::Map m;
    m.insert_or_assign("returns", Value(std::move(p.returns)));
    m.insert_or_assign("convention", Value(std::move(p.convention)));
    m.insert_or_assign("marker", Value(std::move(p.marker)));
    m.insert_or_assign("parameters", Value(std::move(parameters)));
    m.insert_or_assign("header", Value(std::move(p.header)));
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

void tell_rows(prototypes::PrototypeMap map, const Store::RowTold& tell) {
    for (auto& [name, p] : map) tell(name, row_of(std::exchange(p, {})));   // (each let go when its row is told)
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
        const std::optional<std::uint32_t> bytes = v ? bytes_of(*v) : std::nullopt;
        if (bytes) return api_arguments::Known{bytes};
        // (an "unknown" in the base is not an answer, as for 32 bits: one kept by a run that had no module to read left every later run without the size)
        if (std::lock_guard hold(lock_); undecided_.contains(scoped)) return api_arguments::Known{};
        return std::nullopt;
    }
    // (the sizes alone: which ones were looked for in vain differs from run to run, and a cache is keyed by this)
    std::map<std::string, std::optional<std::uint32_t>> table() override {
        std::map<std::string, std::optional<std::uint32_t>> out;
        for (const auto& [key, value] : store_.table("win16", "argument_bytes"))
            if (const std::optional<std::uint32_t> bytes = bytes_of(value); bytes && key.starts_with(scope_)) out[key.substr(scope_.size())] = bytes;
        return out;
    }
    void remember(std::string_view key, std::optional<std::uint32_t> bytes, std::string_view source) override {
        const std::string scoped = scope_ + std::string(key);
        if (!bytes) {
            std::lock_guard hold(lock_);
            undecided_.insert(scoped);
            return;
        }
        store_.put("win16", "argument_bytes", scoped, value_of(bytes), source, Origin::Learned);
        knowledge::record("win16", "argument_bytes", scoped);
    }

private:
    Store& store_;
    std::string scope_;   // "" or the product's prefix
    std::mutex lock_;
    std::set<std::string> undecided_;   // looked for in this run, and not found
};

const knowledge::KindId kPrototypes64{"win64", "prototype"};

// The base's declarations, a name at a time. The Windows SDK's, for 64-bit modules, are more than all the others: they are made when the first
// one is asked for.
class KeptPrototypes : public prototypes::PrototypeSource {
public:
    KeptPrototypes(Store& store, prototypes::HeaderFolders folders) : store_(store), folders_(std::move(folders)) {
        // (rows made from an SDK that has changed since are made again now: what is already written is compared with them before anything asks)
        const std::optional<std::string> made = folders_.w64.empty() ? std::nullopt : store_.stamp_of(kPrototypes64.platform, kPrototypes64.kind);
        if (made && *made != prototypes::stamp64(folders_)) (void)has64();
    }
    std::optional<prototypes::Prototype> find(const std::string& name, prototypes::Bits bits) const override {
        if (bits == prototypes::Bits::W64 && !has64()) return std::nullopt;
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
                has64() ? map_of(store_.table("win64", "prototype")) : prototypes::PrototypeMap()};
    }

private:
    bool has64() const {
        if (folders_.w64.empty()) return false;
        std::call_once(made64_, [&] {
            store_.ensure_told(kPrototypes64, prototypes::stamp64(folders_), [&](const Store::RowTold& tell) { tell_rows(prototypes::read_headers64(folders_), tell); },
                               "the Windows SDK", Origin::Derived);
        });
        return true;
    }

    Store& store_;
    prototypes::HeaderFolders folders_;
    mutable std::once_flag made64_;
};

std::vector<std::string> names_in(const prototypes::PrototypeMap& map) {
    std::vector<std::string> out;
    out.reserve(map.size());
    for (const auto& [name, p] : map) out.push_back(name);
    return out;
}

}  // namespace

// ---- prototypes -------------------------------------------------------------------------------------------------------------

const prototypes::PrototypeTable& prototypes_of(knowledge::Knowledge& kb) {
    const std::shared_ptr<void> made = kb.cached("symbols:prototypes", [&kb]() -> std::shared_ptr<void> {
        const prototypes::HeaderFolders& folders = kb.header_folders();
        Store& store = kb.store();
        const std::string stamp = prototypes::stamp(folders);
        // The headers are read only when the base has none made from these folders, one width after the other: together they would take
        // more memory than all of a small module's decompiling. Their names are kept for the spellings.
        std::optional<std::vector<std::string>> names32, names16;
        const auto make = [&](std::string platform, prototypes::Bits bits, std::optional<std::vector<std::string>>& names) {
            store.ensure_told({std::move(platform), "prototype"}, stamp, [&](const Store::RowTold& tell) {
                prototypes::PrototypeMap read = prototypes::read_headers(folders, bits);
                names = names_in(read);
                tell_rows(std::move(read), tell);
            }, "the headers", Origin::Derived);
        };
        make("win32", prototypes::Bits::W32, names32);
        make("win16", prototypes::Bits::W16, names16);
        // {NAME: as the headers write it}: the 16-bit headers' before the 32-bit ones'.
        store.ensure_made({"windows", "prototype.spelling"}, stamp, [&] {
            if (!names32) names32 = names_in(prototypes::read_headers(folders, prototypes::Bits::W32));
            if (!names16) names16 = names_in(prototypes::read_headers(folders, prototypes::Bits::W16));
            Rows out;
            for (const std::vector<std::string>* names : {&*names32, &*names16})
                for (const std::string& name : *names) out.insert_or_assign(text::upper(name), Value(name));
            return out;
        }, "the headers", Origin::Derived);
        // (the Windows SDK's declarations, for 64-bit modules, are kept apart and never read with the period headers)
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
