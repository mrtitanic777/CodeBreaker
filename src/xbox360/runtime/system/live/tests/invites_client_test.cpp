// Client-level test of live/client.h's game invites and parties (SendGameInvites, InvitePartyToGame, AcceptGameInvite,
// DeclineGameInvite, JoinFriendsGame, Party::max / PartyMember::sessionId) against a running ports server
// (XboxLIVEServer: XboxLIVE.exe ports --port <port> --data <file>). One process is one connection; its four user
// slots are four players.
//   invites_client_test.exe <port>          (run_invites_test.py builds and runs it)
#include "live/client.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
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

    uint64_t Xuid(int n) { return 0x0009000000000000ull + uint64_t(n); }

    template <class F> bool WaitFor(F f, int ms = 3000)
    {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < end)
        {
            if (f())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        return f();
    }

    std::optional<live::Message> InviteOf(uint32_t user)
    {
        for (const live::Message& m : live::Messages(user))
            if (m.kind == "game_invite")
                return m;
        return std::nullopt;
    }
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2)
        return 2;
    constexpr uint32_t kPresence = 0x2, kInvitesDisabled = 0x100;
    live::Config config;
    config.host = "127.0.0.1";
    config.port = uint16_t(std::atoi(argv[1]));
    config.client = "invites_client_test";
    config.titleId = 0x4D5307E6;
    config.voiceDevices = false;
    live::Start(config);
    if (!live::Connect())
    {
        std::printf("FAIL: no server on port %s\n", argv[1]);
        return 1;
    }
    const char* names[4] = { "Host0", "Mate1", "Pal2", "Other3" };
    for (uint32_t u = 0; u < 4; u++)
        if (const auto error = live::SignIn(u, Xuid(int(u) + 1), names[u]))
        {
            std::printf("FAIL: sign-in %u: %s\n", u, error->c_str());
            return 1;
        }
    // The host's friends: users 1 and 2 (user 3 is nobody's friend).
    for (uint32_t u : { 1u, 2u })
    {
        CHECK(!live::AddFriend(0, names[u]));
        CHECK(WaitFor([&] {
            for (const live::Friend& f : live::Friends(u))
                if (f.xuid == Xuid(1) && f.request == "incoming")
                    return true;
            return false;
        }));
        CHECK(!live::AcceptFriend(u, Xuid(1)));
    }

    // ---- a game invite: send, deliver, accept ----
    const uint64_t sid = 0x8000000000000C01ull;
    std::vector<live::InviteResult> results;
    std::string error;
    {
        const auto e = live::SendGameInvites(0, { Xuid(2) }, 0, "x", &results);   // no session yet
        CHECK(e && !e->empty());
    }
    CHECK(!live::CreateGameSession(0, sid, kPresence, 4, 0));
    CHECK(!live::SendGameInvites(0, { Xuid(2), Xuid(3), Xuid(4), Xuid(1) }, sid, "join us", &results));
    CHECK(results.size() == 4);
    if (results.size() == 4)
    {
        CHECK(results[0].xuid == Xuid(2) && results[0].ok);
        CHECK(results[1].xuid == Xuid(3) && results[1].ok);
        CHECK(results[2].xuid == Xuid(4) && !results[2].ok && results[2].error == "not a friend");
        CHECK(results[3].xuid == Xuid(1) && !results[3].ok);
    }
    CHECK(WaitFor([] { return InviteOf(1).has_value() && InviteOf(2).has_value(); }));
    const auto invite = InviteOf(1);
    CHECK(invite && invite->sessionId == sid && invite->from == Xuid(1) && invite->text == "join us");
    CHECK(!InviteOf(3));
    live::InviteInfo info;
    if (invite)
    {
        CHECK(!live::AcceptGameInvite(1, invite->id, info));
        CHECK(info.sessionId == sid && info.host == Xuid(1) && info.inviter == Xuid(1) && info.fromInvite);
        CHECK(info.titleId == 0x4D5307E6 && info.hostGamertag == "Host0");
        error = live::AcceptGameInvite(1, invite->id, info).value_or("");              // used up
        CHECK(!error.empty());
    }
    CHECK(!live::JoinGameSession(1, sid, { Xuid(2) }));                                // the title joins as the invited
    // ---- a declined one, a session that ended ----
    if (const auto second = InviteOf(2))
    {
        CHECK(!live::DeclineGameInvite(2, second->id));
        CHECK(WaitFor([] { return !InviteOf(2); }));
        error = live::AcceptGameInvite(2, second->id, info).value_or("");
        CHECK(!error.empty());
    }
    else
        CHECK(false);
    CHECK(!live::SendGameInvites(0, { Xuid(3) }, sid));
    CHECK(WaitFor([] { return InviteOf(2).has_value(); }));
    const auto third = InviteOf(2);
    CHECK(!live::DeleteGameSession(0, sid));
    if (third)
    {
        error = live::AcceptGameInvite(2, third->id, info).value_or("");
        CHECK(error.find("ended") != std::string::npos);
    }
    error = live::SendGameInvites(0, { Xuid(3) }, sid).value_or("");
    CHECK(error.find("no such session") != std::string::npos);
    // ---- sessions that cannot take invites ----
    CHECK(!live::CreateGameSession(0, sid + 1, 0, 4, 0));
    error = live::SendGameInvites(0, { Xuid(2) }, sid + 1).value_or("");
    CHECK(error.find("private") != std::string::npos);
    CHECK(!live::DeleteGameSession(0, sid + 1));
    CHECK(!live::CreateGameSession(0, sid + 2, kPresence | kInvitesDisabled, 4, 0));
    error = live::SendGameInvites(0, { Xuid(2) }, sid + 2).value_or("");
    CHECK(error.find("disabled") != std::string::npos);
    CHECK(!live::DeleteGameSession(0, sid + 2));

    // ---- Join Game from presence ----
    CHECK(!live::CreateGameSession(0, sid + 3, kPresence, 4, 0));
    CHECK(WaitFor([] {
        for (const live::Friend& f : live::Friends(1))
            if (f.xuid == Xuid(1) && f.sessionId == sid + 3 && f.joinable)
                return true;
        return false;
    }));
    live::InviteInfo joined;
    CHECK(!live::JoinFriendsGame(1, Xuid(1), joined));
    CHECK(joined.sessionId == sid + 3 && joined.host == Xuid(1) && !joined.fromInvite);
    error = live::JoinFriendsGame(3, Xuid(1), joined).value_or("");                    // not a friend
    CHECK(!error.empty());

    // ---- a party: eight at most, the game invites go to all of it ----
    CHECK(!live::CreateParty(0));
    CHECK(!live::InviteToParty(0, Xuid(2)));
    CHECK(!live::InviteToParty(0, Xuid(3)));
    CHECK(!live::JoinParty(1, live::CurrentParty(0) ? live::CurrentParty(0)->id : std::string()));
    CHECK(!live::JoinParty(2, live::CurrentParty(0) ? live::CurrentParty(0)->id : std::string()));
    CHECK(WaitFor([] {
        const auto p = live::CurrentParty(0);
        return p && p->members.size() == 3;
    }));
    if (const auto p = live::CurrentParty(0))
    {
        CHECK(p->max == 8 && p->leader == Xuid(1));
        for (const live::PartyMember& m : p->members)
            if (m.xuid == Xuid(1))
                CHECK(m.sessionId == sid + 3);
            else
                CHECK(m.sessionId == 0);
    }
    CHECK(!live::InvitePartyToGame(0, &results));
    CHECK(results.size() == 2);
    for (const live::InviteResult& r : results)
        CHECK(r.ok);
    CHECK(WaitFor([] { return InviteOf(1).has_value() && InviteOf(2).has_value(); }));
    live::LeaveParty(0);                                                                  // the leader goes: Mate1 leads
    CHECK(WaitFor([] {
        const auto p = live::CurrentParty(1);
        return p && p->leader == Xuid(2) && p->members.size() == 2;
    }));

    live::Stop();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
