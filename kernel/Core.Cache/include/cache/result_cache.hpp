// cache/result_cache.hpp -- never do the same work twice: results kept on disk by what they were made from. Inside the kernel: programs
// reach it through Core.dll's Cc functions (CbCache.h), as base/cache.hpp does for them.
//
// A compiler given the same source and flags gives the same object file; the decompiler given the same bytes gives
// the same C. Both take most of the time of every run, and most of what a run is given is what the run before was
// given. So the result is filed under a hash of everything it depends on -- the tool (its name, size and date, or
// its bytes), its options, its input -- and looked up before the tool is started. Nothing is ever stale: a
// different input is a different name.
//
// But a name no one asks for again is never asked for again, and kept for ever it is only weight. So the cache
// looks after its own size, by two rules:
//
//   GENERATIONS  every kind of result is made by some version of the code, and the owner of the kind says which
//                (KindSpec::generation: any text that changes when the code does -- a revision constant, a build
//                id). Results of different generations are kept in different files, and the first time a kind is
//                used in a process the files of every other generation go: the code of now can never ask for them.
//   THE CAP      all the caches of one scope together are held under `Config::max_bytes`. As results are written,
//                past the cap the ones used longest ago go first, from any kind, until four fifths of it is used.
//                One process does it at a time (<root>/_holding.lock), the others go on. What goes leaves room inside its file,
//                which new results fill: only hold() asked for by name gives the room back to the disk.
//
// SCOPES       a State kind lives in the state folder (<state>/cache). A Shared kind -- what an assembler or a
//              compiler made of its inputs, named by the bytes of the tools and files that went in (tool_bytes_id,
//              files_bytes_id), never by a path or a date -- lives in the build cache every checkout shares. Shared
//              kinds are never dropped by generation (another checkout may run other code), only by the cap.
//
// FORMAT       a kind is one SQLite file, <root>/<kind>/<generation>.cbc: a table entry(k, v) whose values are
//              wrapped in a small envelope (magic, the writer's schema number, length, CRC-32C), a table usage(k, used)
//              holding when each was last used (apart, so that renewing it never rewrites a result; triggers keep it in step
//              with entry), and
//              PRAGMA user_version = kFormatVersion. An entry whose envelope is wrong, whose schema is not the
//              reader's, or whose checksum fails is simply a miss; a file of another format version is replaced.
//              The earlier implementation's files (<kind>/<generation>.sqlite, entry(k, v, used)) are understood too -- listed,
//              counted, held under the cap, pruned (the newest generation stays), cleared -- and never read or rewritten
//              as results: a switch from one implementation to the other costs only the results.
//              A kind whose results are files a tool writes itself (path()) has a folder,
//              <root>/<kind>/<generation>/<first two key characters>/<key>, instead. Nothing older than this format
//              is read: a cache the earlier implementation wrote is a cache that is rebuilt. Deleting the folder costs time and
//              nothing else. `Config::disabled` (CB_NO_CACHE=1) turns every lookup into a miss and keeps nothing.
//
// One ResultCache is thread-safe and meant to be shared by every worker of a process.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"

namespace cb::cache {

inline constexpr std::uint32_t kFormatVersion = 1;                        // PRAGMA user_version of a cache file
inline constexpr std::uint64_t kGiB = std::uint64_t{1} << 30;
inline constexpr std::uint64_t kDefaultMaxBytes = 2 * kGiB;               // state caches together
inline constexpr std::uint64_t kDefaultSharedMaxBytes = 6 * kGiB;         // the shared build cache

// ---- the envelope's checksum ---------------------------------------------------------------------------------

// CRC-32C of an entry's payload (the value of "123456789" is 0xE3069283). entry_checksum uses the CPU's crc32
// instruction where there is one; the portable form is the table-driven one and gives the same value.
std::uint32_t entry_checksum(ByteView data);
std::uint32_t entry_checksum_portable(ByteView data);

enum class Scope { State, Shared };

struct Config {
    std::filesystem::path state_dir;                          // where State kinds are kept (<state>/cache)
    std::filesystem::path shared_dir;                         // the shared build cache
    std::uint64_t max_bytes = kDefaultMaxBytes;               // cap on everything under state_dir
    std::uint64_t shared_max_bytes = kDefaultSharedMaxBytes;  // cap on everything under shared_dir
    bool disabled = false;                                    // every lookup misses, nothing is kept
};

struct KindSpec {
    Scope scope = Scope::State;
    // Text that changes whenever the code that makes this kind's results changes; empty: one generation.
    std::string generation;
};

// ---- seeing it -----------------------------------------------------------------------------------------------

struct HitCount {
    std::uint64_t found = 0;
    std::uint64_t missed = 0;
};

struct KindStats {
    std::string kind;
    Scope scope = Scope::State;
    std::uint64_t bytes = 0;                    // on disk, every generation
    std::uint64_t results = 0;
    std::vector<std::string> generations;       // on disk
    std::optional<std::string> current;         // the generation of now, if the kind is declared
    // Parallel to `generations`: is it kept by prune (the generation of now)? For a declared kind that is `current`; for a kind
    // nobody declared, and for the earlier implementation's files, the one written to most recently.
    std::vector<bool> of_now;
};

struct Dropped {
    std::string kind;
    std::vector<std::string> generations;
};

class ResultCache {
public:
    explicit ResultCache(Config config);
    ResultCache(const ResultCache&) = delete;
    ResultCache& operator=(const ResultCache&) = delete;
    ~ResultCache();

    // Say who makes a kind and how it is kept. Kinds never declared are State kinds with one generation. Must come
    // before the kind's first use in this process (a later declaration of a kind already in use is ignored).
    // The kinds the compilers and assemblers fill are Shared by default: see the constructor.
    void declare_kind(std::string_view kind, KindSpec spec);

    // The result under `key`, or nothing. `schema` is the layout number the writer used (0 for raw bytes).
    std::optional<Bytes> get(std::string_view kind, std::string_view key, std::uint32_t schema = 0);
    // File a result. A failure to write (the lock is lost, the disk is full) loses only the caching.
    void put(std::string_view kind, std::string_view key, ByteView data, std::uint32_t schema = 0);

    // Results of one kind put between the two are written in one go (one transaction of its file): for many put one after the other, with
    // nothing slow between them, for another process that writes the kind waits meanwhile. They may be nested, and any thread's results join.
    void begin_writes(std::string_view kind);
    void end_writes(std::string_view kind);

    // Where the result filed under `key` is, for a tool that writes its own file (the folder is made when the file
    // is). Such files count toward the cap too; call hold() after writing.
    std::filesystem::path path(std::string_view kind, std::string_view key);

    // Bring each scope back under its cap: past it, the results used longest ago go first, from any kind, until
    // four fifths of it is used. Returns the bytes freed (as the entries counted them). `state_cap` replaces the
    // state folder's cap for this call.
    std::uint64_t hold(std::optional<std::uint64_t> state_cap = std::nullopt);

    // The same as results are written: nothing where another process does it now, and the room made stays in the files for new results.
    void hold_as_written();

    // Found/missed lookups per kind in this process, for a run's summary.
    std::map<std::string, HitCount> counts() const;
    // What is on disk now, kind by kind (State scope, then Shared).
    std::vector<KindStats> stats();
    // Every declared State kind back to its generation of now, and the cap held. Returns what was dropped.
    std::vector<Dropped> prune();
    // Everything kept in the state folder, gone. Returns bytes freed.
    std::uint64_t clear();
    // Close the open files (and forget the folders of path()).
    void close();

private:
    struct Kind;
    struct Impl;
    void open_kind(std::string_view name, Kind& kind);
    std::uint64_t hold_scopes(std::optional<std::uint64_t> state_cap, bool as_written);
    Config config_;
    std::unique_ptr<Impl> impl_;
};

}  // namespace cb::cache
