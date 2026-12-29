// base/cache.cpp -- see cache.hpp. The results are the kernel's (CbCache.h); the keys are made here.
#include "base/cache.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <tuple>

#include "CbCache.h"
#include "base/kernel.hpp"
#include "core/crypto.hpp"
#include "core/env.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/text.hpp"

namespace cb::base::cache {

namespace stdfs = std::filesystem;

namespace {

std::int64_t mtime_seconds(const stdfs::path& p, std::error_code& ec) {
    const auto t = cb::fs::last_write_time(p, ec);
    if (ec) return 0;
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::clock_cast<std::chrono::system_clock>(t).time_since_epoch())
        .count();
}

std::string lower_name(const stdfs::path& p) { return text::lower(fs::to_text(p.filename())); }

std::string format_size(std::uint64_t n) {
    if (n >= kGiB) return std::format("{:.2f} GB", static_cast<double>(n) / static_cast<double>(kGiB));
    return std::format("{:.1f} MB", static_cast<double>(n) / static_cast<double>(1 << 20));
}

// The kernel's functions for a cache; every one null when there is no kernel.
struct Calls {
    decltype(&CcOpenCache) open = nullptr;
    decltype(&CcDeclareKind) declare = nullptr;
    decltype(&CcReadResult) read = nullptr;
    decltype(&CcWriteResult) write = nullptr;
    decltype(&CcBeginWrites) begin_writes = nullptr;
    decltype(&CcEndWrites) end_writes = nullptr;
    decltype(&CcQueryResultPath) path = nullptr;
    decltype(&CcHoldLimit) hold = nullptr;
    decltype(&CcEnumerateKinds) kinds = nullptr;
    decltype(&CcEnumerateLookups) lookups = nullptr;
    decltype(&CcPruneCache) prune = nullptr;
    decltype(&CcClearCache) clear = nullptr;
    decltype(&CcCloseFiles) close_files = nullptr;
    decltype(&ObCloseHandle) close = nullptr;
};

const Calls& calls() {
    static const Calls found = [] {
        Calls c;
        const DynLib* core = kernel::core();
        if (core == nullptr) {
            log::debug("cache: no kernel beside this program: nothing is kept");
            return c;
        }
        c.open = core->function<decltype(&CcOpenCache)>("CcOpenCache");
        c.declare = core->function<decltype(&CcDeclareKind)>("CcDeclareKind");
        c.read = core->function<decltype(&CcReadResult)>("CcReadResult");
        c.write = core->function<decltype(&CcWriteResult)>("CcWriteResult");
        c.begin_writes = core->function<decltype(&CcBeginWrites)>("CcBeginWrites");
        c.end_writes = core->function<decltype(&CcEndWrites)>("CcEndWrites");
        c.path = core->function<decltype(&CcQueryResultPath)>("CcQueryResultPath");
        c.hold = core->function<decltype(&CcHoldLimit)>("CcHoldLimit");
        c.kinds = core->function<decltype(&CcEnumerateKinds)>("CcEnumerateKinds");
        c.lookups = core->function<decltype(&CcEnumerateLookups)>("CcEnumerateLookups");
        c.prune = core->function<decltype(&CcPruneCache)>("CcPruneCache");
        c.clear = core->function<decltype(&CcClearCache)>("CcClearCache");
        c.close_files = core->function<decltype(&CcCloseFiles)>("CcCloseFiles");
        c.close = core->function<decltype(&ObCloseHandle)>("ObCloseHandle");
        return c;
    }();
    return found;
}

// What a routine of the kernel's makes of each kind it is told of.
template <class Each>
void each_kind(CbStatus(CB_CALL* list)(CbHandle, CbCacheKindRoutine, void*), CbHandle cache, Each each) {
    list(cache, [](void* context, const CbCacheKindInfo* kind) { (*static_cast<Each*>(context))(*kind); }, &each);
}

}  // namespace

// ---- keys ----------------------------------------------------------------------------------------------------

KeyPart::KeyPart(double v) : bytes_(text::format_double(v)) {}

KeyPart::KeyPart(const std::vector<std::string>& list) : bytes_(text::join(list, "\x1f")) {}

std::string key(std::span<const KeyPart> parts) {
    std::string buffer;
    for (const KeyPart& p : parts) {
        buffer += std::to_string(p.bytes().size());
        buffer += ':';
        buffer += p.bytes();
    }
    return crypto::to_hex(crypto::sha1(as_bytes(buffer)));
}

std::string key(std::initializer_list<KeyPart> parts) { return key(std::span<const KeyPart>(parts.begin(), parts.size())); }

std::string tool_id(const stdfs::path& tool) {
    const std::string name = lower_name(tool);
    std::error_code ec;
    if (!stdfs::exists(tool, ec)) return name + ":missing";
    const std::uintmax_t size = stdfs::is_regular_file(tool, ec) ? stdfs::file_size(tool, ec) : 0;
    const std::int64_t mtime = mtime_seconds(tool, ec);
    if (ec) return name + ":missing";
    return std::format("{}:{}:{}", name, size, mtime);
}

namespace {

std::uint32_t read_u32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at]) | static_cast<std::uint32_t>(b[at + 1]) << 8 | static_cast<std::uint32_t>(b[at + 2]) << 16 |
           static_cast<std::uint32_t>(b[at + 3]) << 24;
}
std::uint16_t read_u16(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint16_t>(b[at] | b[at + 1] << 8);
}
void zero(std::span<std::uint8_t> b, std::size_t at, std::size_t n) {
    if (at <= b.size() && n <= b.size() - at) std::memset(b.data() + at, 0, n);
}

// The stamps a link writes into a PE, zeroed in place: the COFF header's time, the optional header's checksum, and each
// debug directory entry's time, with the data of a CodeView entry (the PDB's signature and age) and a repro entry. A
// file that is no PE (or is cut short) is left as it is.
void clear_link_stamps(std::span<std::uint8_t> b) {
    if (b.size() < 0x40 || b[0] != 'M' || b[1] != 'Z') return;
    const std::size_t pe = read_u32(b, 0x3c);
    if (pe > b.size() || b.size() - pe < 24 || std::memcmp(b.data() + pe, "PE\0\0", 4) != 0) return;
    const std::size_t coff = pe + 4;
    const std::size_t sections = read_u16(b, coff + 2);
    const std::size_t optional_size = read_u16(b, coff + 16);
    const std::size_t opt = coff + 20;
    zero(b, coff + 4, 4);                                                   // TimeDateStamp
    if (opt + optional_size > b.size() || optional_size < 2) return;
    const std::uint16_t magic = read_u16(b, opt);
    if (magic != 0x10b && magic != 0x20b) return;
    const bool plus = magic == 0x20b;
    if (optional_size < 68) return;
    zero(b, opt + 64, 4);                                                   // CheckSum
    const std::size_t count_at = opt + (plus ? 108 : 92), dirs = opt + (plus ? 112 : 96);
    if (count_at + 4 > opt + optional_size || read_u32(b, count_at) <= 6 || dirs + 7 * 8 > opt + optional_size) return;
    const std::uint32_t debug_rva = read_u32(b, dirs + 6 * 8), debug_size = read_u32(b, dirs + 6 * 8 + 4);
    if (debug_rva == 0 || debug_size == 0) return;
    // the debug directory's place in the file, through the section that holds it
    const std::size_t table = opt + optional_size;
    std::optional<std::size_t> debug_at;
    for (std::size_t i = 0; i < sections && table + (i + 1) * 40 <= b.size(); ++i) {
        const std::size_t sh = table + i * 40;
        const std::uint32_t va = read_u32(b, sh + 12), raw_size = read_u32(b, sh + 16), raw_at = read_u32(b, sh + 20);
        if (debug_rva >= va && debug_rva - va < raw_size) {
            debug_at = static_cast<std::size_t>(raw_at) + (debug_rva - va);
            break;
        }
    }
    if (!debug_at) return;
    for (std::size_t e = *debug_at; e + 28 <= *debug_at + debug_size && e + 28 <= b.size(); e += 28) {
        zero(b, e + 4, 4);                                                  // the entry's TimeDateStamp
        const std::uint32_t type = read_u32(b, e + 12), data_size = read_u32(b, e + 16), data_at = read_u32(b, e + 24);
        if (type == 2 /* CODEVIEW */ && data_size >= 24 && std::memcmp(b.data() + std::min<std::size_t>(data_at, b.size() - 4), "RSDS", 4) == 0)
            zero(b, static_cast<std::size_t>(data_at) + 4, 20);            // the PDB's GUID and age (its path stays)
        else if (type == 16 /* REPRO */) zero(b, data_at, data_size);
    }
}

std::mutex program_ids_lock;
std::map<std::tuple<std::string, std::uint64_t, std::int64_t>, std::string> program_ids;

}  // namespace

std::string program_id(const stdfs::path& tool) {
    const std::string name = lower_name(tool);
    std::error_code ec;
    if (!stdfs::is_regular_file(tool, ec)) return name + ":missing";
    const std::uint64_t size = stdfs::file_size(tool, ec);
    const std::int64_t mtime = cb::fs::last_write_time(tool, ec).time_since_epoch().count();
    if (ec) return name + ":missing";
    const auto memo_key = std::make_tuple(text::lower(fs::to_text(stdfs::absolute(tool).lexically_normal())), size, mtime);
    {
        std::lock_guard hold(program_ids_lock);
        if (const auto it = program_ids.find(memo_key); it != program_ids.end()) return it->second;
    }
    std::string digest;
    try {
        fs::MappedFile mapped(tool);
        const auto view = mapped.view();
        std::vector<std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(view.data()),
                                        reinterpret_cast<const std::uint8_t*>(view.data()) + view.size());
        clear_link_stamps(bytes);
        digest = name + ":" + crypto::to_hex(crypto::sha1(std::span<const std::uint8_t>(bytes)));
    } catch (const IoError&) {
        return name + ":missing";
    }
    std::lock_guard hold(program_ids_lock);
    program_ids[memo_key] = digest;
    return digest;
}

std::string folder_id(const stdfs::path& folder) {
    std::vector<std::string> parts;
    std::error_code ec;
    std::vector<stdfs::path> files;
    for (stdfs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2)) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const stdfs::path& f : files) {
        std::error_code e2;
        const std::uintmax_t size = stdfs::file_size(f, e2);
        const std::int64_t mtime = mtime_seconds(f, e2);
        if (e2) continue;   // vanished while we looked
        parts.push_back(std::format("{}:{}:{}", fs::to_text(f.filename()), size, mtime));
    }
    return key({KeyPart(parts)});
}

bool Config::disabled_by_environment() {
    return env::flag("CB_NO_CACHE");
}

// ---- the cache: the kernel's, opened when first used ---------------------------------------------------------

struct Cache::Impl {
    std::mutex mutex;
    bool asked = false;
    CbHandle handle = CB_INVALID_HANDLE;
    std::vector<std::pair<std::string, KindSpec>> declared;   // said before the cache was opened
    // digests of files by (path, size, modification time): the bytes of a tool are read once
    std::map<std::tuple<std::string, std::uint64_t, std::int64_t>, std::string> digests;

    static void declare(CbHandle cache, const std::string& kind, const KindSpec& spec) {
        calls().declare(cache, kind.c_str(), spec.scope == Scope::Shared ? CB_CACHE_KIND_SHARED : 0, spec.generation.c_str());
    }

    // The kernel's cache, or CB_INVALID_HANDLE when there is none.
    CbHandle opened(const Config& config) {
        const std::lock_guard lock(mutex);
        if (asked) return handle;
        asked = true;
        if (calls().open == nullptr) return handle;
        const std::string state = fs::to_text(config.state_dir), shared = fs::to_text(config.shared_dir);
        CbCacheRequest request{};
        request.size = sizeof request;
        request.objectFlags = CB_OBJECT_UNIQUE_NAME;
        request.name = "results";
        request.stateFolder = state.c_str();
        request.sharedFolder = shared.c_str();
        request.stateLimit = config.max_bytes;
        request.sharedLimit = config.shared_max_bytes;
        if (CB_FAILED(calls().open(&request, &handle))) {
            handle = CB_INVALID_HANDLE;
            log::debug("cache: the kernel does not open it: nothing is kept");
            return handle;
        }
        for (const auto& [kind, spec] : declared) declare(handle, kind, spec);
        declared.clear();
        return handle;
    }
};

Cache::Cache(Config config) : config_(std::move(config)), impl_(std::make_unique<Impl>()) {}

Cache::~Cache() {
    if (impl_->handle != CB_INVALID_HANDLE) calls().close(impl_->handle);
}

void Cache::declare_kind(std::string_view kind, KindSpec spec) {
    const std::lock_guard lock(impl_->mutex);
    if (!impl_->asked) impl_->declared.emplace_back(kind, std::move(spec));
    else if (impl_->handle != CB_INVALID_HANDLE) Impl::declare(impl_->handle, std::string(kind), spec);
}

std::optional<Bytes> Cache::get(std::string_view kind, std::string_view key, std::uint32_t schema) {
    if (config_.disabled) return std::nullopt;
    const CbHandle cache = impl_->opened(config_);
    if (cache == CB_INVALID_HANDLE) return std::nullopt;
    std::optional<Bytes> result;
    const auto keep = [](void* context, const void* data, size_t size) {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        static_cast<std::optional<Bytes>*>(context)->emplace(bytes, bytes + size);
    };
    calls().read(cache, std::string(kind).c_str(), std::string(key).c_str(), schema, keep, &result);
    return result;
}

void Cache::put(std::string_view kind, std::string_view key, ByteView data, std::uint32_t schema) {
    if (config_.disabled) return;
    if (const CbHandle cache = impl_->opened(config_); cache != CB_INVALID_HANDLE)
        calls().write(cache, std::string(kind).c_str(), std::string(key).c_str(), schema, data.data(), data.size());
}

Cache::Together::Together(Cache& cache, std::string_view kind) : cache_(cache), kind_(kind) {
    if (cache_.config_.disabled) return;
    if (const CbHandle opened = cache_.impl_->opened(cache_.config_); opened != CB_INVALID_HANDLE) began_ = calls().begin_writes(opened, kind_.c_str()) == CB_STATUS_SUCCESS;
}

Cache::Together::~Together() {
    if (!began_) return;
    if (const CbHandle opened = cache_.impl_->opened(cache_.config_); opened != CB_INVALID_HANDLE) calls().end_writes(opened, kind_.c_str());
}

stdfs::path Cache::path(std::string_view kind, std::string_view key) {
    const CbHandle cache = impl_->opened(config_);
    std::string text(1024, '\0');
    std::size_t required = 0;
    CbStatus status = CB_STATUS_NOT_INITIALIZED;
    const std::string kind_name(kind), key_name(key);
    if (cache != CB_INVALID_HANDLE) {
        status = calls().path(cache, kind_name.c_str(), key_name.c_str(), text.data(), text.size(), &required);
        if (status == CB_STATUS_BUFFER_TOO_SMALL) {
            text.resize(required);
            status = calls().path(cache, kind_name.c_str(), key_name.c_str(), text.data(), text.size(), &required);
        }
    }
    if (CB_FAILED(status)) throw ToolError("Core", 0, "", std::format("the kernel is not beside this program: results of {} have no place", kind_name));
    text.resize(required - 1);
    return fs::from_text(text);
}

// ---- tools and folders by content ----------------------------------------------------------------------------

std::string Cache::tool_bytes_id(const stdfs::path& tool) {
    const std::string name = lower_name(tool);
    std::error_code ec;
    if (!stdfs::is_regular_file(tool, ec)) return name + ":missing";
    const std::uint64_t size = stdfs::file_size(tool, ec);
    const std::int64_t mtime = cb::fs::last_write_time(tool, ec).time_since_epoch().count();
    if (ec) return name + ":missing";
    const auto memo_key = std::make_tuple(text::lower(fs::to_text(stdfs::absolute(tool).lexically_normal())), size, mtime);
    {
        const std::lock_guard lock(impl_->mutex);
        const auto it = impl_->digests.find(memo_key);
        if (it != impl_->digests.end()) return it->second;
    }
    std::string digest;
    try {
        fs::MappedFile mapped(tool);
        digest = name + ":" + crypto::to_hex(crypto::sha1(mapped.view()));
    } catch (const IoError&) {
        return name + ":missing";
    }
    const std::lock_guard lock(impl_->mutex);
    impl_->digests[memo_key] = digest;
    return digest;
}

std::string Cache::program_id(const stdfs::path& tool) {
    std::error_code ec;
    const std::uint64_t size = stdfs::file_size(tool, ec);
    if (ec) return cache::program_id(tool);
    const std::int64_t mtime = cb::fs::last_write_time(tool, ec).time_since_epoch().count();
    if (ec) return cache::program_id(tool);
    const std::string of = key({text::lower(fs::to_text(stdfs::absolute(tool).lexically_normal())), size, mtime});
    if (const std::optional<Bytes> kept = get("program_ids", of)) return std::string(as_text(*kept));
    const std::string id = cache::program_id(tool);
    put("program_ids", of, as_bytes(id));
    return id;
}

std::string Cache::files_bytes_id(std::span<const stdfs::path> folders) {
    std::vector<std::string> parts;
    for (const stdfs::path& top : folders) {
        // Top-down, the files of a folder in name order, then its subfolders in name order.
        std::vector<stdfs::path> stack{top};
        std::vector<stdfs::path> order;
        auto walk = [&](auto&& self, const stdfs::path& dir) -> void {
            std::error_code ec;
            std::vector<stdfs::path> dirs, files;
            for (const auto& e : stdfs::directory_iterator(dir, ec)) {
                std::error_code e2;
                (e.is_directory(e2) ? dirs : files).push_back(e.path());
            }
            std::sort(dirs.begin(), dirs.end());
            std::sort(files.begin(), files.end());
            for (const stdfs::path& f : files) {
                const std::string rel = text::lower(fs::to_text(stdfs::relative(f, top, ec)));
                parts.push_back(rel + "=" + tool_bytes_id(f));
            }
            for (const stdfs::path& d : dirs) self(self, d);
        };
        walk(walk, top);
    }
    return key({KeyPart(parts)});
}

// ---- the cap, seeing and emptying it ----------------------------------------------------------------------------

std::uint64_t Cache::hold(std::optional<std::uint64_t> state_cap) {
    std::uint64_t freed = 0;
    if (const CbHandle cache = impl_->opened(config_); cache != CB_INVALID_HANDLE) calls().hold(cache, state_cap.value_or(CB_CACHE_OWN_LIMIT), &freed);
    return freed;
}

std::map<std::string, HitCount> Cache::counts() const {
    std::map<std::string, HitCount> out;
    CbHandle cache = CB_INVALID_HANDLE;
    {
        const std::lock_guard lock(impl_->mutex);
        cache = impl_->handle;
    }
    if (cache != CB_INVALID_HANDLE)   // (never opened: nothing was looked up)
        each_kind(calls().lookups, cache, [&](const CbCacheKindInfo& kind) { out[kind.name] = {kind.foundCount, kind.missedCount}; });
    return out;
}

std::vector<KindStats> Cache::stats() {
    std::vector<KindStats> out;
    const CbHandle cache = impl_->opened(config_);
    if (cache == CB_INVALID_HANDLE) return out;
    each_kind(calls().kinds, cache, [&](const CbCacheKindInfo& kind) {
        KindStats& s = out.emplace_back();
        s.kind = kind.name;
        s.scope = (kind.flags & CB_CACHE_KIND_SHARED) != 0 ? Scope::Shared : Scope::State;
        s.bytes = kind.bytes;
        s.results = kind.resultCount;
        if (kind.current != nullptr) s.current = kind.current;
        for (std::size_t i = 0; i < kind.generationCount; ++i) {
            s.generations.emplace_back(kind.generations[i].name);
            s.of_now.push_back(kind.generations[i].isCurrent != 0);
        }
    });
    return out;
}

std::vector<Dropped> Cache::prune() {
    std::vector<Dropped> out;
    const CbHandle cache = impl_->opened(config_);
    if (cache == CB_INVALID_HANDLE) return out;
    each_kind(calls().prune, cache, [&](const CbCacheKindInfo& kind) {
        Dropped& dropped = out.emplace_back();
        dropped.kind = kind.name;
        for (std::size_t i = 0; i < kind.generationCount; ++i) dropped.generations.emplace_back(kind.generations[i].name);
    });
    return out;
}

std::uint64_t Cache::clear() {
    std::uint64_t freed = 0;
    if (const CbHandle cache = impl_->opened(config_); cache != CB_INVALID_HANDLE) calls().clear(cache, &freed);
    return freed;
}

void Cache::close() {
    const std::lock_guard lock(impl_->mutex);
    if (impl_->handle != CB_INVALID_HANDLE) calls().close_files(impl_->handle);
}

std::string size_text(std::uint64_t bytes) { return format_size(bytes); }

std::string describe(const std::vector<KindStats>& stats, std::uint64_t cap) {
    std::string out = std::format("{:<16} {:>10} {:>10}  {}\n", "kind", "size", "results", "generations (* = of now)");
    std::uint64_t total = 0;
    for (const KindStats& s : stats) {
        if (s.scope != Scope::State) continue;
        total += s.bytes;
        std::string gens;
        for (std::size_t i = 0; i < s.generations.size(); ++i) {
            if (!gens.empty()) gens += ' ';
            gens += s.generations[i];
            if (i < s.of_now.size() ? s.of_now[i] : (s.current && s.generations[i] == *s.current)) gens += '*';
        }
        out += std::format("{:<16} {:>10} {:>10}  {}\n", s.kind, format_size(s.bytes), s.results, gens);
    }
    out += std::format("{:<16} {:>10}   (cap {}: setting cache_max_gb)\n", "all", format_size(total), format_size(cap));
    return out;
}

}  // namespace cb::base::cache
