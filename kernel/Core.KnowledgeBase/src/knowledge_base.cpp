// knowledge_base/knowledge_base.cpp -- see knowledge_base.hpp.
// cb-unity: alone (helpers named for what they do here)
#include "knowledge_base/knowledge_base.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>

#include "core/crypto.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "database/sqlite.hpp"

namespace cb::knowledge_base {

namespace sql = cb::base::sqlite;

namespace {

// The tag of the `tag` column: the value is a `knowledge::Value::encode()`.
constexpr const char* kTagValue = "K";
constexpr std::size_t kMaxReaders = 16;   // connections kept for reads that found the first one taken

// The modules that lend no names (CB_NAMES_NOT_FROM: a file with a hash a line). Programs decompiled side by side would name each other's functions, or not,
// by which was first.
const std::set<std::string, std::less<>>& lending_nothing() {
    static const std::set<std::string, std::less<>> modules = [] {
        std::set<std::string, std::less<>> out;
        const std::optional<std::string> file = env::get("CB_NAMES_NOT_FROM");
        if (!file || file->empty()) return out;
        const std::string all = fs::read_text(fs::from_text(*file));
        for (const std::string_view line : text::lines(all))
            if (!line.empty()) out.emplace(line);
        return out;
    }();
    return modules;
}

// The knowledge base's tables. A whole kind's rows have a `seq` (the order they were made in); learned and given rows have
// none and come after.
constexpr const char* kSchema = R"(
CREATE TABLE IF NOT EXISTS knowledge(
    platform TEXT NOT NULL, kind TEXT NOT NULL, key TEXT NOT NULL, seq INTEGER,
    hash TEXT NOT NULL, tag TEXT NOT NULL, value BLOB, source TEXT, origin TEXT NOT NULL, made REAL,
    PRIMARY KEY (platform, kind, key));
CREATE TABLE IF NOT EXISTS loaded(
    platform TEXT NOT NULL, kind TEXT NOT NULL, stamp TEXT, source TEXT, made REAL,
    PRIMARY KEY (platform, kind));
CREATE TABLE IF NOT EXISTS module(sha TEXT PRIMARY KEY, name TEXT, platform TEXT);
CREATE TABLE IF NOT EXISTS body(
    module TEXT NOT NULL, addr TEXT NOT NULL, hash TEXT NOT NULL, name TEXT, source TEXT,
    PRIMARY KEY (module, addr));
CREATE INDEX IF NOT EXISTS body_hash ON body(hash);
CREATE TABLE IF NOT EXISTS body_name(hash TEXT PRIMARY KEY, name TEXT, source TEXT, ts REAL);
CREATE TABLE IF NOT EXISTS carried(what TEXT PRIMARY KEY, mark TEXT);
)";

double seconds_now() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

sql::Value text_param(std::string_view s) { return std::string(s); }

std::string cell_text(const sql::Value& v) {
    const std::string* s = std::get_if<std::string>(&v);
    return s != nullptr ? *s : std::string();
}

std::optional<std::string> cell_optional_text(const sql::Value& v) {
    const std::string* s = std::get_if<std::string>(&v);
    if (s == nullptr) return std::nullopt;
    return *s;
}

std::int64_t cell_int(const sql::Value& v) {
    const std::int64_t* i = std::get_if<std::int64_t>(&v);
    return i != nullptr ? *i : 0;
}

sql::Value optional_param(const std::optional<std::string>& s) { return s ? sql::Value(*s) : sql::Value(std::monostate{}); }

std::string sha1_text(std::string_view text) {
    return crypto::to_hex(crypto::sha1({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()}));
}

constexpr const char* kPieceColumns = "SELECT key, value, hash, source, origin, made, platform, kind FROM knowledge ";
constexpr const char* kKindColumns = "SELECT key, value, hash, source, origin, made FROM knowledge ";   // (of one kind: the caller knows which)

std::string take_text(sql::Value& v) {
    std::string* s = std::get_if<std::string>(&v);
    return s != nullptr ? std::move(*s) : std::string();
}

Piece piece_of(sql::Row& row, std::string_view platform, std::string_view kind) {
    Piece p;
    p.platform = row.size() > 6 ? take_text(row[6]) : std::string(platform);
    p.kind = row.size() > 7 ? take_text(row[7]) : std::string(kind);
    p.key = take_text(row[0]);
    if (Bytes* value = std::get_if<Bytes>(&row[1])) p.value = std::move(*value);
    p.digest = take_text(row[2]);
    p.source = take_text(row[3]);
    p.origin = take_text(row[4]);
    if (const double* made = std::get_if<double>(&row[5])) p.made = *made;
    return p;
}

}  // namespace

struct KnowledgeBase::Impl {
    std::filesystem::path file;
    std::mutex mutex;         // holds `database` and `hashes`
    sql::Database database;
    // {(platform, kind): {key: hash}}, read once and kept while nobody else writes the file (digest is asked for every read of
    // every step).
    std::map<std::pair<std::string, std::string>, std::map<std::string, std::string, std::less<>>> hashes;
    std::int64_t data_version = -1;
    std::mutex readers_mutex;
    std::vector<sql::Database> readers;   // those not in use

    explicit Impl(const std::filesystem::path& f) : file(f), database(connect(f)) {}

    static sql::Database connect(const std::filesystem::path& f) { return sql::Database::open(f, std::chrono::seconds(60)); }

    // Runs `operation` on a connection no other thread is using: the first one, or when that is taken, a reader's.
    template <class Operation>
    auto read(Operation operation) {
        if (const std::unique_lock lock(mutex, std::try_to_lock); lock.owns_lock()) return operation(database);
        std::optional<sql::Database> reader;
        {
            const std::lock_guard lock(readers_mutex);
            if (!readers.empty()) {
                reader.emplace(std::move(readers.back()));
                readers.pop_back();
            }
        }
        if (!reader) reader.emplace(connect(file));
        auto result = operation(*reader);
        const std::lock_guard lock(readers_mutex);
        if (readers.size() < kMaxReaders) readers.push_back(std::move(*reader));
        return result;
    }

    // The hash of one piece. (Not by way of its kind's: a kind has thousands, and few of them are asked for.)
    std::optional<std::string> hash_of(std::string_view platform, std::string_view kind, std::string_view key) {
        const auto rows = database.query("SELECT hash FROM knowledge WHERE platform=? AND kind=? AND key=?", {text_param(platform), text_param(kind), text_param(key)});
        return rows.empty() ? std::nullopt : std::optional(cell_text(rows[0][0]));
    }

    // The hashes of a kind, read again when another connection wrote the file since.
    std::map<std::string, std::string, std::less<>>& hashes_of(std::string_view platform, std::string_view kind) {
        const auto version = database.query("PRAGMA data_version");
        const std::int64_t now = version.empty() ? 0 : cell_int(version[0][0]);
        if (now != data_version) {
            hashes.clear();
            data_version = now;
        }
        const auto id = std::make_pair(std::string(platform), std::string(kind));
        const auto found = hashes.find(id);
        if (found != hashes.end()) return found->second;
        auto& h = hashes[id];
        for (const sql::Row& row : database.query("SELECT key, hash FROM knowledge WHERE platform=? AND kind=?",
                                                  {text_param(platform), text_param(kind)}))
            h[cell_text(row[0])] = cell_text(row[1]);
        return h;
    }

    void insert(const Change& c, std::string_view platform, std::string_view kind, sql::Value seq, double made) {
        database.exec("INSERT OR REPLACE INTO knowledge(platform, kind, key, seq, hash, tag, value, source, origin, made) "
                      "VALUES(?,?,?,?,?,?,?,?,?,?)",
                      {text_param(platform), text_param(kind), text_param(c.key), std::move(seq), text_param(c.digest),
                       std::string(kTagValue), Bytes(c.value.begin(), c.value.end()), text_param(c.source), text_param(c.origin), made});
    }

    void stamp(std::string_view platform, std::string_view kind, std::string_view text, std::string_view source, double made) {
        database.exec("INSERT OR REPLACE INTO loaded(platform, kind, stamp, source, made) VALUES(?,?,?,?,?)",
                      {text_param(platform), text_param(kind), text_param(text), text_param(source), made});
    }
};

KnowledgeBase::KnowledgeBase(const std::filesystem::path& file) : impl_(std::make_unique<Impl>(file)) {
    impl_->database.share();
    impl_->database.exec("PRAGMA synchronous=NORMAL");
    // one statement per exec: SQLite's prepare runs the first only
    const std::string_view schema = kSchema;
    for (std::size_t from = 0; from < schema.size();) {
        const std::size_t end = schema.find(';', from);
        if (end == std::string_view::npos) break;
        impl_->database.exec(schema.substr(from, end + 1 - from));
        from = end + 1;
    }
}

KnowledgeBase::~KnowledgeBase() = default;

// ---- pieces ---------------------------------------------------------------------------------------------------------

std::optional<Piece> KnowledgeBase::read(std::string_view platform, std::string_view kind, std::string_view key) {
    static const std::string query = std::string(kKindColumns) + "WHERE platform=? AND kind=? AND key=?";
    return impl_->read([&](sql::Database& db) -> std::optional<Piece> {
        auto rows = db.query(query, {text_param(platform), text_param(kind), text_param(key)});
        if (rows.empty()) return std::nullopt;
        return piece_of(rows[0], platform, kind);
    });
}

std::vector<Piece> KnowledgeBase::pieces(std::string_view platform, std::string_view kind, std::string_view origin) {
    const bool one_kind = !platform.empty() || !kind.empty();
    std::string query = one_kind ? kKindColumns : kPieceColumns;
    std::vector<sql::Value> params;
    const auto where = [&](const char* column, std::string_view value) {
        query += std::string(params.empty() ? "WHERE " : "AND ") + column + "=? ";
        params.push_back(text_param(value));
    };
    if (one_kind) {
        where("platform", platform);
        where("kind", kind);
    }
    if (!origin.empty()) where("origin", origin);
    query += one_kind ? "ORDER BY seq IS NULL, seq, rowid" : "ORDER BY rowid";
    return impl_->read([&](sql::Database& db) {
        std::vector<sql::Row> rows = db.query(query, params);
        std::vector<Piece> out;
        out.reserve(rows.size());
        for (sql::Row& row : rows) out.push_back(piece_of(row, platform, kind));
        return out;
    });
}

void KnowledgeBase::write(std::span<const Change> changes) {
    const std::lock_guard lock(impl_->mutex);
    const double made = seconds_now();
    sql::Database::Transaction tx(impl_->database);
    for (const Change& c : changes) {
        if (c.remove)
            impl_->database.exec("DELETE FROM knowledge WHERE platform=? AND kind=? AND key=?",
                                 {text_param(c.platform), text_param(c.kind), text_param(c.key)});
        else
            impl_->insert(c, c.platform, c.kind, std::monostate{}, made);
    }
    tx.commit();
    // the hashes this process holds stay right without reading the kind again
    for (const Change& c : changes) {
        const auto held = impl_->hashes.find({std::string(c.platform), std::string(c.kind)});
        if (held == impl_->hashes.end()) continue;
        if (c.remove) held->second.erase(std::string(c.key));
        else held->second[std::string(c.key)] = std::string(c.digest);
    }
}

void KnowledgeBase::replace_kind(std::string_view platform, std::string_view kind, std::string_view stamp, std::string_view source,
                                 std::span<const Change> pieces) {
    const std::lock_guard lock(impl_->mutex);
    const double now = seconds_now();
    {
        sql::Database::Transaction tx(impl_->database);
        impl_->database.exec("DELETE FROM knowledge WHERE platform=? AND kind=? AND origin IN ('authored', 'derived')",
                             {text_param(platform), text_param(kind)});
        std::int64_t seq = 0;
        for (const Change& c : pieces) impl_->insert(c, platform, kind, seq++, now);
        impl_->stamp(platform, kind, stamp, source, now);
        tx.commit();
    }
    impl_->hashes.erase({std::string(platform), std::string(kind)});
}

std::optional<std::string> KnowledgeBase::stamp(std::string_view platform, std::string_view kind) {
    return impl_->read([&](sql::Database& db) -> std::optional<std::string> {
        const auto rows = db.query("SELECT stamp FROM loaded WHERE platform=? AND kind=?", {text_param(platform), text_param(kind)});
        if (rows.empty()) return std::nullopt;
        return cell_optional_text(rows[0][0]);
    });
}

void KnowledgeBase::set_stamp(std::string_view platform, std::string_view kind, std::string_view stamp, std::string_view source) {
    const std::lock_guard lock(impl_->mutex);
    impl_->stamp(platform, kind, stamp, source, seconds_now());
}

std::optional<std::string> KnowledgeBase::digest(std::string_view platform, std::string_view kind, std::optional<std::string_view> key) {
    const std::lock_guard lock(impl_->mutex);
    if (key) return impl_->hash_of(platform, kind, *key);
    const auto& h = impl_->hashes_of(platform, kind);
    if (h.empty()) return std::nullopt;
    // keys in byte order (a std::map is): one SHA-1 over every "key NUL hash NL"
    std::string text;
    for (const auto& [name, hash] : h) {
        text += name;
        text += '\0';
        text += hash;
        text += '\n';
    }
    return sha1_text(text);
}

std::vector<KindCount> KnowledgeBase::kinds(std::string_view platform) {
    std::string query = "SELECT platform, kind, origin, COUNT(*), SUM(LENGTH(value)) FROM knowledge ";
    std::vector<sql::Value> params;
    if (!platform.empty()) {
        query += "WHERE platform=? ";
        params.push_back(text_param(platform));
    }
    query += "GROUP BY platform, kind, origin ORDER BY platform, kind";
    return impl_->read([&](sql::Database& db) {
        std::map<std::pair<std::string, std::string>, std::string> loaded_from;
        for (const sql::Row& row : db.query("SELECT platform, kind, source FROM loaded"))
            loaded_from[{cell_text(row[0]), cell_text(row[1])}] = cell_text(row[2]);
        std::vector<KindCount> out;
        for (const sql::Row& row : db.query(query, params)) {
            KindCount& k = out.emplace_back();
            k.platform = cell_text(row[0]);
            k.kind = cell_text(row[1]);
            k.origin = cell_text(row[2]);
            k.keys = cell_int(row[3]);
            k.bytes = cell_int(row[4]);
            const auto from = loaded_from.find({k.platform, k.kind});
            if (from != loaded_from.end()) k.source = from->second;
        }
        return out;
    });
}

std::optional<std::string> KnowledgeBase::mark(std::string_view what) {
    return impl_->read([&](sql::Database& db) -> std::optional<std::string> {
        const auto rows = db.query("SELECT mark FROM carried WHERE what=?", {text_param(what)});
        if (rows.empty()) return std::nullopt;
        return cell_optional_text(rows[0][0]);
    });
}

void KnowledgeBase::set_mark(std::string_view what, std::string_view mark) {
    const std::lock_guard lock(impl_->mutex);
    impl_->database.exec("INSERT OR REPLACE INTO carried(what, mark) VALUES(?,?)", {text_param(what), text_param(mark)});
}

// ---- bodies ---------------------------------------------------------------------------------------------------------

void KnowledgeBase::add_module(std::string_view module, std::string_view name, std::string_view platform) {
    const std::lock_guard lock(impl_->mutex);
    impl_->database.exec("INSERT OR REPLACE INTO module(sha, name, platform) VALUES(?,?,?)",
                         {text_param(module), text_param(name), text_param(platform)});
}

void KnowledgeBase::set_bodies(std::string_view module, std::span<const Body> bodies) {
    const std::lock_guard lock(impl_->mutex);
    sql::Database::Transaction tx(impl_->database);
    impl_->database.exec("DELETE FROM body WHERE module=?", {text_param(module)});
    for (const Body& b : bodies)
        impl_->database.exec("INSERT INTO body(module, addr, hash, name, source) VALUES(?,?,?,?,?)",
                             {text_param(module), b.address, b.digest, optional_param(b.name), optional_param(b.source)});
    tx.commit();
}

std::vector<Body> KnowledgeBase::bodies(std::string_view module) {
    return impl_->read([&](sql::Database& db) {
        std::vector<Body> out;
        for (const sql::Row& row : db.query("SELECT addr, hash, name, source FROM body WHERE module=?", {text_param(module)}))
            out.push_back({cell_text(row[0]), cell_text(row[1]), cell_optional_text(row[2]), cell_optional_text(row[3])});
        return out;
    });
}

void KnowledgeBase::name_bodies(std::span<const Body> names) {
    const std::lock_guard lock(impl_->mutex);
    const double made = seconds_now();
    sql::Database::Transaction tx(impl_->database);
    for (const Body& b : names)
        impl_->database.exec("INSERT OR REPLACE INTO body_name(hash, name, source, ts) VALUES(?,?,?,?)",
                             {b.digest, b.name.value_or(""), b.source.value_or(""), made});
    tx.commit();
}

std::optional<Body> KnowledgeBase::body_name(std::string_view digest) {
    return impl_->read([&](sql::Database& db) -> std::optional<Body> {
        const auto given = db.query("SELECT name, source FROM body_name WHERE hash=?", {text_param(digest)});
        if (!given.empty()) return Body{"", std::string(digest), cell_text(given[0][0]), cell_text(given[0][1])};
        // no name was given: the one every module that names this body agrees on
        std::vector<std::pair<std::string, std::string>> names;   // (name, the first module that gave it)
        for (const sql::Row& row : db.query(
                 "SELECT DISTINCT b.name, m.name FROM body b LEFT JOIN module m ON m.sha=b.module WHERE b.hash=? AND b.name IS NOT NULL",
                 {text_param(digest)})) {
            const std::string n = cell_text(row[0]);
            if (std::any_of(names.begin(), names.end(), [&](const auto& e) { return e.first == n; })) continue;
            const std::string module = cell_text(row[1]);
            names.emplace_back(n, module.empty() ? "another module" : module);
        }
        if (names.size() != 1) return std::nullopt;
        return Body{"", std::string(digest), names[0].first, "the same body in " + names[0].second};
    });
}

std::vector<Body> KnowledgeBase::names_of_module(std::string_view module) {
    return impl_->read([&](sql::Database& db) {
        std::map<std::string, Body> out;   // by address: the result is iterated into a digest, so its order is the address's
        for (const sql::Row& row : db.query(
                 "SELECT b.addr, n.name, n.source FROM body b JOIN body_name n ON n.hash=b.hash WHERE b.module=?", {text_param(module)}))
            out[cell_text(row[0])] = Body{cell_text(row[0]), "", cell_text(row[1]), cell_text(row[2])};
        // a body this module has not named: the name the other modules give it, when they agree
        std::map<std::string, std::vector<std::pair<std::string, std::string>>> others;
        for (const sql::Row& row : db.query(
                 "SELECT b.addr, o.name, m.name, o.module FROM body b JOIN body o ON o.hash=b.hash AND o.module<>b.module AND o.name IS NOT NULL "
                 "LEFT JOIN module m ON m.sha=o.module WHERE b.module=? AND b.name IS NULL",
                 {text_param(module)})) {
            if (lending_nothing().contains(cell_text(row[3]))) continue;
            auto& v = others[cell_text(row[0])];
            const std::string n = cell_text(row[1]);
            if (std::any_of(v.begin(), v.end(), [&](const auto& e) { return e.first == n; })) continue;
            const std::string from = cell_text(row[2]);
            v.emplace_back(n, from.empty() ? "another module" : from);
        }
        for (const auto& [addr, v] : others) {
            if (out.count(addr) == 0 && v.size() == 1) out[addr] = Body{addr, "", v[0].first, "the same body in " + v[0].second};
        }
        std::vector<Body> list;
        for (auto& [addr, b] : out) list.push_back(std::move(b));
        return list;
    });
}

std::vector<Body> KnowledgeBase::given_names() {
    return impl_->read([&](sql::Database& db) {
        std::vector<Body> out;
        for (const sql::Row& row : db.query("SELECT hash, name, source FROM body_name ORDER BY rowid"))
            out.push_back({"", cell_text(row[0]), cell_text(row[1]), cell_text(row[2])});
        return out;
    });
}

std::int64_t KnowledgeBase::modules_with_body(std::string_view digest) {
    return impl_->read([&](sql::Database& db) {
        const auto rows = db.query("SELECT COUNT(DISTINCT module) FROM body WHERE hash=?", {text_param(digest)});
        return rows.empty() ? std::int64_t{0} : cell_int(rows[0][0]);
    });
}

BodyCounts KnowledgeBase::body_counts() {
    return impl_->read([&](sql::Database& db) {
        BodyCounts out;
        const auto all = db.query("SELECT COUNT(*), COUNT(DISTINCT hash) FROM body");
        if (!all.empty()) {
            out.recorded = cell_int(all[0][0]);
            out.distinct = cell_int(all[0][1]);
        }
        const auto several = db.query(
            "SELECT COUNT(*), COALESCE(SUM(n), 0) FROM (SELECT COUNT(*) n FROM body GROUP BY hash HAVING COUNT(DISTINCT module) > 1)");
        if (!several.empty()) {
            out.in_several_modules = cell_int(several[0][0]);
            out.copies = cell_int(several[0][1]);
        }
        return out;
    });
}

}  // namespace cb::knowledge_base
