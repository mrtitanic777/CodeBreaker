// cache/result_cache.cpp -- see result_cache.hpp.
#include "cache/result_cache.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <utility>

// The crc32 instruction is used only on x64; every other architecture takes the table-driven path (same values).
#if defined(__x86_64__) || defined(_M_X64)
#define CB_CACHE_HARDWARE_CRC 1
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#include <nmmintrin.h>
#endif

#include "database/sqlite.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/file_lock.hpp"
#include "core/fs.hpp"
#include "core/io.hpp"
#include "core/log.hpp"
#include "core/text.hpp"

namespace cb::cache {

namespace stdfs = std::filesystem;
using base::sqlite::Database;
using base::sqlite::Row;
using base::sqlite::Value;

namespace {

constexpr std::uint32_t kEnvelopeMagic = 0x31564243;               // "CBV1"
constexpr std::size_t kEnvelopeBytes = 16;                         // magic, schema, length, crc32
constexpr std::uint64_t kCheckEvery = std::uint64_t{32} << 20;     // bytes a process writes between looks at the cap
constexpr std::int64_t kTouchSeconds = 3600;                       // a result's time of use is renewed at most this often
constexpr const char* kDropped = "_dropped";                       // where what is going waits for its deletion
constexpr const char* kDbExtension = ".cbc";
// The files of the earlier implementation: state/cache/<kind>/<generation>.sqlite, one table entry(k, v, used). Their
// generation names are that code's (a digest of its own revision values), which only that code can compute.
constexpr const char* kLegacyExtension = ".sqlite";
constexpr const char* kHolding = "_holding.lock";                   // held by the process that brings a scope under its cap
constexpr std::int64_t kLogKept = std::int64_t{32} << 20;          // a write-ahead log is cut back to this when it is started again
constexpr std::size_t kOldestPerFile = 100000;
constexpr std::size_t kDeletedAtOnce = 10000;
constexpr int kHoldRounds = 16;

// The kinds the assemblers and compilers fill: pure functions of inputs their keys name by content, kept in the
// build cache every checkout shares.
constexpr std::string_view kSharedKinds[] = {"wasm16", "objects", "never_set", "masm", "assembled16", "omf_publics"};

std::int64_t now_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::int64_t mtime_seconds(const stdfs::path& p, std::error_code& ec) {
    const auto t = cb::fs::last_write_time(p, ec);
    if (ec) return 0;
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch())
        .count();
}

bool is_sidecar(const std::string& name) {
    return name.ends_with("-wal") || name.ends_with("-shm") || name.ends_with("-journal");
}

// "g123abc.cbc" -> "g123abc": a generation's name is what comes before the first dot.
std::string generation_stem(const std::string& name) { return name.substr(0, name.find('.')); }

// "g1.sqlite-wal" -> "g1.sqlite": a database's own name, without its sidecars.
std::string without_sidecar(const std::string& name) {
    for (const char* suffix : {"-wal", "-shm", "-journal"})
        if (name.ends_with(suffix)) return name.substr(0, name.size() - std::string_view(suffix).size());
    return name;
}

bool is_legacy_name(const std::string& name) { return without_sidecar(name).ends_with(kLegacyExtension); }

// One generation of a kind as it is kept: the earlier implementation's (.sqlite) or ours (.cbc file or folder), and its name.
using Group = std::pair<bool, std::string>;   // the earlier implementation's?, generation name
Group group_of(const std::string& name) { return {is_legacy_name(name), generation_stem(name)}; }

// Size of a file (with its write-ahead log and shared-memory sidecars) or of a whole tree; unreadable parts count 0.
std::uint64_t size_of(const stdfs::path& p) {
    std::error_code ec;
    if (stdfs::is_directory(p, ec)) {
        std::uint64_t total = 0;
        for (stdfs::recursive_directory_iterator it(p, stdfs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            std::error_code e2;
            if (it->is_regular_file(e2)) {
                const std::uintmax_t n = it->file_size(e2);
                if (!e2) total += n;
            }
        }
        return total;
    }
    std::uint64_t total = 0;
    for (const char* suffix : {"", "-wal", "-shm"}) {
        stdfs::path q = p;
        q += suffix;
        const std::uintmax_t n = stdfs::file_size(q, ec);
        if (!ec) total += n;
        ec.clear();
    }
    return total;
}

// What a database file holds, without the room inside it that new results will fill, as its header says (what is still in the log is not seen).
std::uint64_t held_in(const stdfs::path& file) {
    std::array<char, 100> head{};
    std::ifstream in(file, std::ios::binary);
    if (!in.read(head.data(), head.size()) || std::memcmp(head.data(), "SQLite format 3", 16) != 0) return 0;
    const auto big_endian = [&](std::size_t at, std::size_t bytes) {
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < bytes; ++i) v = v << 8 | static_cast<std::uint8_t>(head[at + i]);
        return v;
    };
    const std::uint64_t page = big_endian(16, 2);   // (1: the size that does not fit, 65536)
    const std::uint64_t pages = big_endian(28, 4), free = big_endian(36, 4);
    return (page == 1 ? 65536 : page) * (pages - std::min(pages, free));
}

void remove_quietly(const stdfs::path& p) {
    try {
        fs::remove_tree(p);
    } catch (const IoError&) {
        // in use by another process: it goes the next time
    }
}

// What is in a kind's folder that `keep` does not say to keep: moved aside at once (another process opening the kind finds
// them gone), then deleted. A database's sidecars go with it.
template <class Keep>
void move_aside_unless(const stdfs::path& state_dir, const stdfs::path& kind_dir, Keep&& keep) {
    static std::atomic<std::uint64_t> counter{0};
    std::error_code ec;
    std::vector<stdfs::path> entries;
    for (const auto& e : stdfs::directory_iterator(kind_dir, ec)) entries.push_back(e.path());
    for (const stdfs::path& entry : entries) {
        if (keep(fs::to_text(entry.filename()))) continue;
        const stdfs::path aside =
            state_dir / kDropped / std::format("{}-{}-{}", fs::process_id(), now_seconds(), counter.fetch_add(1));
        std::error_code e2;
        stdfs::create_directories(aside.parent_path(), e2);
        stdfs::rename(entry, aside, e2);
        if (e2) continue;   // in use by a process of other code: next time
        remove_quietly(aside);
    }
}

// Every generation of ours in a kind's folder but `generation`. Files of the earlier implementation are not ours to drop here: its
// generation names are not ours to compute (prune keeps the newest of them, the cap evicts the rest).
void drop_other_generations(const stdfs::path& state_dir, const stdfs::path& kind_dir, const std::string& generation) {
    move_aside_unless(state_dir, kind_dir, [&](const std::string& name) {
        return is_legacy_name(name) || generation_stem(name) == generation;
    });
}

}  // namespace

// CRC-32C (Castagnoli) of the payload: the checksum of the envelope. The CPU's crc32 instruction does eight bytes a step
// where it exists (every x64 machine of the last decade); the table-driven fallback gives the same value.
std::uint32_t entry_checksum_portable(ByteView data) {
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) != 0 ? (c >> 1) ^ 0x82F63B78u : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::uint8_t b : data) crc = table[(crc ^ b) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

#ifdef CB_CACHE_HARDWARE_CRC
// The crc32 instruction's loop. GCC and Clang compile SSE4.2 code only in a function marked for it; MSVC in any.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("sse4.2")))
#endif
static std::uint32_t entry_checksum_sse42(ByteView data) {
    std::uint64_t crc = 0xFFFFFFFFu;
    std::size_t i = 0;
    for (; i + 8 <= data.size(); i += 8) {
        std::uint64_t word;
        std::memcpy(&word, data.data() + i, 8);
        crc = _mm_crc32_u64(crc, word);
    }
    for (; i < data.size(); ++i) crc = _mm_crc32_u8(static_cast<std::uint32_t>(crc), data[i]);
    return ~static_cast<std::uint32_t>(crc);
}

#endif

std::uint32_t entry_checksum(ByteView data) {
#ifdef CB_CACHE_HARDWARE_CRC
    static const bool hardware = [] {
#if defined(_MSC_VER)
        int info[4];
        __cpuid(info, 1);
        return (info[2] & (1 << 20)) != 0;   // SSE4.2
#else
        unsigned a = 0, b = 0, c = 0, d = 0;
        return __get_cpuid(1, &a, &b, &c, &d) != 0 && (c & bit_SSE4_2) != 0;
#endif
    }();
    return hardware ? entry_checksum_sse42(data) : entry_checksum_portable(data);
#else
    return entry_checksum_portable(data);
#endif
}

namespace {

// A cache file's contents as the envelope the writer made of them: nullopt if it is not ours, is of another schema,
// or is damaged.
std::optional<Bytes> open_envelope(Bytes&& stored, std::uint32_t schema) {
    if (stored.size() < kEnvelopeBytes) return std::nullopt;
    {
        io::ByteReader r(stored, "cache entry");
        if (r.u32() != kEnvelopeMagic) return std::nullopt;
        if (r.u32() != schema) return std::nullopt;
        const std::uint32_t length = r.u32();
        const std::uint32_t crc = r.u32();
        if (length != r.remaining()) return std::nullopt;
        if (entry_checksum(r.bytes(length)) != crc) return std::nullopt;
    }
    stored.erase(stored.begin(), stored.begin() + kEnvelopeBytes);   // the payload is what is left (no second copy)
    return std::move(stored);
}

Bytes seal_envelope(ByteView payload, std::uint32_t schema) {
    io::ByteWriter w;
    w.u32(kEnvelopeMagic);
    w.u32(schema);
    w.u32(static_cast<std::uint32_t>(payload.size()));
    w.u32(entry_checksum(payload));
    w.bytes(payload);
    return w.take();
}

std::int64_t as_int(const Value& v) {
    const auto* p = std::get_if<std::int64_t>(&v);
    return p != nullptr ? *p : 0;
}

}  // namespace

// ---- the cache -----------------------------------------------------------------------------------------------

struct ResultCache::Kind {
    std::mutex lock;                  // held while its file is read or written: other kinds go on
    KindSpec spec;
    bool opened = false;
    std::string generation;
    std::optional<Database> db;       // empty when the kind's file cannot be used
    stdfs::path folder;               // the generation folder of path() results
    bool folder_ready = false;
    std::atomic<std::uint64_t> found = 0, missed = 0;
    int together = 0;                 // begin_writes not yet ended: what is put is one transaction
    bool begun = false;               // ... and it is open

    // The transaction ends: another process may write, and this one's own second look at the file.
    void settle() {
        if (!std::exchange(begun, false) || !db) return;
        try {
            db->exec("COMMIT");
        } catch (const IoError& e) {   // (only the caching is lost)
            log::debug(std::format("cache: writes together: {}", e.what()));
        }
    }
};

struct ResultCache::Impl {
    // Shared: one result read or written. Alone: what looks at every kind (the cap, the lists, closing).
    std::shared_mutex whole;
    std::mutex names;                 // finding a kind, or adding it
    std::map<std::string, Kind, std::less<>> kinds;
    std::atomic<std::uint64_t> written = 0;   // bytes written since the cap was looked at
    std::atomic<bool> looked = false;         // has the cap been looked at in this process yet?

    // `whole` held alone, for what looks at the files of every kind through a connection of its own: no transaction is left open.
    std::unique_lock<std::shared_mutex> alone() {
        std::unique_lock lock(whole);
        for (auto& [name, kind] : kinds) kind.settle();
        return lock;
    }

    Kind& kind(std::string_view name) {
        const std::lock_guard lock(names);
        const auto it = kinds.find(name);
        return it != kinds.end() ? it->second : kinds[std::string(name)];
    }
};

ResultCache::ResultCache(Config config) : config_(std::move(config)), impl_(std::make_unique<Impl>()) {
    for (std::string_view kind : kSharedKinds) impl_->kinds[std::string(kind)].spec.scope = Scope::Shared;
}

ResultCache::~ResultCache() { close(); }

void ResultCache::declare_kind(std::string_view kind, KindSpec spec) {
    const std::unique_lock lock(impl_->whole);
    Kind& declared = impl_->kind(kind);
    if (declared.opened) return;   // already in use in this process
    declared.spec = std::move(spec);
}

namespace {

stdfs::path root_of(const Config& c, Scope s) { return s == Scope::Shared ? c.shared_dir : c.state_dir; }

// The generation's name: "g" and a short digest of the text the kind's owner gave, or "g0" for no text.
std::string generation_name(const std::string& text) {
    if (text.empty()) return "g0";
    return "g" + crypto::to_hex(crypto::sha1(as_bytes(text))).substr(0, 12);
}

// Open (creating if need be) a cache file and make it ours: the format version is checked, and a file of another
// format is replaced.
Database open_cache_file(const stdfs::path& file) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        Database db = Database::open(file);
        const std::vector<Row> version = db.query("PRAGMA user_version");
        const std::int64_t v = version.empty() || version[0].empty() ? 0 : as_int(version[0][0]);
        if (v == kFormatVersion) {
            db.exec("PRAGMA synchronous=NORMAL");
            db.query(std::format("PRAGMA journal_size_limit={}", kLogKept));
            return db;
        }
        if (v == 0) {
            const std::vector<Row> tables = db.query("SELECT name FROM sqlite_master WHERE name='entry'");
            if (tables.empty()) {
                db.exec("PRAGMA page_size=16384");           // (a result is some 20 KB: a quarter of the writes of 4 KB pages)
                db.exec("PRAGMA auto_vacuum=INCREMENTAL");   // (a new file only: rows deleted give the space back)
                db.share();                                  // (workers read while one writes)
                db.exec("PRAGMA synchronous=NORMAL");
                // The time of use is a table of its own: renewing it must not rewrite a big result.
                db.exec("CREATE TABLE entry(k TEXT PRIMARY KEY, v BLOB)");
                db.exec("CREATE TABLE usage(k TEXT PRIMARY KEY, used INTEGER) WITHOUT ROWID");
                db.exec("CREATE INDEX usage_used ON usage(used)");
                // An entry written (or replaced) is used now; an entry deleted takes its time of use with it.
                db.exec("CREATE TRIGGER entry_written AFTER INSERT ON entry BEGIN "
                        "INSERT OR REPLACE INTO usage(k, used) VALUES(new.k, unixepoch()); END");
                db.exec("CREATE TRIGGER entry_deleted AFTER DELETE ON entry BEGIN DELETE FROM usage WHERE k = old.k; END");
                db.exec(std::format("PRAGMA user_version={}", kFormatVersion));
                return db;
            }
        }
        // Another format (or an older cache with the right table but no version): not ours to read.
        db = Database::open(":memory:");   // release the file
        remove_quietly(file);
        for (const char* suffix : {"-wal", "-shm"}) {
            stdfs::path sidecar = file;
            sidecar += suffix;
            remove_quietly(sidecar);
        }
    }
    throw IoError(file, 0, "cannot create a cache file");
}

}  // namespace

// (its lock is held)
void ResultCache::open_kind(std::string_view name, Kind& kind) {
    if (kind.opened) return;
    kind.opened = true;
    kind.generation = generation_name(kind.spec.generation);
    const stdfs::path dir = root_of(config_, kind.spec.scope) / std::string(name);
    try {
        if (kind.spec.scope == Scope::State) drop_other_generations(config_.state_dir, dir, kind.generation);
        fs::make_dirs(dir);
        kind.db.emplace(open_cache_file(dir / (kind.generation + kDbExtension)));
    } catch (const Error& e) {
        log::debug(std::format("cache: kind {} unavailable: {}", name, e.what()));
        kind.db.reset();
    }
}

std::optional<Bytes> ResultCache::get(std::string_view kind_name, std::string_view key, std::uint32_t schema) {
    if (config_.disabled) return std::nullopt;
    const std::shared_lock whole(impl_->whole);
    Kind& kind = impl_->kind(kind_name);
    std::optional<Bytes> result;
    std::int64_t used = 0;
    {
        const std::lock_guard lock(kind.lock);
        open_kind(kind_name, kind);
        if (kind.db) {
            try {
                std::vector<Row> rows = kind.db->query("SELECT e.v, u.used FROM entry e LEFT JOIN usage u ON u.k = e.k WHERE e.k=?",
                                                       {Value(std::string(key))});
                if (!rows.empty()) {
                    if (auto* stored = std::get_if<Bytes>(&rows[0][0])) result = std::move(*stored);
                    used = as_int(rows[0][1]);
                }
            } catch (const IoError& e) {
                log::debug(std::format("cache: get {}: {}", kind_name, e.what()));
            }
        }
    }
    if (result) result = open_envelope(std::move(*result), schema);   // (checked with no lock held)
    if (const std::int64_t now = now_seconds(); result && used < now - kTouchSeconds) {   // (used again: the last to go under the cap)
        const std::lock_guard lock(kind.lock);
        try {
            if (kind.db) kind.db->exec("INSERT OR REPLACE INTO usage(k, used) VALUES(?,?)", {Value(std::string(key)), Value(now)});
        } catch (const IoError& e) {
            log::debug(std::format("cache: get {}: {}", kind_name, e.what()));
        }
    }
    (result ? kind.found : kind.missed) += 1;
    return result;
}

void ResultCache::put(std::string_view kind_name, std::string_view key, ByteView data, std::uint32_t schema) {
    if (config_.disabled) return;
    {
        Bytes sealed = seal_envelope(data, schema);
        const std::shared_lock whole(impl_->whole);
        Kind& kind = impl_->kind(kind_name);
        const std::lock_guard lock(kind.lock);
        open_kind(kind_name, kind);
        if (!kind.db) return;
        try {
            if (kind.together > 0 && !kind.begun) {
                kind.db->exec("BEGIN IMMEDIATE");
                kind.begun = true;
            }
            // one statement, one transaction (between begin_writes and end_writes all of them are one): a trigger of the file's makes the
            // entry's time of use
            kind.db->exec("INSERT OR REPLACE INTO entry(k, v) VALUES(?,?)", {Value(std::string(key)), Value(std::move(sealed))});
        } catch (const IoError& e) {   // (one that loses the lock is made again next time)
            log::debug(std::format("cache: put {}: {}", kind_name, e.what()));
            return;
        }
    }
    const std::uint64_t written = impl_->written += data.size() + key.size();
    if (written < kCheckEvery && impl_->looked) return;
    impl_->written = 0;
    impl_->looked = true;
    hold_as_written();
}

void ResultCache::begin_writes(std::string_view kind_name) {
    if (config_.disabled) return;
    const std::shared_lock whole(impl_->whole);
    Kind& kind = impl_->kind(kind_name);
    const std::lock_guard lock(kind.lock);
    ++kind.together;
}

void ResultCache::end_writes(std::string_view kind_name) {
    if (config_.disabled) return;
    const std::shared_lock whole(impl_->whole);
    Kind& kind = impl_->kind(kind_name);
    const std::lock_guard lock(kind.lock);
    if (kind.together > 0 && --kind.together == 0) kind.settle();
}

stdfs::path ResultCache::path(std::string_view kind_name, std::string_view key) {
    const std::shared_lock whole(impl_->whole);
    Kind& kind = impl_->kind(kind_name);
    const std::lock_guard lock(kind.lock);
    if (!kind.folder_ready) {
        const std::string generation = generation_name(kind.spec.generation);
        const stdfs::path dir = root_of(config_, kind.spec.scope) / std::string(kind_name);
        if (kind.spec.scope == Scope::State) drop_other_generations(config_.state_dir, dir, generation);
        kind.folder = dir / generation;
        kind.folder_ready = true;
    }
    return kind.folder / std::string(key.substr(0, 2)) / std::string(key);
}

// ---- the cap -------------------------------------------------------------------------------------------------

namespace {

struct Stored {
    stdfs::path path;
    bool is_db = false;
    bool legacy = false;   // the earlier implementation's file: its table has the time of use in the entry itself
};

// Everything kept on disk under `base`, any generation: kind -> its files and folders.
std::map<std::string, std::vector<Stored>> stored_under(const stdfs::path& base) {
    std::map<std::string, std::vector<Stored>> out;
    std::error_code ec;
    if (!stdfs::is_directory(base, ec)) return out;
    std::vector<stdfs::path> kinds;
    for (const auto& e : stdfs::directory_iterator(base, ec)) kinds.push_back(e.path());
    std::sort(kinds.begin(), kinds.end());
    for (const stdfs::path& kind_dir : kinds) {
        const std::string kind = fs::to_text(kind_dir.filename());
        if (kind == kDropped || !stdfs::is_directory(kind_dir, ec)) continue;
        std::vector<stdfs::path> entries;
        for (const auto& e : stdfs::directory_iterator(kind_dir, ec)) entries.push_back(e.path());
        std::sort(entries.begin(), entries.end());
        for (const stdfs::path& p : entries) {
            const std::string name = fs::to_text(p.filename());
            if (is_sidecar(name)) continue;
            const bool legacy = name.ends_with(kLegacyExtension);
            out[kind].push_back({p, legacy || name.ends_with(kDbExtension), legacy});
        }
        out[kind];   // a kind with nothing in it still shows
    }
    return out;
}

// `held`: what counts of a database's file (none: all of it, and its log).
std::uint64_t total_size(const stdfs::path& base, const std::function<std::uint64_t(const stdfs::path&)>& held = nullptr) {
    std::uint64_t total = 0;
    for (const auto& [kind, entries] : stored_under(base)) {
        for (const Stored& s : entries) total += held && s.is_db && !s.legacy ? held(s.path) : size_of(s.path);
    }
    std::error_code ec;
    if (stdfs::is_directory(base / kDropped, ec)) total += size_of(base / kDropped);
    return total;
}

// When a generation was last written to: the newest of its file, its log, or (a folder) itself and what is directly in it.
std::int64_t last_written(const Stored& s) {
    std::error_code ec;
    std::int64_t newest = mtime_seconds(s.path, ec);
    if (s.is_db) {
        stdfs::path log = s.path;
        log += "-wal";
        std::error_code e2;
        // (a log with nothing in it is only what opening the file made: not a write)
        if (stdfs::file_size(log, e2) > 0 && !e2) newest = std::max(newest, mtime_seconds(log, e2));
    } else {
        for (const auto& e : stdfs::directory_iterator(s.path, ec)) {
            std::error_code e2;
            newest = std::max(newest, mtime_seconds(e.path(), e2));
        }
    }
    return newest;
}

// Which generations of a kind the cache of now keeps. Ours, when the kind's owner is known (`native_generation`): the one
// it names. Otherwise (no owner, or the earlier implementation's files, whose generation only that code can name) the one written to
// most recently, of each format: what the code of now writes is what was written last.
std::set<Group> kept_generations(const std::vector<Stored>& entries, const std::optional<std::string>& native_generation) {
    std::set<Group> kept;
    std::map<Group, std::int64_t> written;
    for (const Stored& s : entries) {
        const Group g = group_of(fs::to_text(s.path.filename()));
        if (!g.first && native_generation) {
            if (g.second == *native_generation) kept.insert(g);
            continue;
        }
        std::int64_t& t = written[g];
        t = std::max(t, last_written(s));
    }
    std::map<bool, std::pair<std::int64_t, std::string>> newest;   // per format: when, which
    for (const auto& [g, t] : written) {
        auto& n = newest[g.first];
        if (n.second.empty() || t >= n.first) n = {t, g.second};
    }
    for (const auto& [legacy, n] : newest) kept.insert({legacy, n.second});
    return kept;
}

struct OldEntry {
    std::int64_t used;
    std::uint64_t size;
    const stdfs::path* db; // null for a file
    std::int64_t row_id;   // the row of a database entry
    stdfs::path file;      // the file of a path() result
};

}  // namespace

std::uint64_t ResultCache::hold(std::optional<std::uint64_t> state_cap) { return hold_scopes(state_cap, false); }

void ResultCache::hold_as_written() { hold_scopes(std::nullopt, true); }

std::uint64_t ResultCache::hold_scopes(std::optional<std::uint64_t> state_cap, bool as_written) {
    std::uint64_t freed = 0;
    const std::pair<stdfs::path, std::uint64_t> scopes[] = {{config_.state_dir, state_cap.value_or(config_.max_bytes)},
                                                           {config_.shared_dir, config_.shared_max_bytes}};
    const auto lock = impl_->alone();
    // A connection to a cache file: this process's own when it has one open, else a new one.
    auto with_db = [&](const stdfs::path& file, auto&& fn) {
        for (auto& [name, kind] : impl_->kinds) {
            if (kind.db && fs::same_path(kind.db->path(), file)) return fn(*kind.db);
        }
        Database db = Database::open(file);
        return fn(db);
    };
    auto shrink = [&](const stdfs::path& file) {   // the free pages cut off the file, the log folded in and emptied
        try {
            with_db(file, [](Database& db) {
                db.query("PRAGMA incremental_vacuum");
                db.query("PRAGMA wal_checkpoint(TRUNCATE)");
                return 0;
            });
        } catch (const IoError&) {
        }
    };
    const auto held_now = [&](const stdfs::path& file) -> std::uint64_t {   // (with what the log says)
        try {
            return with_db(file, [](Database& db) {
                const auto number = [&](const char* pragma) { return as_int(db.query(pragma).at(0).at(0)); };
                return static_cast<std::uint64_t>((number("PRAGMA page_count") - number("PRAGMA freelist_count")) * number("PRAGMA page_size"));
            });
        } catch (const IoError&) {
            return 0;
        }
    };
    const auto size_now = [&](const stdfs::path& base) { return as_written ? total_size(base, held_now) : total_size(base); };
    for (const auto& [base, cap] : scopes) {
        if (base.empty()) continue;
        std::optional<file_lock::FileLock> holding;
        if (as_written) {   // (a look at the files' headers, as a rule all there is to it)
            if (total_size(base, held_in) <= cap) continue;
            holding = file_lock::try_acquire(base / kHolding);
            if (!holding) continue;
        }
        bool shrunk = as_written;
        for (int round = 0; round < kHoldRounds; ++round) {
            const std::uint64_t total = size_now(base);
            // (as results are written the second round goes on to four fifths: the first may not have reached it)
            if (total <= (as_written && round > 0 ? cap / 5 * 4 + cap / 100 : cap)) break;
            const auto stores = stored_under(base);
            if (!shrunk) {   // (the logs folded in first: they may be most of it)
                for (const auto& [kind, entries] : stores)
                    for (const Stored& s : entries)
                        if (s.is_db) shrink(s.path);
                shrunk = true;
                continue;
            }
            // The results used longest ago.
            std::vector<OldEntry> olds;
            for (const auto& [kind, entries] : stores) {
                for (const Stored& s : entries) {
                    if (s.is_db) {
                        try {
                            with_db(s.path, [&](Database& db) {
                                const char* oldest =
                                    s.legacy ? "SELECT rowid, used, length(k) + length(v) FROM entry ORDER BY used LIMIT ?"
                                             : "SELECT e.rowid, u.used, length(e.k) + length(e.v) FROM usage u "
                                               "JOIN entry e ON e.k = u.k ORDER BY u.used LIMIT ?";
                                for (const Row& r : db.query(oldest, {Value(static_cast<std::int64_t>(kOldestPerFile))}))
                                    olds.push_back({as_int(r[1]), static_cast<std::uint64_t>(as_int(r[2])), &s.path, as_int(r[0]), {}});
                                return 0;
                            });
                        } catch (const IoError&) {
                        }
                    } else {
                        std::error_code ec;
                        for (stdfs::recursive_directory_iterator it(s.path, ec), end; !ec && it != end; it.increment(ec)) {
                            std::error_code e2;
                            if (!it->is_regular_file(e2)) continue;
                            const std::uintmax_t n = it->file_size(e2);
                            const std::int64_t t = mtime_seconds(it->path(), e2);
                            if (!e2) olds.push_back({t, n, nullptr, 0, it->path()});
                        }
                    }
                }
            }
            std::stable_sort(olds.begin(), olds.end(), [](const OldEntry& a, const OldEntry& b) { return a.used < b.used; });
            const std::uint64_t need = total - static_cast<std::uint64_t>(static_cast<double>(cap) * 0.8);
            std::uint64_t got = 0;
            std::map<stdfs::path, std::vector<std::int64_t>> rows_gone;
            std::vector<stdfs::path> files_gone;
            for (const OldEntry& o : olds) {
                if (got >= need) break;
                if (o.db == nullptr) files_gone.push_back(o.file);
                else rows_gone[*o.db].push_back(o.row_id);
                got += o.size;
            }
            if (got == 0) break;
            for (const stdfs::path& f : files_gone) remove_quietly(f);
            for (auto& [file, ids] : rows_gone) {
                std::sort(ids.begin(), ids.end());   // (in the order they lie in the file)
                try {
                    with_db(file, [&](Database& db) {
                        for (std::size_t at = 0; at < ids.size(); at += kDeletedAtOnce) {   // (whoever writes meanwhile waits for one part only)
                            Database::Transaction tx(db);
                            for (std::size_t i = at; i < std::min(ids.size(), at + kDeletedAtOnce); ++i) {
                                db.exec("DELETE FROM entry WHERE rowid=?", {Value(ids[i])});   // (its time of use goes by trigger)
                            }
                            tx.commit();
                        }
                        return 0;
                    });
                } catch (const IoError&) {
                    continue;
                }
                if (!as_written) shrink(file);
            }
            freed += got;
        }
    }
    return freed;
}

// ---- seeing and emptying it ----------------------------------------------------------------------------------

std::map<std::string, HitCount> ResultCache::counts() const {
    const auto lock = impl_->alone();
    std::map<std::string, HitCount> out;
    for (const auto& [name, kind] : impl_->kinds)
        if (kind.found != 0 || kind.missed != 0) out[name] = {kind.found, kind.missed};
    return out;
}

std::vector<KindStats> ResultCache::stats() {
    const auto lock = impl_->alone();
    std::vector<KindStats> out;
    auto count_rows = [&](const stdfs::path& file, bool read_only) -> std::uint64_t {
        for (auto& [name, kind] : impl_->kinds)
            if (kind.db && fs::same_path(kind.db->path(), file)) {
                try {
                    return static_cast<std::uint64_t>(as_int(kind.db->query("SELECT count(*) FROM entry")[0][0]));
                } catch (const IoError&) {
                    return 0;
                }
            }
        try {
            Database db = read_only ? Database::open_readonly(file) : Database::open(file);   // (the build cache is shared with live processes: only looked at)
            return static_cast<std::uint64_t>(as_int(db.query("SELECT count(*) FROM entry")[0][0]));
        } catch (const IoError&) {
            return 0;
        }
    };
    for (Scope scope : {Scope::State, Scope::Shared}) {
        const stdfs::path base = root_of(config_, scope);
        if (base.empty()) continue;
        for (const auto& [kind, entries] : stored_under(base)) {
            auto declared = impl_->kinds.find(kind);
            // The state folder lists everything in it (the earlier cache kept the build cache's kinds there too, and they
            // weigh the same); the build cache lists the kinds declared to belong in it.
            const bool owned = declared != impl_->kinds.end() && declared->second.spec.scope == scope;
            if (scope == Scope::Shared && !owned) continue;
            const std::optional<std::string> generation =
                owned ? std::optional<std::string>(generation_name(declared->second.spec.generation)) : std::nullopt;
            const std::set<Group> now = kept_generations(entries, generation);
            KindStats s;
            s.kind = kind;
            s.scope = scope;
            for (const Stored& e : entries) {
                const std::string name = fs::to_text(e.path.filename());
                s.generations.push_back(generation_stem(name));
                s.of_now.push_back(now.contains(group_of(name)));
                if (e.is_db) {
                    s.results += count_rows(e.path, scope == Scope::Shared);   // (counted before sized: closing the file folds its log in, and the listing says what is left)
                } else {
                    std::error_code ec;
                    for (stdfs::recursive_directory_iterator it(e.path, ec), end; !ec && it != end; it.increment(ec)) {
                        std::error_code e2;
                        if (it->is_regular_file(e2)) s.results += 1;
                    }
                }
                s.bytes += size_of(e.path);
            }
            if (owned) s.current = generation;
            out.push_back(std::move(s));
        }
    }
    return out;
}

std::vector<Dropped> ResultCache::prune() {
    std::vector<Dropped> dropped;
    {
        const auto lock = impl_->alone();
        for (const auto& [kind, entries] : stored_under(config_.state_dir)) {
            auto declared = impl_->kinds.find(kind);
            const bool owned = declared != impl_->kinds.end() && declared->second.spec.scope == Scope::State;
            const std::set<Group> kept = kept_generations(
                entries, owned ? std::optional<std::string>(generation_name(declared->second.spec.generation)) : std::nullopt);
            Dropped d{kind, {}};
            for (const Stored& s : entries) {
                const std::string name = fs::to_text(s.path.filename());
                if (!kept.contains(group_of(name))) d.generations.push_back(name);
            }
            if (d.generations.empty()) continue;
            if (declared != impl_->kinds.end()) {
                Kind& k = declared->second;
                if (k.opened && k.db) {   // close before its files move
                    k.db.reset();
                    k.opened = false;
                }
                k.folder_ready = false;
            }
            move_aside_unless(config_.state_dir, config_.state_dir / kind,
                              [&](const std::string& name) { return kept.contains(group_of(name)); });
            dropped.push_back(std::move(d));
        }
        remove_quietly(config_.state_dir / kDropped);
    }
    hold();
    return dropped;
}

void ResultCache::close() {
    const auto lock = impl_->alone();
    for (auto& [name, kind] : impl_->kinds) {
        kind.db.reset();
        kind.opened = false;
        kind.folder_ready = false;
    }
}

std::uint64_t ResultCache::clear() {
    close();
    const auto lock = impl_->alone();
    const std::uint64_t total = total_size(config_.state_dir);
    std::error_code ec;
    std::vector<stdfs::path> entries;
    for (const auto& e : stdfs::directory_iterator(config_.state_dir, ec)) entries.push_back(e.path());
    for (const stdfs::path& p : entries) remove_quietly(p);
    return total;
}

}  // namespace cb::cache
