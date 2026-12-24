// A title's leaderboards on our Xbox LIVE: see kernel/xam_stats.h.

#include "kernel/xam_stats.h"

#include "kernel/users.h"
#include "kernel/xam_matchmaking.h"
#include "log.h"
#include "memory.h"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <map>

namespace kernel
{
    uint32_t TitleId(); // the running title (kernel/kernel.h)
}

namespace
{
    constexpr uint32_t kErrorSuccess = 0;
    constexpr uint32_t kErrorInvalidParameter = 0x80070057;
    constexpr uint32_t kErrorInsufficientBuffer = 0x8007007A; // HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)
    constexpr uint32_t kErrorAccessDenied = 0x80070005;
    constexpr uint32_t kOnlineNotLoggedOn = 0x80151802;       // XONLINE_E_LOGON_NOT_LOGGED_ON
    constexpr uint32_t kWin32FunctionFailed = 0x65B;
    constexpr uint32_t kWin32InsufficientBuffer = 0x7A;
    constexpr size_t kViewsPerRequest = 10;                   // the server's limit
    constexpr uint8_t kTypeNull = 0xFF;

    uint32_t TitleOr(uint32_t titleId) { return titleId ? titleId : kernel::TitleId(); }

    std::optional<uint32_t> FirstLiveUser()
    {
        for (uint32_t user = 0; user < 4; user++)
            if (live::SignedIn(user))
                if (const auto profile = kernel::users::SignedIn(user); profile && profile->onlineXuid != 0)
                    return user;
        return std::nullopt;
    }

    std::optional<uint64_t> OnlineXuid(uint32_t user)
    {
        if (user >= 4 || !live::SignedIn(user))
            return std::nullopt;
        const auto profile = kernel::users::SignedIn(user);
        if (!profile || profile->onlineXuid == 0)
            return std::nullopt;
        return profile->onlineXuid;
    }

    // ---- what XSessionWriteStats cached ----
    struct Property
    {
        uint8_t type = 0;
        int64_t integer = 0;
        double real = 0;
    };
    using ViewProperties = std::map<uint32_t, std::map<uint16_t, Property>>; // view -> column -> value
    std::mutex g_mutex;
    std::map<uint32_t, std::map<uint64_t, ViewProperties>> g_cache;          // session object -> XUID -> views

    // The cached writes of a session as the live client sends them, per XUID; the cache is emptied.
    std::vector<std::pair<uint64_t, std::vector<live::StatsViewWrite>>> TakeCache(uint32_t object)
    {
        std::vector<std::pair<uint64_t, std::vector<live::StatsViewWrite>>> out;
        std::lock_guard lock(g_mutex);
        const auto it = g_cache.find(object);
        if (it == g_cache.end())
            return out;
        for (const auto& [xuid, views] : it->second)
        {
            std::vector<live::StatsViewWrite> list;
            for (const auto& [view, columns] : views)
            {
                live::StatsViewWrite write;
                write.view = view;
                for (const auto& [id, p] : columns)
                {
                    live::StatsWrite w;
                    w.value = { id, p.type, p.integer, p.real };
                    write.columns.push_back(w); // "last": the SPA's aggregation is the server's (its stats settings)
                }
                list.push_back(std::move(write));
            }
            if (!list.empty())
                out.emplace_back(xuid, std::move(list));
        }
        g_cache.erase(it);
        return out;
    }

    // Inside Native Dashboard (one console): XAM's own write, /xstats/statpost.ashx (record 267, key 0x0705, built by
    // FUN_81935CC0 / FUN_81935C08 from the pending list FUN_81935F70) over the dashboard's Xbox LIVE sign-in, which the
    // program exports as NativeDashStatsPost(body, size) (0: taken; it sends and logs the answer). The body: {u32 title,
    // u16 n, n x view entry {u16 view, u16 m, m x (u8 wire type, value)}}, little-endian; an entry is one player's:
    // the header (7 = the XUID, 3 = a u32 0: INFER a session context, 2 = a u16 0), then pairs (2 = the column id,
    // the value: 3 int32, 4 int64 / FILETIME, 5 double). At most 100 entries a request, 256 values an entry; the
    // view id cut to 16 bits as XAM does (the server's design document, not in this repository, "Leaderboards and stats").
    using HostStatsPost = int (*)(const uint8_t* body, size_t size);
    HostStatsPost HostPoster()
    {
        if (!logging::InHostProcess())
            return nullptr;
        static const HostStatsPost post = reinterpret_cast<HostStatsPost>(
            GetProcAddress(GetModuleHandleW(nullptr), "NativeDashStatsPost"));
        return post;
    }

    bool PostToHost(uint32_t title, const std::vector<std::pair<uint64_t, std::vector<live::StatsViewWrite>>>& writes)
    {
        const HostStatsPost post = HostPoster();
        if (!post)
            return false;
        std::vector<std::vector<uint8_t>> entries;
        for (const auto& [xuid, views] : writes)
            for (const live::StatsViewWrite& v : views)
            {
                std::vector<uint8_t> e;
                auto put = [&](uint64_t value, int bytes) {
                    for (int i = 0; i < bytes; i++)
                        e.push_back(uint8_t(value >> (8 * i)));
                };
                size_t pairs = std::min<size_t>(v.columns.size(), (256 - 3) / 2);
                put(uint16_t(v.view), 2);
                put(3 + 2 * pairs, 2);
                e.push_back(7), put(xuid, 8);
                e.push_back(3), put(0, 4);
                e.push_back(2), put(0, 2);
                for (size_t i = 0; i < pairs; i++)
                {
                    const live::StatsWrite& w = v.columns[i];
                    e.push_back(2), put(w.value.id, 2);
                    switch (w.value.type)
                    {
                    case 1: e.push_back(3), put(uint32_t(int32_t(w.value.integer)), 4); break;
                    case 2: case 7: e.push_back(4), put(uint64_t(w.value.integer), 8); break;
                    default: e.push_back(5), put(std::bit_cast<uint64_t>(w.value.real), 8); break;   // 3 double, 5 float
                    }
                }
                entries.push_back(std::move(e));
            }
        for (size_t at = 0; at < entries.size(); at += 100)
        {
            std::vector<uint8_t> body;
            const size_t n = std::min<size_t>(100, entries.size() - at);
            for (int i = 0; i < 4; i++)
                body.push_back(uint8_t(title >> (8 * i)));
            body.push_back(uint8_t(n)), body.push_back(uint8_t(n >> 8));
            for (size_t i = at; i < at + n; i++)
                body.insert(body.end(), entries[i].begin(), entries[i].end());
            if (post(body.data(), body.size()) != 0)
            {
                Log("Stats: the dashboard is not on Xbox LIVE: {} view entries of title {:08X} not written", n, title);
                return true;
            }
        }
        Log("Stats: {} view entries of title {:08X} given to the dashboard's Xbox LIVE", entries.size(), title);
        return true;
    }

    // The reads inside Native Dashboard: XAM's own records on the dashboard's Xbox LIVE logon, which the program
    // exports as NativeDashXstats(path, body, size, out, capacity, &size) -> the HTTP status (0: no user on Xbox
    // LIVE, -1: no answer; the answer's body in `out`). Records (XboxLIVEServer console/xstats.h, little-endian):
    // 268 /xstats/xstatread.ashx {u32 title, u32 n, n x u64 XUID, u32 s, s x spec} -> {u32 views, views}; 264 / 265 /
    // 266 /xstats/xstatenumbyrank / byrating / byuser.ashx {u32 title, u64 rank | rating | XUID, u32 rows, u32 s, s x
    // spec} -> {u16 views, views}; 269 /xstats/xstatsreset.ashx {u32 title, u64 XUID, u32 view}. A spec {u32 view, u32
    // c, c x u16 column}; a view {u64 view, u32 total, u32 rows, rows}; a row {u64 XUID, u32 rank, u64 rating, u32 n,
    // n gamertag bytes, u32 c, c x column {u16 id, u8 type, value: 0 none, 3 u32, 4 / 5 / 7 u64}} (the converter
    // FUN_81922140: 1..3 INT32, 4 and 7 INT64 / DATETIME, 5 DOUBLE).
    using HostXstats = int (*)(const char* path, const uint8_t* body, size_t size, uint8_t* out, size_t capacity,
                               size_t* outSize);
    HostXstats HostReader()
    {
        if (!logging::InHostProcess())
            return nullptr;
        static const HostXstats call = reinterpret_cast<HostXstats>(
            GetProcAddress(GetModuleHandleW(nullptr), "NativeDashXstats"));
        return call;
    }
    struct Wire
    {
        std::vector<uint8_t> b;
        void Put(uint64_t v, int n) { for (int i = 0; i < n; i++) b.push_back(uint8_t(v >> (8 * i))); }
        void Specs(const std::vector<live::StatsSpec>& specs)
        {
            Put(specs.size(), 4);
            for (const live::StatsSpec& sp : specs)
            {
                Put(sp.view, 4);
                Put(sp.columns.size(), 4);
                for (uint16_t c : sp.columns)
                    Put(c, 2);
            }
        }
    };
    std::optional<std::vector<uint8_t>> HostCall(const char* path, const std::vector<uint8_t>& body)
    {
        const HostXstats call = HostReader();
        std::vector<uint8_t> out(1 << 20);
        size_t size = 0;
        const int status = call(path, body.data(), body.size(), out.data(), out.size(), &size);
        if (status != 200)
        {
            Log("Stats: {} on the dashboard's Xbox LIVE: {}", path,
                status == 0 ? std::string("no user on Xbox LIVE") : status < 0 ? std::string("no answer") : std::format("HTTP {}", status));
            return std::nullopt;
        }
        out.resize(std::min(size, out.size()));
        return out;
    }
    std::optional<std::vector<live::StatsView>> ParseViews(const std::vector<uint8_t>& d, int countBytes)
    {
        size_t p = 0;
        bool ok = true;
        auto get = [&](int n) -> uint64_t {
            if (p + size_t(n) > d.size())
                return ok = false, 0;
            uint64_t v = 0;
            for (int i = 0; i < n; i++)
                v |= uint64_t(d[p + size_t(i)]) << (8 * i);
            p += size_t(n);
            return v;
        };
        std::vector<live::StatsView> views;
        const uint64_t n = get(countBytes);
        for (uint64_t i = 0; ok && i < n && i < 1024; i++)
        {
            live::StatsView v;
            v.view = uint32_t(get(8));
            v.total = uint32_t(get(4));
            const uint64_t rows = get(4);
            for (uint64_t r = 0; ok && r < rows && r < 1024; r++)
            {
                live::StatsRow row;
                row.xuid = get(8);
                row.rank = uint32_t(get(4));
                row.rating = int64_t(get(8));
                const uint64_t len = get(4);
                if (p + len > d.size())
                    return std::nullopt;
                row.gamertag.assign(d.begin() + ptrdiff_t(p), d.begin() + ptrdiff_t(p + len));
                p += len;
                const uint64_t cols = get(4);
                for (uint64_t c = 0; ok && c < cols && c < 1024; c++)
                {
                    live::StatsValue value;
                    value.id = uint16_t(get(2));
                    const uint8_t type = uint8_t(get(1));
                    switch (type)
                    {
                    case 0: continue;   // the player has no value in this column
                    case 1: value.type = 1, value.integer = int64_t(get(1)); break;
                    case 2: value.type = 1, value.integer = int64_t(get(2)); break;
                    case 3: value.type = 1, value.integer = int32_t(uint32_t(get(4))); break;
                    case 4: value.type = 2, value.integer = int64_t(get(8)); break;
                    case 7: value.type = 7, value.integer = int64_t(get(8)); break;
                    case 5: value.type = 3, value.real = std::bit_cast<double>(get(8)); break;
                    default: return std::nullopt;
                    }
                    value.real = value.type == 3 ? value.real : double(value.integer);
                    row.columns.push_back(value);
                }
                v.rows.push_back(std::move(row));
            }
            views.push_back(std::move(v));
        }
        if (!ok)
            return std::nullopt;
        return views;
    }

    std::optional<std::vector<live::StatsView>> StatsRead(uint32_t user, uint32_t title, const std::vector<uint64_t>& xuids,
                                                          const std::vector<live::StatsSpec>& specs)
    {
        if (!HostReader())
            return live::ReadStats(user, title, xuids, specs);
        Wire w;
        w.Put(title, 4);
        w.Put(xuids.size(), 4);
        for (uint64_t x : xuids)
            w.Put(x, 8);
        w.Specs(specs);
        const auto body = HostCall("/xstats/xstatread.ashx", w.b);
        return body ? ParseViews(*body, 4) : std::nullopt;
    }

    std::optional<std::vector<live::StatsView>> StatsEnumerate(uint32_t user, uint32_t title, const std::string& by,
                                                               int64_t pivot, uint32_t rows,
                                                               const std::vector<live::StatsSpec>& specs)
    {
        if (!HostReader())
            return live::EnumerateStats(user, title, by, pivot, rows, specs);
        Wire w;
        w.Put(title, 4);
        w.Put(uint64_t(pivot), 8);
        w.Put(rows, 4);
        w.Specs(specs);
        const char* path = by == "rank" ? "/xstats/xstatenumbyrank.ashx" : by == "rating" ? "/xstats/xstatenumbyrating.ashx"
                                                                                            : "/xstats/xstatenumbyuser.ashx";
        const auto body = HostCall(path, w.b);
        return body ? ParseViews(*body, 2) : std::nullopt;
    }

    std::optional<std::string> StatsReset(uint32_t user, uint32_t title, uint32_t view)
    {
        if (!HostReader())
            return live::ResetStats(user, title, view);
        const auto xuid = OnlineXuid(user);
        if (!xuid)
            return std::string("not on Xbox LIVE");
        Wire w;
        w.Put(title, 4);
        w.Put(*xuid, 8);
        w.Put(view, 4);
        if (!HostCall("/xstats/xstatsreset.ashx", w.b))
            return std::string("the dashboard's Xbox LIVE did not take it");
        return std::nullopt;
    }

    void Flush(uint32_t object)
    {
        const auto user = kernel::matchmaking::SessionUser(object);
        if (!user)
            return;
        auto writes = TakeCache(object);
        if (writes.empty())
            return;
        const uint32_t title = kernel::TitleId(), u = *user;
        if (PostToHost(title, writes))
            return;
        kernel::matchmaking::PostRequest([=, writes = std::move(writes)] {
            for (const auto& [xuid, views] : writes)
            {
                size_t columns = 0;
                for (const auto& v : views)
                    columns += v.columns.size();
                const auto error = live::WriteStats(u, title, xuid, views);
                if (error)
                    Log("Stats: writing {} views ({} columns) of {:016X} failed: {}", views.size(), columns, xuid, *error);
                else
                    Log("Stats: wrote {} views ({} columns) of {:016X}", views.size(), columns, xuid);
            }
        });
    }

    // XUSER_DATA at `at` (type byte at +8 of an XUSER_PROPERTY, value at +0x10) as a stats value; false: not a number.
    bool ReadProperty(uint32_t property, Property& out)
    {
        auto& mem = guest::g_memory;
        out.type = mem.Read8(property + 8);
        const uint32_t value = property + 0x10;
        switch (out.type)
        {
        case 1: out.integer = int32_t(mem.Read32(value)); out.real = double(out.integer); return true;
        case 2: out.integer = int64_t(mem.Read64(value)); out.real = double(out.integer); return true;
        case 3: out.real = std::bit_cast<double>(mem.Read64(value)); return true;
        case 5: out.real = std::bit_cast<float>(mem.Read32(value)); return true;
        case 7: // FILETIME: low then high, each big-endian
            out.integer = int64_t(uint64_t(mem.Read32(value + 4)) << 32 | mem.Read32(value));
            return true;
        default: return false;
        }
    }

    void Put16(std::vector<uint8_t>& out, size_t at, uint16_t v)
    {
        out[at] = uint8_t(v >> 8);
        out[at + 1] = uint8_t(v);
    }
    void Put32(std::vector<uint8_t>& out, size_t at, uint32_t v)
    {
        Put16(out, at, uint16_t(v >> 16));
        Put16(out, at + 2, uint16_t(v));
    }
    void Put64(std::vector<uint8_t>& out, size_t at, uint64_t v)
    {
        Put32(out, at, uint32_t(v >> 32));
        Put32(out, at + 4, uint32_t(v));
    }

    // XUSER_DATA of a column (type byte at +8, value at +0x10 from the column's start).
    void PutColumnValue(std::vector<uint8_t>& out, size_t column, const live::StatsValue* v)
    {
        if (!v)
        {
            out[column + 8] = kTypeNull;
            return;
        }
        out[column + 8] = v->type;
        switch (v->type)
        {
        case 1: Put32(out, column + 0x10, uint32_t(int32_t(v->integer))); break;
        case 2: Put64(out, column + 0x10, uint64_t(v->integer)); break;
        case 3: Put64(out, column + 0x10, std::bit_cast<uint64_t>(v->real)); break;
        case 5: Put32(out, column + 0x10, std::bit_cast<uint32_t>(float(v->real))); break;
        case 7:
            Put32(out, column + 0x10, uint32_t(uint64_t(v->integer)));
            Put32(out, column + 0x14, uint32_t(uint64_t(v->integer) >> 32));
            break;
        default: out[column + 8] = kTypeNull; break;
        }
    }
}

namespace kernel::stats
{
    std::vector<Spec> ReadSpecs(uint32_t at, uint32_t count)
    {
        auto& mem = guest::g_memory;
        std::vector<Spec> specs;
        for (uint32_t i = 0; i < count; i++)
        {
            const uint32_t spec = at + i * kSpecSize;
            Spec s;
            s.view = mem.Read32(spec);
            const uint32_t n = std::min(mem.Read32(spec + 4), kSpecColumnsMax);
            for (uint32_t c = 0; c < n; c++)
                s.columns.push_back(mem.Read16(spec + 8 + c * 2));
            specs.push_back(std::move(s));
        }
        return specs;
    }

    uint32_t ResultsSize(uint32_t rows, const std::vector<Spec>& specs)
    {
        uint64_t size = (uint64_t(rows) * 0x30 + 0x10) * specs.size() + 8;
        for (const Spec& s : specs)
            size += uint64_t(s.columns.size()) * rows * 0x1C;
        return uint32_t(std::min<uint64_t>(size, 0xFFFFFFFF));
    }

    std::optional<std::vector<uint8_t>> SerializeResults(const std::vector<live::StatsView>& views,
                                                         const std::vector<Spec>& specs, uint32_t base, uint32_t capacity)
    {
        uint64_t rows = 0, columns = 0;
        for (size_t i = 0; i < views.size(); i++)
        {
            const size_t wanted = i < specs.size() ? specs[i].columns.size() : 0;
            rows += views[i].rows.size();
            columns += views[i].rows.size() * wanted;
        }
        const uint64_t size = 8 + views.size() * 0x10 + rows * 0x30 + columns * 0x18;
        if (size > capacity)
            return std::nullopt;
        std::vector<uint8_t> out(size_t(size), 0);
        Put32(out, 0, uint32_t(views.size()));
        Put32(out, 4, views.empty() ? 0 : base + 8);
        size_t viewAt = 8, rowAt = 8 + views.size() * 0x10;
        size_t columnAt = rowAt + size_t(rows) * 0x30;
        for (size_t i = 0; i < views.size(); i++, viewAt += 0x10)
        {
            const live::StatsView& v = views[i];
            const std::vector<uint16_t> none;
            const std::vector<uint16_t>& wanted = i < specs.size() ? specs[i].columns : none;
            Put32(out, viewAt, v.view);
            Put32(out, viewAt + 4, v.total);
            Put32(out, viewAt + 8, uint32_t(v.rows.size()));
            Put32(out, viewAt + 12, v.rows.empty() ? 0 : base + uint32_t(rowAt));
            for (const live::StatsRow& r : v.rows)
            {
                Put64(out, rowAt, r.xuid);
                Put32(out, rowAt + 8, r.rank);
                Put64(out, rowAt + 0x10, uint64_t(r.rating));
                std::memcpy(&out[rowAt + 0x18], r.gamertag.data(), std::min<size_t>(r.gamertag.size(), 15));
                Put32(out, rowAt + 0x28, uint32_t(wanted.size()));
                Put32(out, rowAt + 0x2C, wanted.empty() ? 0 : base + uint32_t(columnAt));
                for (const uint16_t id : wanted)
                {
                    Put16(out, columnAt, id);
                    const auto found = std::find_if(r.columns.begin(), r.columns.end(),
                                                    [&](const live::StatsValue& c) { return c.id == id; });
                    PutColumnValue(out, columnAt, found == r.columns.end() ? nullptr : &*found);
                    columnAt += 0x18;
                }
                rowAt += 0x30;
            }
        }
        return out;
    }

    std::optional<uint32_t> Message(uint32_t message, uint32_t buffer, uint32_t length)
    {
        auto& mem = guest::g_memory;
        switch (message)
        {
        case kMsgUserResetStatsView:
        {
            if (length < 8)
                return kErrorInvalidParameter;
            const uint32_t user = mem.Read32(buffer), view = mem.Read32(buffer + 4);
            if (user == 0xFFFFFFFF)
                return kErrorAccessDenied; // XUserResetStatsViewAllUsers: a title's own server's job, not a console's
            if (user >= 4 || !OnlineXuid(user))
                return kOnlineNotLoggedOn;
            const auto error = StatsReset(user, kernel::TitleId(), view);
            if (error)
                Log("Stats: reset of view {} for user {} failed: {}", view, user, *error);
            return error ? kOnlineNotLoggedOn : kErrorSuccess;
        }
        case kMsgUserReadStats:
        {
            if (length < 0x1C)
                return kErrorInvalidParameter;
            const uint32_t titleId = TitleOr(mem.Read32(buffer)), xuidCount = mem.Read32(buffer + 4),
                           xuidsAt = mem.Read32(buffer + 8), specCount = mem.Read32(buffer + 0xC),
                           specsAt = mem.Read32(buffer + 0x10), capacity = mem.Read32(buffer + 0x14),
                           results = mem.Read32(buffer + 0x18);
            if (xuidCount == 0 || xuidCount > kXuidsMax || xuidsAt == 0 || specCount == 0 || specCount > kViewsMax ||
                specsAt == 0 || results == 0)
                return kErrorInvalidParameter;
            const auto user = FirstLiveUser();
            if (!user)
                return kOnlineNotLoggedOn;
            std::vector<uint64_t> xuids;
            for (uint32_t i = 0; i < xuidCount; i++)
                xuids.push_back(mem.Read64(xuidsAt + i * 8));
            const std::vector<Spec> specs = ReadSpecs(specsAt, specCount);
            std::vector<live::StatsView> views;
            for (size_t from = 0; from < specs.size(); from += kViewsPerRequest)
            {
                std::vector<live::StatsSpec> chunk;
                for (size_t i = from; i < std::min(specs.size(), from + kViewsPerRequest); i++)
                    chunk.push_back({ specs[i].view, specs[i].columns });
                auto part = StatsRead(*user, titleId, xuids, chunk);
                if (!part || part->size() != chunk.size())
                {
                    Log("Stats: XUserReadStats of {} players in {} views failed (the server did not answer)", xuidCount, specCount);
                    return kOnlineNotLoggedOn;
                }
                views.insert(views.end(), part->begin(), part->end());
            }
            const auto bytes = SerializeResults(views, specs, results, capacity);
            if (!bytes)
                return kErrorInsufficientBuffer;
            std::memset(mem.Translate(results), 0, capacity);
            std::memcpy(mem.Translate(results), bytes->data(), bytes->size());
            Log("Stats: XUserReadStats: {} players in {} views", xuidCount, specCount);
            return kErrorSuccess;
        }
        case kMsgSessionWriteStats:
        {
            if (length < 0x18)
                return kErrorInvalidParameter;
            const uint32_t object = mem.Read32(buffer);
            uint64_t xuid = mem.Read64(buffer + 8);
            const uint32_t viewCount = mem.Read32(buffer + 0x10), viewsAt = mem.Read32(buffer + 0x14);
            const auto user = kernel::matchmaking::SessionUser(object);
            if (!user)
                return kErrorSuccess; // a system link session: there is no leaderboard to write
            if (viewCount > kViewsMax || (viewCount != 0 && viewsAt == 0))
                return kErrorInvalidParameter;
            if (xuid == 0)
            {
                const auto own = OnlineXuid(*user);
                if (!own)
                    return kOnlineNotLoggedOn;
                xuid = *own;
            }
            std::lock_guard lock(g_mutex);
            ViewProperties& cached = g_cache[object][xuid];
            for (uint32_t i = 0; i < viewCount; i++)
            {
                const uint32_t entry = viewsAt + i * 12;
                const uint32_t view = mem.Read32(entry), count = mem.Read32(entry + 4), properties = mem.Read32(entry + 8);
                if (count > kSpecColumnsMax || (count != 0 && properties == 0))
                    return kErrorInvalidParameter;
                for (uint32_t p = 0; p < count; p++)
                {
                    const uint32_t property = properties + p * 0x18;
                    Property value;
                    if (ReadProperty(property, value)) // strings and blobs are not leaderboard values
                        cached[view][uint16_t(mem.Read32(property))] = value; // the last write of a property wins
                }
            }
            return kErrorSuccess;
        }
        case kMsgSessionFlushStats:
            if (length < 4)
                return kErrorInvalidParameter;
            Flush(mem.Read32(buffer));
            return kErrorSuccess;
        default:
            return std::nullopt;
        }
    }

    void SessionEnded(uint32_t sessionObject)
    {
        Flush(sessionObject);
    }

    void SessionDeleted(uint32_t sessionObject)
    {
        std::lock_guard lock(g_mutex);
        g_cache.erase(sessionObject);
    }

    Enumerator::Enumerator(uint32_t titleId, uint32_t kind, uint64_t pivot, uint32_t rows, std::vector<Spec> specs)
        : titleId_(titleId), kind_(kind), rows_(rows), pivot_(pivot), specs_(std::move(specs)),
          nextRank_(specs_.size(), 0), total_(specs_.size(), 0)
    {
    }

    uint32_t Enumerator::Next(uint32_t buffer, uint32_t bufferSize, uint32_t& rows)
    {
        std::lock_guard lock(mutex_);
        rows = 0;
        const bool first = !continued_;
        const auto user = FirstLiveUser();
        if (!user)
            return kWin32FunctionFailed;
        const uint32_t title = TitleOr(titleId_);
        std::vector<live::StatsView> views;
        if (!continued_)
        {
            const char* by = kind_ == 0 ? "xuid" : kind_ == 1 ? "rank" : "rating";
            for (size_t from = 0; from < specs_.size(); from += kViewsPerRequest)
            {
                std::vector<live::StatsSpec> chunk;
                for (size_t i = from; i < std::min(specs_.size(), from + kViewsPerRequest); i++)
                    chunk.push_back({ specs_[i].view, specs_[i].columns });
                auto part = StatsEnumerate(*user, title, by, int64_t(pivot_), rows_, chunk);
                if (!part || part->size() != chunk.size())
                {
                    Log("Stats: enumerating {} views by {} failed (the server did not answer)", specs_.size(), by);
                    return kWin32FunctionFailed;
                }
                views.insert(views.end(), part->begin(), part->end());
            }
        }
        else
            for (size_t i = 0; i < specs_.size(); i++)
            {
                if (nextRank_[i] == 0)
                {
                    views.push_back({ specs_[i].view, total_[i], {} }); // nothing left in this view
                    continue;
                }
                auto part = StatsEnumerate(*user, title, "rank", nextRank_[i], rows_, { { specs_[i].view, specs_[i].columns } });
                if (!part || part->size() != 1)
                    return kWin32FunctionFailed;
                views.push_back(std::move(part->front()));
            }
        const auto bytes = SerializeResults(views, specs_, buffer, bufferSize);
        if (!bytes)
            return kWin32InsufficientBuffer;
        auto& mem = guest::g_memory;
        std::memset(mem.Translate(buffer), 0, bufferSize);
        std::memcpy(mem.Translate(buffer), bytes->data(), bytes->size());
        for (size_t i = 0; i < views.size() && i < specs_.size(); i++)
        {
            rows += uint32_t(views[i].rows.size());
            total_[i] = views[i].total;
            nextRank_[i] = views[i].rows.empty() ? 0 : views[i].rows.back().rank + 1;
        }
        continued_ = true;
        Log("Stats: enumerator {}: {} rows in {} views", first ? "first page" : "page", rows, views.size());
        return kErrorSuccess;
    }
}
