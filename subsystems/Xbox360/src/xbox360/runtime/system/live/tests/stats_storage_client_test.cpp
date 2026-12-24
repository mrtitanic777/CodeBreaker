// Client-level test of live/client.h's leaderboards (WriteStats, ReadStats, EnumerateStats, ResetStats) and XStorage
// (StorageUpload, StorageDownload, StorageEnumerate, StorageDelete) against a running ports server (XboxLIVEServer:
// XboxLIVE.exe ports --port <port> --data <file> --storage-quota-mb 6 --storage-file-max-mb 4).
//   stats_storage_client_test.exe <port>          (run_stats_storage_test.py builds and runs it)
#include "live/client.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>

namespace
{
    int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                                              \
    do                                                                                                           \
    {                                                                                                            \
        g_checks++;                                                                                              \
        if (!(cond))                                                                                             \
        {                                                                                                        \
            g_failures++;                                                                                        \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond);                                                  \
        }                                                                                                        \
    } while (0)

    constexpr uint32_t kTitle = 0x4D5307E6;
    uint64_t Xuid(int n) { return 0x0009000000000000ull + uint64_t(n); }

    live::StatsViewWrite View(uint32_t view, std::vector<std::tuple<uint16_t, uint8_t, int64_t, const char*>> columns)
    {
        live::StatsViewWrite v;
        v.view = view;
        for (const auto& [id, type, value, agg] : columns)
        {
            live::StatsWrite w;
            w.value.id = id;
            w.value.type = type;
            w.value.integer = value;
            w.value.real = double(value);
            w.aggregation = agg;
            v.columns.push_back(w);
        }
        return v;
    }

    std::vector<uint8_t> Blob(size_t n, uint32_t seed)
    {
        std::vector<uint8_t> out(n);
        uint32_t x = seed;
        for (auto& b : out)
        {
            x = x * 1103515245u + 12345u;
            b = uint8_t(x >> 16);
        }
        return out;
    }

    std::string Path(int user, const std::string& item, uint32_t title = kTitle)
    {
        return std::format("//tuser.{0:08x}/u:{1:016x}/{0:08x}/{2}", title, Xuid(user), item);
    }

    std::string Title(const std::string& item, uint32_t title = kTitle)
    {
        return std::format("//title.{0:08x}/t:{0:08x}/{1}", title, item);
    }

    bool Contains(const std::optional<std::string>& error, const char* what)
    {
        return error && error->find(what) != std::string::npos;
    }
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2)
        return 2;
    live::Config config;
    config.host = "127.0.0.1";
    config.port = uint16_t(std::atoi(argv[1]));
    config.client = "stats_storage_client_test";
    config.titleId = kTitle;
    config.voiceDevices = false;
    live::Start(config);
    if (!live::Connect())
    {
        std::printf("FAIL: no server on port %s\n", argv[1]);
        return 1;
    }
    const char* names[3] = { "Alice", "Bob", "Carol" };
    for (uint32_t u = 0; u < 3; u++)
        if (const auto error = live::SignIn(u, Xuid(int(u) + 1), names[u]))
        {
            std::printf("FAIL: sign-in %u: %s\n", u, error->c_str());
            return 1;
        }

    // ---- leaderboards ----
    CHECK(!live::WriteStats(0, kTitle, Xuid(1), { View(1, { { live::kStatsRatingColumn, 2, 100, "max" }, { 3, 1, 5, "sum" } }) }));
    CHECK(!live::WriteStats(1, kTitle, Xuid(2), { View(1, { { live::kStatsRatingColumn, 2, 150, "max" }, { 3, 1, 2, "sum" } }) }));
    CHECK(!live::WriteStats(0, kTitle, Xuid(1), { View(1, { { live::kStatsRatingColumn, 2, 90, "max" }, { 3, 1, 4, "sum" } }) }));
    // another player's row: refused unless a session of the title the caller hosts has them
    std::string note;
    CHECK(Contains(live::WriteStats(0, kTitle, Xuid(2), { View(1, { { 3, 1, 1, "sum" } }) }), "not your player"));
    const uint64_t sid = 0x8000000000000D01ull;
    CHECK(!live::CreateGameSession(0, sid, 0x4, 4, 0));
    CHECK(!live::JoinGameSession(0, sid, { Xuid(2) }));
    CHECK(!live::WriteStats(0, kTitle, Xuid(2), { View(1, { { 3, 1, 1, "sum" } }) })); // the host writes for a member

    const auto read = live::ReadStats(2, kTitle, { Xuid(1), Xuid(2), Xuid(3) }, { { 1, { 3 } } });
    CHECK(read && read->size() == 1);
    if (read && read->size() == 1)
    {
        const live::StatsView& v = read->front();
        CHECK(v.view == 1 && v.total == 2 && v.rows.size() == 3);
        if (v.rows.size() == 3)
        {
            CHECK(v.rows[0].rank == 2 && v.rows[0].rating == 100 && v.rows[0].gamertag == "Alice");
            CHECK(v.rows[1].rank == 1 && v.rows[1].rating == 150 && v.rows[1].gamertag == "Bob");
            CHECK(v.rows[2].rank == 0 && v.rows[2].columns.empty());
            CHECK(v.rows[0].columns.size() == 1 && v.rows[0].columns[0].id == 3 && v.rows[0].columns[0].type == 1 &&
                  v.rows[0].columns[0].integer == 9);
            CHECK(v.rows[1].columns.size() == 1 && v.rows[1].columns[0].integer == 3);
        }
    }
    const auto top = live::EnumerateStats(2, kTitle, "rank", 1, 10, { { 1, { 3 } } });
    CHECK(top && top->size() == 1 && top->front().rows.size() == 2 && top->front().rows[0].gamertag == "Bob" &&
          top->front().rows[1].rank == 2);
    const auto around = live::EnumerateStats(2, kTitle, "xuid", int64_t(Xuid(1)), 3, { { 1, {} } });
    CHECK(around && around->front().rows.size() == 2);
    const auto byRating = live::EnumerateStats(2, kTitle, "rating", 120, 10, { { 1, {} } });
    CHECK(byRating && byRating->front().rows.size() == 1 && byRating->front().rows[0].gamertag == "Alice");
    // a view nobody wrote reads as empty
    const auto none = live::ReadStats(2, kTitle, { Xuid(1) }, { { 77, { 1 } } });
    CHECK(none && none->front().total == 0 && none->front().rows[0].rank == 0);
    CHECK(!live::ResetStats(0, kTitle, 0));
    const auto after = live::ReadStats(2, kTitle, { Xuid(1), Xuid(2) }, { { 1, {} } });
    CHECK(after && after->front().total == 1 && after->front().rows[0].rank == 0 && after->front().rows[1].rank == 1);
    live::DeleteGameSession(0, sid);

    // ---- XStorage: user files ----
    const auto big = Blob(3 * 1024 * 1024 + 123, 1); // 17 chunks
    CHECK(!live::StorageUpload(0, kTitle, Path(1, "saves/slot1.sav"), big));
    std::string error;
    auto got = live::StorageDownload(0, kTitle, Path(1, "saves/slot1.sav"), 100000000, &error);
    CHECK(got && got->data == big && got->info.size == big.size() && got->info.owner == Xuid(1) && !got->info.sha256.empty());
    CHECK(!live::StorageUpload(0, kTitle, Path(1, "empty.bin"), {}));
    got = live::StorageDownload(0, kTitle, Path(1, "empty.bin"));
    CHECK(got && got->data.empty());
    const auto list = live::StorageEnumerate(0, kTitle, Path(1, ""), 0, 256, &error);
    CHECK(list && list->total == 2 && list->items.size() == 2 && list->items[0].name == "empty.bin" &&
          list->items[1].name == "saves/slot1.sav" && list->items[1].size == big.size() &&
          list->items[1].owner == Xuid(1) && list->items[1].titleId == kTitle && list->used == big.size() &&
          list->quota == 6u * 1024 * 1024);
    CHECK(list && list->items[1].path == Path(1, "saves/slot1.sav"));
    const auto some = live::StorageEnumerate(0, kTitle, Path(1, "sa*"), 0, 1);
    CHECK(some && some->total == 1 && some->items.size() == 1 && some->items[0].name == "saves/slot1.sav");
    // limits and other users
    CHECK(Contains(live::StorageUpload(0, kTitle, Path(1, "huge.bin"), Blob(4 * 1024 * 1024 + 1, 2)), "too large"));
    CHECK(Contains(live::StorageUpload(0, kTitle, Path(1, "more.bin"), Blob(3 * 1024 * 1024 + 1, 3)), "quota exceeded"));
    CHECK(Contains(live::StorageUpload(1, kTitle, Path(1, "mine.bin"), Blob(10, 4)), "denied"));       // Bob into Alice's
    CHECK(Contains(live::StorageDelete(1, kTitle, Path(1, "empty.bin")), "denied"));
    got = live::StorageDownload(1, kTitle, Path(1, "empty.bin"), 100000000, &error);
    CHECK(!got && error.find("denied") != std::string::npos);
    CHECK(Contains(live::StorageUpload(0, kTitle, Path(1, "../x"), Blob(10, 4)), "bad path"));
    CHECK(Contains(live::StorageUpload(0, kTitle, Title("x"), Blob(10, 4)), "denied"));                // title storage is read only
    got = live::StorageDownload(0, kTitle, Title("nothing.txt"), 100000000, &error);
    CHECK(!got && error.find("not found") != std::string::npos);
    CHECK(!live::StorageDelete(0, kTitle, Path(1, "saves/slot1.sav")));
    CHECK(Contains(live::StorageDelete(0, kTitle, Path(1, "saves/slot1.sav")), "not found"));
    CHECK(!live::StorageUpload(0, kTitle, Path(1, "more.bin"), Blob(3 * 1024 * 1024 + 1, 3))); // the room is back

    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    live::Stop();
    return g_failures ? 1 : 0;
}
