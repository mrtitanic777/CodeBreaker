// cb-unity: alone (helpers named for what they do here)
#include "knowledge/package.hpp"

#include <array>
#include <functional>
#include <map>
#include <mutex>
#include <set>

#include "base/config.hpp"
#include "core/error.hpp"
#include "core/ascii.hpp"
#include "core/fs.hpp"
#include "knowledge/reads.hpp"
#include "knowledge/sources.hpp"

namespace cb::knowledge {

// ---- platforms ----------------------------------------------------------------------------------------------------------

std::span<const PlatformInfo> known_platforms() {
    static constexpr std::array<PlatformInfo, 7> kAll = {{{"win16", "16-bit Windows"},
                                                          {"win32", "32-bit Windows"},
                                                          {"windows", "16- and 32-bit Windows"},
                                                          {"vxd", "ring-0 drivers"},
                                                          {"dos", "DOS"},
                                                          {"pc", "PC hardware and BIOS"},
                                                          {"xbox360", "Xbox 360"}}};
    return kAll;
}

std::string platform(std::string_view name) {
    // the lanes' names for a platform
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kAliases = {{{"ne", "win16"},
                                                                                              {"pe", "win32"},
                                                                                              {"le", "vxd"},
                                                                                              {"mz", "dos"},
                                                                                              {"powerpc", "xbox360"},
                                                                                              {"16", "win16"},
                                                                                              {"32", "win32"},
                                                                                              {"64", "win64"}}};
    for (const auto& [alias, base_name] : kAliases)
        if (alias == name) return std::string(base_name);
    return std::string(name);
}

std::string platform(int bits) {
    if (bits == 16) return "win16";
    if (bits == 32) return "win32";
    if (bits == 64) return "win64";
    return std::to_string(bits);
}

std::string bare_name(std::string_view name) {
    // \w+[.!](\w+)
    const auto is_word = cb::text::is_word;
    const std::size_t at = name.find_first_of(".!");
    if (at == 0 || at == std::string_view::npos || at + 1 >= name.size()) return std::string(name);
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (i == at) continue;
        if (!is_word(name[i])) return std::string(name);
    }
    return std::string(name.substr(at + 1));
}

// ---- the object -------------------------------------------------------------------------------------------------------------

struct Knowledge::Impl {
    explicit Impl(HeaderFolders h) : folders(std::move(h)) {}

    HeaderFolders folders;
    std::mutex mutex;
    std::map<std::string, std::shared_ptr<void>, std::less<>> made;   // what the layers above keep by name (cached)
    std::set<std::string> authored_loaded;                    // "platform:kind" of the authored kinds this object has made sure are in the store
};

Knowledge::Knowledge(Store& store, HeaderFolders headers) : store_(store), impl_(std::make_unique<Impl>(std::move(headers))) {
    // What is made of the headers is kept by the folders it is made of: the Windows 95 rebuild reads Microsoft's of that time too, and
    // it and another program each replaced the other's declarations, also while that one was at work.
    const auto paths = [](const std::vector<std::filesystem::path>& folders) {
        std::string all;
        for (const auto& f : folders) all += fs::to_text(f) + "\n";
        return all;
    };
    const HeaderFolders& h = impl_->folders;
    const std::string windows = paths({h.declarations}) + "|" + paths(h.w16) + "|" + paths(h.w32);
    store_.keep_apart({"win32", "prototype"}, windows);
    store_.keep_apart({"win16", "prototype"}, windows);
    store_.keep_apart({"windows", "prototype.spelling"}, windows);
    store_.keep_apart({"win64", "prototype"}, paths(h.w64));
}

Knowledge::~Knowledge() = default;

const HeaderFolders& Knowledge::header_folders() const { return impl_->folders; }

std::shared_ptr<void> Knowledge::cached(std::string_view key, const std::function<std::shared_ptr<void>()>& make, bool keep) {
    const std::lock_guard lock(impl_->mutex);
    auto it = impl_->made.find(key);
    if (it == impl_->made.end() && !keep) return make();
    if (it == impl_->made.end()) it = impl_->made.emplace(std::string(key), make()).first;
    return it->second;
}

std::optional<Value> Knowledge::known(std::string_view platform_name, std::string_view kind, std::string_view key) {
    const std::string p = platform(platform_name);
    record(p, kind, key);
    // A kind that is authored has its rows in the store only once its file has been read: a store that has not been asked for the whole kind
    // (`table`) holds none of them, and a lookup would find nothing.
    bool first = false;
    {
        const std::lock_guard lock(impl_->mutex);
        first = impl_->authored_loaded.insert(p + ":" + std::string(kind)).second;
    }
    if (first) store_.ensure_authored({p, std::string(kind)});   // (its rows are not read: one is wanted)
    return store_.get(p, kind, key);
}

void Knowledge::learn(std::string_view platform_name, std::string_view kind, std::string_view key, const Value& value,
                      std::string_view source) {
    store_.put(platform(platform_name), kind, key, value, source, Origin::Learned);
}

Rows Knowledge::table(std::string_view platform_name, std::string_view kind) {
    const std::string p = platform(platform_name);
    record_kind(p, kind);
    return store_.authored_table({p, std::string(kind)});
}

void Knowledge::each(std::string_view platform_name, std::string_view kind, const Store::RowTold& tell) {
    const std::string p = platform(platform_name);
    record_kind(p, kind);
    store_.each_authored({p, std::string(kind)}, tell);
}

std::optional<Value> Knowledge::entry(std::string_view platform_name, std::string_view domain, std::string_view id) {
    return known(platform_name, domain, id);
}

Rows Knowledge::entries(std::string_view platform_name, std::string_view domain) { return table(platform_name, domain); }

std::vector<HardwareRegister> Knowledge::hardware_registers(std::string_view platform_name, std::string_view table_name) {
    const auto text = [](const Value& v, std::string_view key) -> std::string {
        const Value* field = v.get(key);
        const std::string* t = field != nullptr ? field->text() : nullptr;
        return t != nullptr ? *t : std::string();
    };
    std::vector<HardwareRegister> out;
    for (const auto& [id, entry] : entries(platform_name, "registers")) {
        if (text(entry, "kind") != "register") continue;
        HardwareRegister r;
        r.table = text(entry, "table");
        if (!table_name.empty() && r.table != table_name) continue;
        const std::optional<std::uint64_t> address = hex_value(text(entry, "address"));
        if (!address) continue;
        r.address = static_cast<std::uint32_t>(*address);
        r.name = text(entry, "name");
        if (r.name.empty()) r.name = id;
        r.space = text(entry, "space");
        if (r.space.empty()) r.space = "cpu";
        if (const Value* w = entry.get("width"); w != nullptr && w->integer()) r.width = static_cast<int>(*w->integer());
        if (const Value* n = entry.get("names"); n != nullptr && n->map() != nullptr)
            for (const auto& [dialect, spelling] : *n->map())
                if (spelling.text() != nullptr) r.names[dialect] = *spelling.text();
        out.push_back(std::move(r));
    }
    return out;
}

std::map<std::uint32_t, std::string> Knowledge::hardware_names(std::string_view platform_name, std::string_view table_name, std::string_view dialect) {
    std::map<std::uint32_t, std::string> out;
    for (const HardwareRegister& r : hardware_registers(platform_name, table_name)) {
        const auto spelling = r.names.find(std::string(dialect));
        out.try_emplace(r.address, spelling != r.names.end() ? spelling->second : r.name);
    }
    return out;
}

std::vector<HardwareRegion> Knowledge::hardware_regions(std::string_view platform_name, std::string_view table_name) {
    const auto text = [](const Value& v, std::string_view key) -> std::string {
        const Value* field = v.get(key);
        const std::string* t = field != nullptr ? field->text() : nullptr;
        return t != nullptr ? *t : std::string();
    };
    std::vector<HardwareRegion> out;
    for (const auto& [id, entry] : entries(platform_name, "registers")) {
        if (text(entry, "kind") != "region") continue;
        HardwareRegion r;
        r.table = text(entry, "table");
        if (!table_name.empty() && r.table != table_name) continue;
        const std::optional<std::uint64_t> address = hex_value(text(entry, "address"));
        const std::optional<std::uint64_t> size = hex_value(text(entry, "size"));
        if (!address || !size) continue;
        r.address = static_cast<std::uint32_t>(*address);
        r.size = static_cast<std::uint32_t>(*size);
        r.name = text(entry, "name");
        if (r.name.empty()) r.name = id;
        r.space = text(entry, "space");
        if (r.space.empty()) r.space = "cpu";
        out.push_back(std::move(r));
    }
    return out;
}

std::optional<std::string> Knowledge::export_name(std::string_view platform_name, std::string_view module, std::uint32_t ordinal) {
    const std::optional<Value> found = entry(platform_name, "ordinals", std::string(module) + "#" + std::to_string(ordinal));
    if (!found) return std::nullopt;
    const Value* name = found->get("name");
    if (name == nullptr || name->text() == nullptr) return std::nullopt;
    return *name->text();
}

std::map<std::string, std::string> Knowledge::export_names(std::string_view platform_name, std::string_view module) {
    std::map<std::string, std::string> out;
    for (const auto& [id, found] : entries(platform_name, "ordinals")) {
        const Value* m = found.get("module");
        const Value* number = found.get("ordinal");
        const Value* name = found.get("name");
        if (m == nullptr || m->text() == nullptr || *m->text() != module || number == nullptr || !number->integer() || name == nullptr || name->text() == nullptr) continue;
        out.emplace(std::to_string(*number->integer()), *name->text());
    }
    return out;
}

std::map<std::uint32_t, std::string> Knowledge::table_names(std::string_view platform_name, std::string_view table_name, std::string_view dialect) {
    const auto text = [](const Value& v, std::string_view key) -> std::string {
        const Value* field = v.get(key);
        const std::string* t = field != nullptr ? field->text() : nullptr;
        return t != nullptr ? *t : std::string();
    };
    std::map<std::uint32_t, std::string> out;
    for (const auto& [id, entry] : entries(platform_name, "registers")) {
        if (text(entry, "table") != table_name) continue;
        std::string place = text(entry, "address");
        if (place.empty())
            if (const Value* select = entry.get("select"); select != nullptr && select->map() != nullptr && !select->map()->empty())
                if (const std::string* first = select->map()->begin()->second.text()) place = *first;
        const std::optional<std::uint64_t> at = hex_value(place);
        if (!at) continue;
        std::string name = text(entry, "name");
        if (name.empty()) name = id;
        if (const Value* n = entry.get("names"); n != nullptr && n->map() != nullptr)
            if (const Value* spelling = n->get(dialect); spelling != nullptr && spelling->text() != nullptr) name = *spelling->text();
        out.try_emplace(static_cast<std::uint32_t>(*at), std::move(name));
    }
    return out;
}

std::vector<std::string> Knowledge::domains(std::string_view platform_name) {
    const std::string p = platform(platform_name);
    std::vector<std::string> out;
    for (const AuthoredKind& k : store_.sources().kinds())
        if (k.layout == Layout::Described && k.id.platform == p) out.push_back(k.id.kind);
    return out;
}

ValidationReport Knowledge::validate() {
    const std::filesystem::path& root = store_.sources().folders().described;
    return root.empty() ? ValidationReport{} : validate_descriptions(root);
}

Knowledge& standard() {
    struct Own {
        DataFolders folders = DataFolders::under(config::find_checkout());
        Store store{Store::default_path(folders), folders};
        Knowledge knowledge{store};
    };
    static Own own;
    return own.knowledge;
}

std::optional<Value> Knowledge::api_model(std::string_view platform_name, std::string_view api_name) {
    const std::string p = platform(platform_name);
    record(p, "api_model", api_name);
    const Rows models = store_.authored_table({p, "api_model"});
    const Value* model = models.find(std::string(api_name));
    const Value::Map* fields = model != nullptr ? model->map() : nullptr;
    if (fields == nullptr || fields->empty()) return std::nullopt;
    Value::Map out;
    for (const auto& [key, value] : *fields)
        if (!key.starts_with("_")) out.insert_or_assign(key, value);
    return Value(std::move(out));
}

std::optional<BodyName> Knowledge::name(std::string_view body_digest) {
    record("bodies", "name", body_digest);
    return store_.name(body_digest);
}

void Knowledge::name_body(std::string_view body_digest, std::string_view name_text, std::string_view source) {
    store_.name_body(body_digest, name_text, source);
}

}  // namespace cb::knowledge
