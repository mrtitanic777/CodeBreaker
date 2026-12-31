// cb-unity: alone (helpers named for what they do here)
#include "knowledge/store.hpp"
#include "knowledge/package.hpp"

#include <algorithm>
#include <exception>
#include <format>
#include <fstream>
#include <map>
#include <shared_mutex>

#include <nlohmann/json.hpp>

#include "CbKnowledge.h"
#include "base/kernel.hpp"
#include "core/error.hpp"
#include "core/crypto.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/text.hpp"

namespace cb::knowledge {

namespace {

constexpr std::string_view kBodiesPlatform = "bodies";

// The kernel's functions for a knowledge base. Without the kernel there is none: ToolError.
struct Calls {
    decltype(&CmOpenBase) open;
    decltype(&CmReadValue) read;
    decltype(&CmEnumerateValues) values;
    decltype(&CmWriteValues) write;
    decltype(&CmReplaceKind) replace;
    decltype(&CmQueryStamp) stamp;
    decltype(&CmSetStamp) set_stamp;
    decltype(&CmQueryDigest) digest;
    decltype(&CmEnumerateKinds) kinds;
    decltype(&CmQueryMark) mark;
    decltype(&CmSetMark) set_mark;
    decltype(&CmRegisterModule) add_module;
    decltype(&CmSetBodies) set_bodies;
    decltype(&CmEnumerateBodies) bodies;
    decltype(&CmNameBodies) name_bodies;
    decltype(&CmQueryBodyName) body_name;
    decltype(&CmEnumerateBodyNames) body_names;
    decltype(&CmQueryBodyCounts) body_counts;
    decltype(&ObCloseHandle) close;
};

const Calls& calls() {
    static const Calls found = [] {
        const DynLib* core = base::kernel::core();
        if (core == nullptr) throw ToolError("Core", 0, "", "the kernel is not beside this program, so there is no knowledge base");
        Calls c{};
        c.open = core->function<decltype(&CmOpenBase)>("CmOpenBase");
        c.read = core->function<decltype(&CmReadValue)>("CmReadValue");
        c.values = core->function<decltype(&CmEnumerateValues)>("CmEnumerateValues");
        c.write = core->function<decltype(&CmWriteValues)>("CmWriteValues");
        c.replace = core->function<decltype(&CmReplaceKind)>("CmReplaceKind");
        c.stamp = core->function<decltype(&CmQueryStamp)>("CmQueryStamp");
        c.set_stamp = core->function<decltype(&CmSetStamp)>("CmSetStamp");
        c.digest = core->function<decltype(&CmQueryDigest)>("CmQueryDigest");
        c.kinds = core->function<decltype(&CmEnumerateKinds)>("CmEnumerateKinds");
        c.mark = core->function<decltype(&CmQueryMark)>("CmQueryMark");
        c.set_mark = core->function<decltype(&CmSetMark)>("CmSetMark");
        c.add_module = core->function<decltype(&CmRegisterModule)>("CmRegisterModule");
        c.set_bodies = core->function<decltype(&CmSetBodies)>("CmSetBodies");
        c.bodies = core->function<decltype(&CmEnumerateBodies)>("CmEnumerateBodies");
        c.name_bodies = core->function<decltype(&CmNameBodies)>("CmNameBodies");
        c.body_name = core->function<decltype(&CmQueryBodyName)>("CmQueryBodyName");
        c.body_names = core->function<decltype(&CmEnumerateBodyNames)>("CmEnumerateBodyNames");
        c.body_counts = core->function<decltype(&CmQueryBodyCounts)>("CmQueryBodyCounts");
        c.close = core->function<decltype(&ObCloseHandle)>("ObCloseHandle");
        return c;
    }();
    return found;
}

// A piece as the kernel told it, kept after the call.
struct Told {
    std::string platform, kind, key, digest, source, origin;
    std::optional<Bytes> value;
    double made = 0;

    Value decoded() const {
        if (!value) throw FormatError("knowledge store", 0, "a piece has no value");
        return Value::decode(*value);
    }
};

void CB_CALL keep_told(void* context, const CbKnowledgeValue* v) {
    Told& told = static_cast<std::vector<Told>*>(context)->emplace_back(Told{v->platform, v->kind, v->key, v->digest, v->source, v->origin, std::nullopt, v->made});
    const auto* bytes = static_cast<const std::uint8_t*>(v->value);
    if (bytes != nullptr) told.value.emplace(bytes, bytes + v->valueSize);
}

void CB_CALL keep_text(void* context, const char* text) { static_cast<std::optional<std::string>*>(context)->emplace(text); }

void CB_CALL keep_body(void* context, const CbBodyInfo* b) {
    const auto text = [](const char* t) { return t == nullptr ? std::nullopt : std::optional<std::string>(t); };
    static_cast<std::vector<BodyRow>*>(context)->push_back({b->address, b->digest, text(b->name), text(b->source)});
}

CbBodyInfo info_of(const BodyRow& b) {
    return {sizeof(CbBodyInfo), b.addr.c_str(), b.digest.c_str(), b.name ? b.name->c_str() : nullptr, b.source ? b.source->c_str() : nullptr};
}

// Pieces to write, holding the text and the bytes the kernel is given.
class Writing {
public:
    void add(std::string_view platform, std::string_view kind, std::string_view key, const Value& value, std::string_view source, Origin origin) {
        rows_.push_back({std::string(platform), std::string(kind), std::string(key), value.digest(), std::string(source), std::string(origin_name(origin)), value.encode()});
    }
    void remove(std::string_view platform, std::string_view kind, std::string_view key) {
        rows_.push_back({std::string(platform), std::string(kind), std::string(key), {}, {}, {}, std::nullopt});
    }
    std::vector<CbKnowledgeValue> values() const {
        std::vector<CbKnowledgeValue> out;
        out.reserve(rows_.size());
        for (const Told& r : rows_) {
            CbKnowledgeValue& v = out.emplace_back();
            v = {};
            v.size = sizeof v;
            v.flags = r.value ? 0 : CB_KNOWLEDGE_REMOVE;
            v.platform = r.platform.c_str();
            v.kind = r.kind.c_str();
            v.key = r.key.c_str();
            v.value = r.value ? r.value->data() : nullptr;
            v.valueSize = r.value ? r.value->size() : 0;
            v.digest = r.digest.c_str();
            v.source = r.source.c_str();
            v.origin = r.origin.c_str();
        }
        return out;
    }

private:
    std::vector<Told> rows_;
};

}  // namespace

std::string_view origin_name(Origin origin) {
    switch (origin) {
        case Origin::Authored: return "authored";
        case Origin::Derived: return "derived";
        case Origin::Learned: return "learned";
        case Origin::Given: return "given";
    }
    return "learned";
}

std::optional<Origin> parse_origin(std::string_view name) {
    for (const Origin o : {Origin::Authored, Origin::Derived, Origin::Learned, Origin::Given})
        if (origin_name(o) == name) return o;
    return std::nullopt;
}

// The base's object in the kernel.
struct Store::Db {
    mutable std::shared_mutex apart_lock;
    std::map<std::pair<std::string, std::string>, std::string> apart;   // {platform, kind}: the kind its made rows are in (keep_apart)

    std::filesystem::path file;
    CbHandle handle = CB_INVALID_HANDLE;

    explicit Db(const std::filesystem::path& f) : file(f) {
        const std::string name = fs::to_text(f);
        const CbKnowledgeRequest request{sizeof request, CB_OBJECT_UNIQUE_NAME, "base", name.c_str()};
        done(calls().open(&request, &handle));
    }
    ~Db() { calls().close(handle); }
    Db(const Db&) = delete;
    Db& operator=(const Db&) = delete;

    void done(CbStatus status) const {
        if (CB_FAILED(status)) throw IoError(file, 0, std::format("the knowledge base cannot be used (status {:#010x})", static_cast<std::uint32_t>(status)));
    }
    // False: there is no such thing.
    bool found(CbStatus status) const {
        if (status == CB_STATUS_NOT_FOUND) return false;
        done(status);
        return true;
    }
    std::vector<Told> values(const char* platform, const char* kind, const char* origin) const {
        std::vector<Told> out;
        done(calls().values(handle, platform, kind, origin, keep_told, &out));
        return out;
    }
    std::vector<BodyRow> body_names(const char* module) const {
        std::vector<BodyRow> out;
        done(calls().body_names(handle, module, keep_body, &out));
        return out;
    }
};

Store::Store(const std::filesystem::path& file, DataFolders folders)
    : file_(file), sources_(std::move(folders)), db_(std::make_unique<Db>(file)) {
    carry_kept();
}

Store::~Store() = default;

namespace {

// Whether `file` can be written, or made in its folder. (Tried, not read from attributes: a write-protected stick has none.)
bool can_write(const std::filesystem::path& file) {
    std::error_code ec;
    if (std::filesystem::exists(file, ec)) return std::ofstream(file, std::ios::binary | std::ios::app).is_open();
    std::filesystem::create_directories(file.parent_path(), ec);
    std::filesystem::path trial = file;
    trial += ".trial";
    const bool made = std::ofstream(trial, std::ios::binary | std::ios::app).is_open();
    std::filesystem::remove(trial, ec);
    return made;
}

}  // namespace

std::filesystem::path Store::default_path(const DataFolders& folders) {
    if (const auto env = env::path("CB_KNOWLEDGE_DB")) return *env;
    if (folders.index.empty() || !fs::is_folder(folders.described) || can_write(folders.index)) return folders.index;
    return std::filesystem::temp_directory_path() / "CodeBreaker" / folders.index.filename();
}

// ---- the kept text ------------------------------------------------------------------------------------------------------
//
//     <kept>/given.jsonl                  {"platform":..,"kind":..,"key":..,"value":<json>,"source":..}   a row given
//                                         {"platform":..,"kind":..,"key":..,"forget":true}                a row forgotten
//     <kept>/names.jsonl                  {"hash":..,"name":..,"source":..}                               a body named
//
// Only given knowledge is kept so: what a person decided. Learned rows (read once from a module's code) are found again by the
// step that learned them, and name the target's own files, so they stay in the base alone.
//
// One line per write, in the order written (the last line of a key wins). A base opened over files it has not taken in (by
// their sizes and times, kept in `loaded` as platform "kept") takes in every line; a base with rows of its own but no files
// writes them out once (the base of a state folder, carried into config/).

namespace {

constexpr const char* kKeptFiles[] = {"given.jsonl", "names.jsonl"};

std::string kept_stamp(const std::filesystem::path& kept) {
    std::string stamp;
    for (const char* name : kKeptFiles) {
        std::error_code ec;
        const std::filesystem::path f = kept / name;
        if (!fs::is_file(f)) continue;
        const auto size = cb::fs::file_size(f);
        const std::int64_t time = cb::fs::kept_time(cb::fs::last_write_time(f, ec));
        stamp += std::string(name) + ":" + std::to_string(size) + ":" + std::to_string(time) + ";";
    }
    return stamp;
}

nlohmann::ordered_json row_line(std::string_view platform, std::string_view kind, std::string_view key) {
    nlohmann::ordered_json j;
    j["platform"] = std::string(platform);
    j["kind"] = std::string(kind);
    j["key"] = std::string(key);
    return j;
}

}  // namespace

// Only the checkout's own base (its file the folders' index) keeps its learned and given knowledge in config/.
bool Store::keeps_text() const {
    const std::filesystem::path& index = sources_.folders().index;
    if (index.empty()) return false;
    std::error_code ec;
    return std::filesystem::weakly_canonical(file_, ec) == std::filesystem::weakly_canonical(index, ec);
}

void Store::keep_line(std::string_view file_name, const std::string& line) {
    const std::filesystem::path& kept = sources_.folders().kept;
    if (kept.empty() || !keeps_text()) return;   // (a store of its own -- a test's -- keeps nothing in config/)
    std::lock_guard lock(mutex_);
    fs::append_file(kept / std::string(file_name), as_bytes(line + '\n'));   // (throws IoError when it cannot be written: a decision is never lost silently)
    set_kept_stamp(kept_stamp(kept));   // (what this base wrote it holds already)
}

void Store::set_kept_stamp(const std::string& stamp) {
    db_->done(calls().set_stamp(db_->handle, "kept", "files", stamp.c_str(), fs::to_text(sources_.folders().kept).c_str()));
}

void Store::carry_kept() {
    const std::filesystem::path& kept = sources_.folders().kept;
    if (kept.empty() || !keeps_text()) return;   // (a store of its own -- a test's -- keeps nothing in config/)
    std::lock_guard lock(mutex_);
    const std::string stamp = kept_stamp(kept);
    if (stamp.empty()) {   // no files yet: what this base learned and was given is written out, once
        const auto rows = db_->values(nullptr, nullptr, "given");
        const auto names = db_->body_names(nullptr);
        if (rows.empty() && names.empty()) return;
        fs::make_dirs(kept);
        std::string given, named;
        for (const Told& r : rows) {
            nlohmann::ordered_json j = row_line(r.platform, r.kind, r.key);
            j["value"] = nlohmann::ordered_json::parse(r.decoded().to_json_text());
            j["source"] = r.source;
            given += j.dump() + "\n";
        }
        for (const BodyRow& r : names) {
            nlohmann::ordered_json j;
            j["hash"] = r.digest;
            j["name"] = r.name.value_or("");
            j["source"] = r.source.value_or("");
            named += j.dump() + "\n";
        }
        if (!given.empty()) fs::write_text(kept / "given.jsonl", given);
        if (!named.empty()) fs::write_text(kept / "names.jsonl", named);
        set_kept_stamp(kept_stamp(kept));
        return;
    }
    if (stamp_of("kept", "files") == std::optional<std::string>(stamp)) return;   // taken in already
    // Each write is all or none and the stamp is last: a base stopped between them takes everything in again when it is next opened.
    if (const std::filesystem::path f = kept / "given.jsonl"; fs::is_file(f)) {
        Writing writing;
        std::size_t line_no = 0;
        const std::string all = fs::read_text(f);
        for (std::string_view line : text::lines(all)) {
            ++line_no;
            if (text::trim(line).empty()) continue;
            const nlohmann::json j = json::parse(line);
            const std::string platform = j.at("platform").get<std::string>(), kind = j.at("kind").get<std::string>(),
                              key = j.at("key").get<std::string>();
            if (j.contains("forget")) writing.remove(platform, kind, key);
            else
                writing.add(platform, kind, key, Value::from_json_text(j.at("value").dump(), fs::to_text(f) + ":" + std::to_string(line_no)),
                            j.value("source", std::string()), Origin::Given);
        }
        const auto values = writing.values();
        db_->done(calls().write(db_->handle, values.data(), values.size()));
    }
    if (const std::filesystem::path f = kept / "names.jsonl"; fs::is_file(f)) {
        std::vector<BodyRow> names;
        const std::string all = fs::read_text(f);
        for (std::string_view line : text::lines(all)) {
            if (text::trim(line).empty()) continue;
            const nlohmann::json j = json::parse(line);
            names.push_back({"", j.at("hash").get<std::string>(), j.at("name").get<std::string>(), j.value("source", std::string())});
        }
        std::vector<CbBodyInfo> infos;
        for (const BodyRow& b : names) infos.push_back(info_of(b));
        db_->done(calls().name_bodies(db_->handle, infos.data(), infos.size()));
    }
    set_kept_stamp(stamp);
}

std::filesystem::path Store::beside(const std::filesystem::path& function_store_file) {
    return std::filesystem::absolute(function_store_file).parent_path() / "db" / "knowledge.v2.sqlite";
}

// ---- pieces ---------------------------------------------------------------------------------------------------------

namespace {

// One piece, or nothing.
std::optional<Told> read_one(CbHandle base, const std::function<bool(CbStatus)>& found, std::string_view platform, std::string_view kind,
                             std::string_view key) {
    std::vector<Told> told;
    if (!found(calls().read(base, std::string(platform).c_str(), std::string(kind).c_str(), std::string(key).c_str(), keep_told, &told))) return std::nullopt;
    return std::move(told.front());
}

// Whether a row is made with its whole kind (ensure), and replaced with it.
bool made_with_kind(std::string_view origin) { return origin == origin_name(Origin::Authored) || origin == origin_name(Origin::Derived); }

// The same of a kind whose made rows are in `made`: a row given or learned, under the kind's own name, goes before one made.
std::optional<Told> read_kept(CbHandle base, const std::function<bool(CbStatus)>& found, std::string_view platform, std::string_view kind,
                              std::string_view made, std::string_view key) {
    std::optional<Told> told = read_one(base, found, platform, kind, key);
    if (made == kind || (told && !made_with_kind(told->origin))) return told;
    return read_one(base, found, platform, made, key);
}

}  // namespace

std::string Store::made_kind(std::string_view platform, std::string_view kind) const {
    const std::shared_lock lock(db_->apart_lock);
    const auto it = db_->apart.find({std::string(platform), std::string(kind)});
    return it != db_->apart.end() ? it->second : std::string(kind);
}

void Store::keep_apart(const KindId& kind, std::string_view made_from) {
    const std::string digest = crypto::to_hex(crypto::sha256(as_bytes(made_from))).substr(0, 12);
    const std::unique_lock lock(db_->apart_lock);
    db_->apart[{kind.platform, kind.kind}] = kind.kind + "@" + digest;
}

std::optional<Value> Store::get(std::string_view platform, std::string_view kind, std::string_view key) {
    const auto told = read_kept(db_->handle, [&](CbStatus s) { return db_->found(s); }, platform, kind, made_kind(platform, kind), key);
    return told ? std::optional(told->decoded()) : std::nullopt;
}

bool Store::has(std::string_view platform, std::string_view kind, std::string_view key) {
    return read_kept(db_->handle, [&](CbStatus s) { return db_->found(s); }, platform, kind, made_kind(platform, kind), key).has_value();
}

void Store::put(std::string_view platform, std::string_view kind, std::string_view key, const Value& value,
                std::string_view source, Origin origin) {
    Rows one;
    one.insert_or_assign(std::string(key), value);
    put_many(platform, kind, one, source, origin);
}

void Store::put_many(std::string_view platform, std::string_view kind, const Rows& values, std::string_view source,
                     Origin origin) {
    Writing writing;
    for (const auto& [key, value] : values) writing.add(platform, kind, key, value, source, origin);
    const auto written = writing.values();
    db_->done(calls().write(db_->handle, written.data(), written.size()));
    // given knowledge is kept as text too (config/knowledge/kept): the base can be made again from it
    if (origin == Origin::Given) {
        std::string lines;
        for (const auto& [key, value] : values) {
            nlohmann::ordered_json j = row_line(platform, kind, key);
            j["value"] = nlohmann::ordered_json::parse(value.to_json_text());
            j["source"] = std::string(source);
            lines += (lines.empty() ? "" : "\n") + j.dump();
        }
        if (!lines.empty()) keep_line("given.jsonl", lines);
    }
}

void Store::forget(std::string_view platform, std::string_view kind, std::string_view key) {
    Writing writing;
    writing.remove(platform, kind, key);
    const auto removed = writing.values();
    db_->done(calls().write(db_->handle, removed.data(), removed.size()));
    nlohmann::ordered_json j = row_line(platform, kind, key);
    j["forget"] = true;
    keep_line("given.jsonl", j.dump());
}

std::optional<show::Provenance> Store::provenance(std::string_view platform, std::string_view kind, std::string_view key) {
    auto told = read_kept(db_->handle, [&](CbStatus s) { return db_->found(s); }, platform, kind, made_kind(platform, kind), key);
    if (!told) return std::nullopt;
    return show::Provenance{.source = std::move(told->source), .origin = std::move(told->origin), .made_at = told->made, .hash = std::move(told->digest)};
}

Rows Store::table(std::string_view platform, std::string_view kind) {
    Rows rows;
    each(platform, kind, [&](std::string_view key, const Value& value) { rows.insert_or_assign(std::string(key), value); });
    return rows;
}

void Store::each(std::string_view platform, std::string_view kind, const RowTold& tell) {
    // Each value is made as it is told: a whole kind is read often, and keeping the pieces first would copy every one.
    struct Reading {
        const RowTold& tell;
        std::exception_ptr failed;   // (nothing may be thrown through the kernel)
        bool made = true;            // tell the made rows too (another program's, under the kind's own name, are not)
    } reading{tell, nullptr};
    const auto keep = [](void* context, const CbKnowledgeValue* v) {
        Reading& r = *static_cast<Reading*>(context);
        if (r.failed || (!r.made && made_with_kind(v->origin))) return;
        try {
            if (v->value == nullptr) throw FormatError("knowledge store", 0, "a piece has no value");
            r.tell(v->key, Value::decode({static_cast<const std::uint8_t*>(v->value), v->valueSize}));
        } catch (...) {
            r.failed = std::current_exception();
        }
    };
    if (const std::string made = made_kind(platform, kind); made != kind) {
        db_->done(calls().values(db_->handle, std::string(platform).c_str(), made.c_str(), nullptr, keep, &reading));
        reading.made = false;
    }
    db_->done(calls().values(db_->handle, std::string(platform).c_str(), std::string(kind).c_str(), nullptr, keep, &reading));
    if (reading.failed) std::rethrow_exception(reading.failed);
}

void Store::each_authored(const KindId& kind, const RowTold& tell) {
    ensure_authored(kind);
    each(kind.platform, kind.kind, tell);
}

void Store::ensure_authored(const KindId& kind) {
    if (const std::optional<AuthoredKind> authored = sources_.lookup(kind); authored && stamp_of(kind.platform, kind.kind) != sources_.stamp(*authored))
        (void)sources_.authored(kind, *this);
}

Rows Store::authored_table(const KindId& kind) {
    if (sources_.lookup(kind)) return sources_.authored(kind, *this);
    return table(kind.platform, kind.kind);
}

std::optional<Value> Store::authored_value(const KindId& kind, std::string_view key) {
    ensure_authored(kind);
    return get(kind.platform, kind.kind, key);
}

std::optional<std::string> Store::stamp_of(std::string_view platform, std::string_view kind) {
    std::optional<std::string> stamp;
    db_->found(calls().stamp(db_->handle, std::string(platform).c_str(), made_kind(platform, kind).c_str(), keep_text, &stamp));
    return stamp;
}

Rows Store::ensure(const KindId& kind, std::string_view stamp, const std::function<Rows()>& make, std::string_view source,
                   Origin origin) {
    ensure_made(kind, stamp, make, source, origin);
    return table(kind.platform, kind.kind);
}

void Store::ensure_made(const KindId& kind, std::string_view stamp, const std::function<Rows()>& make, std::string_view source, Origin origin) {
    ensure_told(kind, stamp, [&](const RowTold& tell) {
        for (const Rows made = make(); const auto& [key, value] : made) tell(key, value);
    }, source, origin);
}

void Store::ensure_told(const KindId& kind, std::string_view stamp, const std::function<void(const RowTold& tell)>& make, std::string_view source, Origin origin) {
    std::lock_guard lock(mutex_);   // (one thread makes a kind; the others find it made)
    if (stamp_of(kind.platform, kind.kind) == std::optional<std::string>(std::string(stamp))) return;
    Writing writing;
    const std::string in = made_kind(kind.platform, kind.kind);
    make([&](std::string_view key, const Value& value) { writing.add(kind.platform, in, key, value, source, origin); });
    const auto values = writing.values();
    db_->done(calls().replace(db_->handle, kind.platform.c_str(), in.c_str(), std::string(stamp).c_str(), std::string(source).c_str(), values.data(),
                              values.size()));
}

// A kind is compared by its stamp at every ensure(), so there is nothing remembered that could go stale.
void Store::forget_ensured(const KindId&) {}

std::optional<std::string> Store::carried(std::string_view what) {
    std::optional<std::string> mark;
    db_->found(calls().mark(db_->handle, std::string(what).c_str(), keep_text, &mark));
    return mark;
}

void Store::set_carried(std::string_view what, std::string_view mark) {
    db_->done(calls().set_mark(db_->handle, std::string(what).c_str(), std::string(mark).c_str()));
}

// ---- digests ----------------------------------------------------------------------------------------------------------

std::string Store::digest(const Read& read) {
    if (read.platform == kBodiesPlatform) {
        if (read.kind == "name") {
            const std::optional<BodyName> n = name(read.key);
            if (!n) return std::string(kAbsent);
            return Value(Value::List{Value(n->name), Value(n->source)}).digest();
        }
        if (read.kind == "names") {
            const auto found = names_from_bodies(read.key);
            if (found.empty()) return std::string(kAbsent);
            Value::List all;
            for (const auto& [addr, n] : found) all.push_back(Value(Value::List{Value(addr), Value(n.name), Value(n.source)}));
            return Value(std::move(all)).digest();
        }
        return std::string(kAbsent);
    }
    if (const std::string made = made_kind(read.platform, read.kind); made != read.kind) {
        if (!read.whole_kind()) {
            const auto told = read_kept(db_->handle, [&](CbStatus s) { return db_->found(s); }, read.platform, read.kind, made, read.key);
            return told ? told->digest : std::string(kAbsent);
        }
        const Rows rows = table(read.platform, read.kind);
        if (rows.empty()) return std::string(kAbsent);
        Value::List all;
        for (const auto& [key, value] : rows) all.push_back(Value(Value::List{Value(key), Value(value.digest())}));
        return Value(std::move(all)).digest();
    }
    std::optional<std::string> found;
    db_->found(calls().digest(db_->handle, read.platform.c_str(), read.kind.c_str(), read.whole_kind() ? nullptr : read.key.c_str(), keep_text, &found));
    return found.value_or(std::string(kAbsent));
}

// ---- bodies ---------------------------------------------------------------------------------------------------------

void Store::add_module(std::string_view sha, std::string_view name, std::string_view platform) {
    db_->done(calls().add_module(db_->handle, std::string(sha).c_str(), std::string(name).c_str(), std::string(platform).c_str()));
}

void Store::set_bodies(std::string_view module, std::span<const BodyRow> bodies) {
    std::vector<CbBodyInfo> infos;
    infos.reserve(bodies.size());
    for (const BodyRow& b : bodies) infos.push_back(info_of(b));
    db_->done(calls().set_bodies(db_->handle, std::string(module).c_str(), infos.data(), infos.size()));
}

std::vector<BodyRow> Store::bodies(std::string_view module) {
    std::vector<BodyRow> out;
    db_->done(calls().bodies(db_->handle, std::string(module).c_str(), keep_body, &out));
    return out;
}

void Store::name_body(std::string_view digest_text, std::string_view name_text, std::string_view source) {
    const BodyRow named{"", std::string(digest_text), std::string(name_text), std::string(source)};
    const CbBodyInfo info = info_of(named);
    db_->done(calls().name_bodies(db_->handle, &info, 1));
    nlohmann::ordered_json j;
    j["hash"] = std::string(digest_text);
    j["name"] = std::string(name_text);
    j["source"] = std::string(source);
    keep_line("names.jsonl", j.dump());
}

std::optional<BodyName> Store::name(std::string_view digest_text) {
    std::vector<BodyRow> found;
    if (!db_->found(calls().body_name(db_->handle, std::string(digest_text).c_str(), keep_body, &found))) return std::nullopt;
    return BodyName{found.front().name.value_or(""), found.front().source.value_or("")};
}

std::vector<std::pair<std::string, BodyName>> Store::names_from_bodies(std::string_view module) {
    std::vector<std::pair<std::string, BodyName>> out;
    for (BodyRow& b : db_->body_names(std::string(module).c_str())) out.emplace_back(std::move(b.addr), BodyName{b.name.value_or(""), b.source.value_or("")});
    return out;
}

std::size_t Store::modules_with_body(std::string_view digest_text) {
    CbBodyCounts counts{};
    counts.size = sizeof counts;
    db_->done(calls().body_counts(db_->handle, std::string(digest_text).c_str(), &counts));
    return static_cast<std::size_t>(counts.modules);
}

// ---- show::Base --------------------------------------------------------------------------------------------------------

void Store::load_authored() {
    for (const AuthoredKind& k : sources_.kinds()) (void)sources_.authored(k.id, *this);
}

std::vector<show::KindRow> Store::kinds(std::optional<std::string_view> platform_name) {
    std::vector<show::KindRow> out;
    const auto keep = [](void* context, const CbKnowledgeKindInfo* info) {
        auto& rows = *static_cast<std::vector<show::KindRow>*>(context);
        if (rows.empty() || rows.back().platform != info->platform || rows.back().kind != info->kind)
            rows.push_back({.platform = info->platform, .kind = info->kind, .source = info->source});
        show::KindRow& k = rows.back();
        k.keys += info->keyCount;
        k.bytes += info->bytes;
        k.origins[info->origin] += info->keyCount;
    };
    db_->done(calls().kinds(db_->handle, platform_name ? std::string(*platform_name).c_str() : nullptr, keep, &out));
    return out;
}

show::SharedBodies Store::shared_bodies() {
    CbBodyCounts counts{};
    counts.size = sizeof counts;
    db_->done(calls().body_counts(db_->handle, nullptr, &counts));
    return {.recorded = counts.recorded, .distinct = counts.distinct, .in_several_modules = counts.inSeveralModules, .copies = counts.copies};
}

std::vector<std::string> Store::first_keys(std::string_view platform_name, std::string_view kind, std::size_t limit,
                                           std::size_t& total) {
    const Rows rows = authored_table({std::string(platform_name), std::string(kind)});
    total = rows.size();
    // The first `limit` keys in key order: what a person asks for is the same list every time, whatever order the rows were filed in.
    std::vector<std::string> keys;
    keys.reserve(rows.size());
    for (const auto& [key, value] : rows) keys.push_back(key);
    const std::size_t shown = std::min(limit, keys.size());
    std::partial_sort(keys.begin(), keys.begin() + static_cast<std::ptrdiff_t>(shown), keys.end());
    keys.resize(shown);
    return keys;
}

std::optional<show::Stored> Store::value(std::string_view platform_name, std::string_view kind, std::string_view key) {
    const Rows rows = authored_table({std::string(platform_name), std::string(kind)});
    const Value* found = rows.find(std::string(key));
    if (found == nullptr) return std::nullopt;
    show::Stored out;
    out.kind = show::Stored::Kind::Structured;
    out.structured = *found;
    return out;
}

std::optional<show::Provenance> Store::about(std::string_view platform_name, std::string_view kind, std::string_view key) {
    return provenance(platform_name, kind, key);
}

}  // namespace cb::knowledge

namespace cb::knowledge {

std::string Store::platform(std::string_view name) const { return knowledge::platform(name); }

show::Environment environment(const std::filesystem::path& state_dir, DataFolders folders) {
    // opened by the first command that runs (a table of commands is made far more often than one is run)
    struct Opened {
        std::filesystem::path state;
        DataFolders folders;
        std::unique_ptr<Store> store;
    };
    auto opened = std::make_shared<Opened>(Opened{state_dir, std::move(folders), nullptr});
    return show::Environment{.base = [opened]() -> show::Base& {
        if (!opened->store) opened->store = std::make_unique<Store>(Store::default_path(opened->folders), opened->folders);
        return *opened->store;
    }};
}

}  // namespace cb::knowledge
