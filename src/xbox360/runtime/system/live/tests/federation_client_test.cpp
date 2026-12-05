// Client-level test of federated session search and join (live/client.h: SearchGameSessions asks for the linked servers'
// sessions, GameSessionInfo::remote / server, JoinGameSession sends "server" for a remote result) against two linked
// XboxLIVE servers (run_federation_test.py starts them: a.test and b.test).
//   federation_client_test.exe host <port of a.test>   hosts a matchmaking session on a.test, then waits for commands on stdin
//   federation_client_test.exe seek <port of b.test>   searches from b.test, finds the host's session, joins it
// One process is one connection, so the two roles are two processes; the script ties them together:
//   host prints "HOSTED <session id>"; the script starts `seek <port> <id>`; when that has joined it writes "check" to the
//   host (which tests that the remote player is in its session) and then "quit".
#include "live/client.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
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

    constexpr uint32_t kMm = 0x8, kCtxMode = 0x10000001;
    constexpr uint32_t kTitle = 0x4D5307E6;

    uint64_t Xuid(int n) { return 0x0009000000000000ull + uint64_t(n); }
    bool IsFederated(uint64_t xuid) { return (xuid >> 48) == 0xFED0; }
    std::vector<uint8_t> Ctx(uint32_t v) { return { uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v) }; }

    bool Begin(const char* role, const char* port, const char* name, int user)
    {
        live::Config config;
        config.host = "127.0.0.1";
        config.port = uint16_t(std::atoi(port));
        config.client = std::string("federation_client_test_") + role;
        config.titleId = kTitle;
        config.voiceDevices = false;
        live::Start(config);
        if (!live::Connect())
        {
            std::printf("FAIL: no server on port %s\n", port);
            return false;
        }
        if (const auto error = live::SignIn(0, Xuid(user), name))
        {
            std::printf("FAIL: sign-in: %s\n", error->c_str());
            return false;
        }
        return true;
    }

    int Host(const char* port)
    {
        if (!Begin("host", port, "Alice", 1))
            return 1;
        const uint64_t sid = 0x8000000000000F01ull;
        CHECK(!live::CreateGameSession(0, sid, kMm, 4, 0));
        CHECK(!live::SetGameSessionAttributes(0, sid, { { kCtxMode, Ctx(5) } }));
        std::printf("HOSTED %016llX\n", static_cast<unsigned long long>(sid));
        std::fflush(stdout);
        std::string line;
        while (std::getline(std::cin, line))
        {
            if (line == "check")
            {
                // the seeker of the other server is a member, as its mapped (FED0...) XUID
                bool ok = false;
                for (int i = 0; i < 50 && !ok; i++)
                {
                    const auto s = live::GameSession(0, sid);
                    ok = s && !s->remote && s->members.size() == 2;
                    if (ok)
                        for (const uint64_t m : s->members)
                            if (m != Xuid(1))
                                ok = IsFederated(m);
                    if (!ok)
                        std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                CHECK(ok);
                std::printf("host checked\n");
                std::fflush(stdout);
            }
            else if (line == "quit")
                break;
        }
        live::DeleteGameSession(0, sid);
        live::Stop();
        std::printf("%d checks, %d failures\n", g_checks, g_failures);
        return g_failures ? 1 : 0;
    }

    int Seek(const char* port, uint64_t remoteId)
    {
        if (!Begin("seek", port, "Bob", 2))
            return 1;
        // a local session of b.test next to the remote one: user 1 of this connection hosts it
        const uint64_t localId = 0x8000000000000F02ull;
        CHECK(!live::SignIn(1, Xuid(3), "Carol"));
        CHECK(!live::CreateGameSession(1, localId, kMm, 4, 0));
        CHECK(!live::SetGameSessionAttributes(1, localId, { { kCtxMode, Ctx(5) } }));

        const auto found = live::SearchGameSessions(0, {}, 1, 10);
        CHECK(found && found->size() == 2);
        const live::GameSessionInfo* remote = nullptr;
        const live::GameSessionInfo* local = nullptr;
        if (found)
            for (const auto& s : *found)
                (s.id == remoteId ? remote : local) = &s;
        CHECK(remote && remote->remote && remote->server == "a.test" && IsFederated(remote->host));
        CHECK(remote && remote->titleId == kTitle && remote->publicSlots == 4 && remote->attributes.count(kCtxMode));
        CHECK(local && local->id == localId && !local->remote && local->server.empty() && local->host == Xuid(3));

        // XSessionSearchByIds on the unjoined remote result answers as the search showed it
        const auto byId = live::GameSession(0, remoteId);
        CHECK(byId && byId->remote && byId->server == "a.test" && IsFederated(byId->host));

        // joining a local session works as before (no "server")
        CHECK(!live::JoinGameSession(0, localId, { Xuid(2) }));
        const auto localNow = live::GameSession(0, localId);
        CHECK(localNow && !localNow->remote && localNow->members.size() == 2);
        CHECK(!live::LeaveGameSession(0, localId, { Xuid(2) }));

        // joining the remote one: the client names the server by itself
        CHECK(!live::JoinGameSession(0, remoteId, { Xuid(2) }));
        const auto joined = live::GameSession(0, remoteId);
        CHECK(joined && !joined->remote && joined->members.size() == 2 && IsFederated(joined->host));
        // a session id that no server has: refused (the client does not make up a server for it)
        CHECK(live::JoinGameSession(0, 0x8000000000000F99ull, { Xuid(2) }).has_value());

        std::printf("JOINED\n");
        std::fflush(stdout);
        // stay in it until the host has checked (the script reads the line above, then closes our stdin)
        std::string line;
        while (std::getline(std::cin, line))
            if (line == "leave")
                break;
        const auto left = live::LeaveGameSession(0, remoteId, { Xuid(2) });
        if (left)
            std::printf("leave: %s\n", left->c_str());
        CHECK(!left);
        live::DeleteGameSession(1, localId);
        live::Stop();
        std::printf("%d checks, %d failures\n", g_checks, g_failures);
        return g_failures ? 1 : 0;
    }
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc >= 3 && std::string(argv[1]) == "host")
        return Host(argv[2]);
    if (argc >= 4 && std::string(argv[1]) == "seek")
        return Seek(argv[2], std::strtoull(argv[3], nullptr, 16));
    return 2;
}
