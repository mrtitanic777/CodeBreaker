// Client-level test of live/client.h's matchmaking (SearchGameSessions with ranks and operators, QueueMatch,
// CancelMatch, EventKind::MatchFound / MatchTimeout) against a running ports server (XboxLIVEServer: XboxLIVE.exe
// ports --port <port> --data <file>). One process is one connection; its four user slots are four players.
//   matchmaking_client_test.exe <port>          (run_matchmaking_test.py builds and runs it)
#include "live/client.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <thread>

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

    std::mutex g_mutex;
    std::condition_variable g_cv;
    std::deque<live::Event> g_events;

    // The next MatchFound / MatchTimeout event (others are dropped), or nullopt after `ms`.
    std::optional<live::Event> NextMatchEvent(int ms = 3000)
    {
        std::unique_lock lock(g_mutex);
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        for (;;)
        {
            while (!g_events.empty())
            {
                live::Event e = g_events.front();
                g_events.pop_front();
                if (e.kind == live::EventKind::MatchFound || e.kind == live::EventKind::MatchTimeout)
                    return e;
            }
            if (g_cv.wait_until(lock, end) == std::cv_status::timeout && g_events.empty())
                return std::nullopt;
        }
    }

    std::vector<uint8_t> Ctx(uint32_t v) // a context's value: 4 big-endian bytes
    {
        return { uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v) };
    }

    uint64_t Xuid(int n) { return 0x0009000000000000ull + uint64_t(n); }

    using IdList = std::vector<uint64_t>;

    IdList Ids(const std::optional<std::vector<live::GameSessionInfo>>& sessions)
    {
        IdList ids;
        if (sessions)
            for (const auto& s : *sessions)
                ids.push_back(s.id);
        return ids;
    }
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2)
        return 2;
    constexpr uint32_t kCtxMode = 0x10000001, kCtxMap = 0x10000002, kMm = 0x8;
    live::Config config;
    config.host = "127.0.0.1";
    config.port = uint16_t(std::atoi(argv[1]));
    config.client = "matchmaking_client_test";
    config.titleId = 0x4D5307E6;
    config.voiceDevices = false;
    live::Start(config);
    live::SetEventHandler([](const live::Event& e) {
        std::lock_guard lock(g_mutex);
        g_events.push_back(e);
        g_cv.notify_all();
    });
    if (!live::Connect())
    {
        std::printf("FAIL: no server on port %s\n", argv[1]);
        return 1;
    }
    const char* names[4] = { "Host0", "Host1", "Join2", "Seeker3" };
    for (uint32_t u = 0; u < 4; u++)
        if (const auto error = live::SignIn(u, Xuid(int(u) + 1), names[u]))
        {
            std::printf("FAIL: sign-in %u: %s\n", u, error->c_str());
            return 1;
        }

    // ---- ranked search and operators ----
    // B (user 1, mode 9) is created first and joined by user 2 (two members); A (user 0, mode 5) is newer with one.
    const uint64_t sidB = 0x8000000000000B01ull, sidA = 0x8000000000000A01ull;
    CHECK(!live::CreateGameSession(1, sidB, kMm, 4, 0));
    CHECK(!live::SetGameSessionAttributes(1, sidB, { { kCtxMode, Ctx(9) }, { kCtxMap, Ctx(2) } }));
    CHECK(!live::JoinGameSession(1, sidB, { Xuid(3) }));
    std::this_thread::sleep_for(std::chrono::milliseconds(1100)); // (the server dates a session in seconds)
    CHECK(!live::CreateGameSession(0, sidA, kMm, 4, 0));
    CHECK(!live::SetGameSessionAttributes(0, sidA, { { kCtxMode, Ctx(5) }, { kCtxMap, Ctx(2) } }));

    std::string error;
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10)) == IdList{ sidA, sidB }));               // default: newest first
    live::SessionQuery fullest;
    fullest.rank = "fullest";
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10, fullest)) == IdList{ sidB, sidA }));       // most members first
    live::SessionQuery gt;
    gt.ops[kCtxMode] = { ">", 6 };
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10, gt)) == IdList{ sidB }));                    // mode > 6
    live::SessionQuery le;
    le.ops[kCtxMode] = { "<=", 5 };
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10, le)) == IdList{ sidA }));                    // mode <= 5
    live::SessionQuery ne;
    ne.ops[kCtxMode] = { "!=", 5 };
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10, ne)) == IdList{ sidB }));
    live::SessionQuery eq;
    eq.ops[kCtxMode] = { "==", 5 };
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10, eq)) == IdList{ sidA }));                    // numeric ==
    CHECK((Ids(live::SearchGameSessions(3, { { kCtxMap, Ctx(2) } }, 1, 10, eq)) == IdList{ sidA })); // plain filter + op
    CHECK((Ids(live::SearchGameSessions(3, { { kCtxMap, Ctx(3) } }, 1, 10)).empty()));            // plain bytes must equal
    live::SessionQuery closest;
    closest.rank = "closest";
    closest.rankBy = kCtxMode;
    closest.rankTarget = 8;
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10, closest)) == IdList{ sidB, sidA }));        // 9 is nearer to 8
    closest.rankTarget = 4;
    CHECK((Ids(live::SearchGameSessions(3, {}, 1, 10, closest)) == IdList{ sidA, sidB }));
    live::SessionQuery bad;
    bad.rank = "closest"; // no rank_by: the server refuses
    error.clear();
    CHECK(!live::SearchGameSessions(3, {}, 1, 10, bad, &error) && !error.empty());
    CHECK(Ids(live::SearchGameSessions(3, {}, 4, 10)).empty());                                     // 4 open slots: none has them
    // a search result carries what a title's XSESSION_SEARCHRESULT needs
    if (const auto found = live::SearchGameSessions(3, {}, 1, 10, fullest); found && !found->empty())
    {
        const auto& s = found->front();
        CHECK(s.id == sidB && s.host == Xuid(2) && s.members.size() == 2 && s.publicSlots == 4);
        CHECK(s.attributes.count(kCtxMode) && s.attributes.at(kCtxMode) == Ctx(9));
    }
    else
        CHECK(false);

    // ---- the queue: a group is formed, one host creates, the other joins ----
    live::DeleteGameSession(0, sidA);
    live::DeleteGameSession(1, sidB);
    live::MatchRequest request;
    request.filters = { { kCtxMode, Ctx(7) } };
    request.minPlayers = 2;
    request.maxPlayers = 2;
    request.timeoutSeconds = 20;
    error.clear();
    const auto t0 = live::QueueMatch(0, request, &error);
    const auto t3 = live::QueueMatch(3, request, &error);
    CHECK(t0 && t3 && *t0 != *t3);
    const auto first = NextMatchEvent();
    CHECK(first && first->kind == live::EventKind::MatchFound && first->host && first->players.size() == 2);
    if (first && first->host)
    {
        CHECK(first->ticket == *t0 && first->user == 0 && first->players.front() == Xuid(1));
        const uint64_t sidQ = 0x8000000000000C01ull;
        CHECK(!live::CreateGameSession(first->user, sidQ, kMm, 3, 0));
        CHECK(!live::SetGameSessionAttributes(first->user, sidQ, { { kCtxMode, Ctx(7) } }));
        const auto second = NextMatchEvent();
        CHECK(second && second->kind == live::EventKind::MatchFound && !second->host && second->user == 3 &&
              second->ticket == *t3 && second->session && second->session->id == sidQ &&
              second->session->host == Xuid(1));
        // (the joiner's seat is held for it) a session now exists: a new ticket with the same filters is placed into it at once
        const auto t2 = live::QueueMatch(2, request, &error);
        const auto third = NextMatchEvent();
        CHECK(t2 && third && third->kind == live::EventKind::MatchFound && !third->host && third->user == 2 &&
              third->session && third->session->id == sidQ);
        live::DeleteGameSession(0, sidQ);
    }

    // ---- cancel and timeout ----
    live::MatchRequest lonely;
    lonely.filters = { { kCtxMode, Ctx(99) } };
    lonely.minPlayers = 2;
    lonely.timeoutSeconds = 20;
    const auto tc = live::QueueMatch(1, lonely, &error);
    CHECK(tc.has_value());
    CHECK(tc && !live::CancelMatch(1, *tc));
    CHECK(tc && live::CancelMatch(1, *tc).has_value());                                    // gone: an error text
    CHECK(!NextMatchEvent(500));                                                            // a cancel sends nothing
    lonely.timeoutSeconds = 1;
    const auto tt = live::QueueMatch(1, lonely, &error);
    const auto timeout = NextMatchEvent(5000);
    CHECK(tt && timeout && timeout->kind == live::EventKind::MatchTimeout && timeout->ticket == *tt && timeout->user == 1);
    live::MatchRequest wrong = lonely;
    wrong.players = 0; // the server: players 1-64
    error.clear();
    CHECK(!live::QueueMatch(1, wrong, &error) && !error.empty());

    live::Stop();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0; // a plain return: live::Stop joins every client thread (the voice thread's was missed)
}
