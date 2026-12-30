// XSessionGetDetails, XSessionMigrateHost and XSessionSearchByID (xam_session.h).

#include "kernel/xam_session.h"

#include "kernel/objects.h"
#include "kernel/overlapped.h"
#include "kernel/users.h"
#include "kernel/xam_matchmaking.h"
#include "log.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace kernel
{
    uint32_t WriteTitleXnAddr(uint32_t address);                                          // xam_net.cpp
    std::map<uint32_t, std::vector<uint8_t>> UserMatchmakingValues(uint32_t user);  // xam_msg.cpp
}

namespace
{
    constexpr uint32_t kInvalidArgument = 0x80070057, kInsufficientBuffer = 0x8007007A;
    constexpr uint32_t kSessionInfoSize = 0x3C;             // XSESSION_INFO: XNKID, XNADDR (0x24), XNKEY
    constexpr uint32_t kDetailsSize = 0x80, kMemberSize = 0x10; // XSESSION_LOCAL_DETAILS, XSESSION_MEMBER
    constexpr uint32_t kMemberPrivateSlot = 1;
    constexpr uint32_t kNoUser = 0xFF;                      // XUSER_INDEX_NONE
    constexpr uint32_t kContextGameType = 0x800A, kContextGameMode = 0x800B;
    enum State : uint32_t { kLobby = 0, kInGame = 2, kReporting = 3 };

    struct Member
    {
        uint64_t xuid = 0;
        uint32_t user = kNoUser;
        uint32_t flags = 0;
    };

    struct Session
    {
        uint32_t host = kNoUser;
        uint32_t flags = 0, publicSlots = 0, privateSlots = 0;
        uint32_t state = kLobby;
        uint32_t gameType = 0, gameMode = 0;
        uint64_t nonce = 0;
        std::array<uint8_t, kSessionInfoSize> info{};
        std::vector<Member> members;
    };

    std::mutex g_mutex;
    std::map<uint32_t, Session> g_sessions; // by the title's session object

    uint32_t Context(uint32_t user, uint32_t id)
    {
        const auto values = kernel::UserMatchmakingValues(user);
        const auto it = values.find(id);
        if (it == values.end() || it->second.size() != 4)
            return 0;
        const auto& v = it->second;
        return uint32_t(v[0]) << 24 | uint32_t(v[1]) << 16 | uint32_t(v[2]) << 8 | v[3];
    }

    uint32_t GetDetails(uint32_t buffer)
    {
        auto& mem = guest::g_memory;
        const uint32_t sizePtr = mem.Read32(buffer + 4), results = mem.Read32(buffer + 8);
        if (sizePtr == 0)
            return kInvalidArgument;
        std::lock_guard lock(g_mutex);
        const auto it = g_sessions.find(mem.Read32(buffer));
        if (it == g_sessions.end())
            return kInvalidArgument;
        const Session& s = it->second;
        const uint32_t size = mem.Read32(sizePtr), needed = kDetailsSize + uint32_t(s.members.size()) * kMemberSize;
        mem.Write32(sizePtr, needed);
        if (results == 0 || size < kDetailsSize)
            return kInsufficientBuffer;
        const uint32_t returned = std::min<uint32_t>(uint32_t(s.members.size()), (size - kDetailsSize) / kMemberSize);
        const uint32_t privateUsed = uint32_t(std::count_if(s.members.begin(), s.members.end(),
                                                            [](const Member& m) { return m.flags & kMemberPrivateSlot; }));
        const uint32_t publicUsed = uint32_t(s.members.size()) - privateUsed;
        const uint32_t words[11] = { s.host, s.gameType, s.gameMode, s.flags, s.publicSlots, s.privateSlots,
                                     s.publicSlots - std::min(publicUsed, s.publicSlots),
                                     s.privateSlots - std::min(privateUsed, s.privateSlots),
                                     uint32_t(s.members.size()), returned, s.state };
        std::memset(mem.Translate(results), 0, kDetailsSize);
        for (uint32_t i = 0; i < 11; i++)
            mem.Write32(results + i * 4, words[i]);
        mem.Write64(results + 0x30, s.nonce);
        std::memcpy(mem.Translate(results + 0x38), s.info.data(), s.info.size());
        std::memcpy(mem.Translate(results + 0x74), s.info.data(), 8); // xnkidArbitration: never migrated on a server
        mem.Write32(results + 0x7C, results + kDetailsSize);
        for (uint32_t i = 0; i < returned; i++)
        {
            const uint32_t at = results + kDetailsSize + i * kMemberSize;
            mem.Write64(at, s.members[i].xuid);
            mem.Write32(at + 8, s.members[i].user);
            mem.Write32(at + 12, s.members[i].flags);
        }
        return kernel::kErrorSuccess;
    }

    // Who is in the session, by console: this console's players together, and each other player as a console of their
    // own, whose machine id is their XUID (as NetDll_XNetXnAddrToMachineId gives it, kernel/xam_net.cpp). There is no
    // server that could find a console missing or not to be trusted, so all are registered and trusted: a host removes
    // the players who are not.
    uint32_t ArbitrationRegister(uint32_t buffer)
    {
        auto& mem = guest::g_memory;
        constexpr uint32_t kHeader = 8, kRegistrant = 0x18;
        const uint32_t size = mem.Read32(buffer + 0x14), results = mem.Read32(buffer + 0x18);
        if (results == 0)
            return kInvalidArgument;
        std::lock_guard lock(g_mutex);
        const auto it = g_sessions.find(mem.Read32(buffer));
        if (it == g_sessions.end())
            return kInvalidArgument;
        std::vector<std::vector<uint64_t>> consoles;
        std::vector<uint64_t> here;
        for (const Member& m : it->second.members)
            if (m.user != kNoUser)
                here.push_back(m.xuid);
            else
                consoles.push_back({ m.xuid });
        if (!here.empty())
            consoles.insert(consoles.begin(), std::move(here));
        uint32_t users = results + kHeader + uint32_t(consoles.size()) * kRegistrant;
        if (users - results + uint32_t(it->second.members.size()) * 8 > size)
            return kInsufficientBuffer;
        mem.Write32(results, uint32_t(consoles.size()));
        mem.Write32(results + 4, results + kHeader);
        for (uint32_t i = 0; i < consoles.size(); i++)
        {
            const uint32_t at = results + kHeader + i * kRegistrant;
            mem.Write64(at, consoles[i].front());
            mem.Write32(at + 8, 1);
            mem.Write32(at + 12, uint32_t(consoles[i].size()));
            mem.Write32(at + 16, users);
            mem.Write32(at + 20, 0);
            for (const uint64_t xuid : consoles[i])
            {
                mem.Write64(users, xuid);
                users += 8;
            }
        }
        Log("XSessionArbitrationRegister: {} player(s) on {} console(s)", it->second.members.size(), consoles.size());
        return kernel::kErrorSuccess;
    }

    // The session goes on with this console as its host (or, without a user, with another one the title names).
    uint32_t MigrateHost(uint32_t buffer)
    {
        auto& mem = guest::g_memory;
        const uint32_t user = mem.Read32(buffer + 4), info = mem.Read32(buffer + 8);
        if (info == 0)
            return kInvalidArgument;
        std::lock_guard lock(g_mutex);
        const auto it = g_sessions.find(mem.Read32(buffer));
        if (it == g_sessions.end())
            return kInvalidArgument;
        Session& s = it->second;
        if (user < kernel::users::kMaxUsers)
        {
            std::memcpy(mem.Translate(info), s.info.data(), s.info.size());
            kernel::WriteTitleXnAddr(info + 8);
            s.host = user;
            s.flags |= kernel::matchmaking::kCreateHost;
        }
        else
            s.host = kNoUser;
        std::memcpy(s.info.data(), mem.Translate(info), s.info.size());
        Log("XSessionMigrateHost: {}", user < kernel::users::kMaxUsers ? "this console hosts the session now"
                                                                       : "another console hosts the session now");
        return kernel::kErrorSuccess;
    }
}

namespace kernel::sessions
{
    void Created(uint32_t buffer)
    {
        auto& mem = guest::g_memory;
        const uint32_t user = mem.Read32(buffer + 0x10), info = mem.Read32(buffer + 0x14), nonce = mem.Read32(buffer + 0x18);
        Session s;
        s.flags = mem.Read32(buffer + 4);
        s.publicSlots = mem.Read32(buffer + 8);
        s.privateSlots = mem.Read32(buffer + 0xC);
        s.host = s.flags & matchmaking::kCreateHost ? user : kNoUser;
        s.gameType = Context(user, kContextGameType);
        s.gameMode = Context(user, kContextGameMode);
        if (nonce)
            s.nonce = mem.Read64(nonce);
        if (info)
            std::memcpy(s.info.data(), mem.Translate(info), s.info.size());
        std::lock_guard lock(g_mutex);
        g_sessions[mem.Read32(buffer)] = std::move(s);
    }

    void Seen(uint32_t message, uint32_t buffer, uint32_t length)
    {
        auto& mem = guest::g_memory;
        if (message < matchmaking::kMsgSessionDelete || message > matchmaking::kMsgSessionModify || length < 4)
            return;
        std::lock_guard lock(g_mutex);
        const auto it = g_sessions.find(mem.Read32(buffer));
        if (it == g_sessions.end())
            return;
        Session& s = it->second;
        switch (message)
        {
        case matchmaking::kMsgSessionDelete:
            g_sessions.erase(it);
            break;
        case matchmaking::kMsgSessionStart:
            s.state = kInGame;
            break;
        case matchmaking::kMsgSessionEnd:
            s.state = kLobby; // reporting ends at once: nothing is uploaded in between
            break;
        case matchmaking::kMsgSessionModify:
            if (length < 0x10)
                break;
            s.flags = mem.Read32(buffer + 4);
            s.publicSlots = mem.Read32(buffer + 8);
            s.privateSlots = mem.Read32(buffer + 0xC);
            break;
        case matchmaking::kMsgSessionJoin:
        case matchmaking::kMsgSessionLeave:
        {
            if (length < 0x14)
                break;
            const uint32_t count = mem.Read32(buffer + 4), remote = mem.Read32(buffer + 8), local = mem.Read32(buffer + 0xC);
            const uint32_t privateSlots = mem.Read32(buffer + 0x10);
            if (count == 0 || count > 4 || (remote != 0) == (local != 0))
                break;
            for (uint32_t i = 0; i < count; i++)
            {
                Member m;
                if (remote)
                    m.xuid = mem.Read64(remote + i * 8);
                else
                {
                    m.user = mem.Read32(local + i * 4);
                    if (const auto profile = users::SignedIn(m.user))
                        m.xuid = profile->onlineXuid ? profile->onlineXuid : profile->xuid;
                }
                std::erase_if(s.members, [&](const Member& o) { return o.xuid == m.xuid && o.user == m.user; });
                if (message == matchmaking::kMsgSessionLeave)
                    continue;
                if (privateSlots && mem.Read32(privateSlots + i * 4))
                    m.flags |= kMemberPrivateSlot;
                s.members.push_back(m);
            }
            break;
        }
        }
    }

    std::optional<uint32_t> Answer(uint32_t message, uint32_t buffer, uint32_t length)
    {
        switch (message)
        {
        case 0x000B001A:
            return length < 0x1C ? kInvalidArgument : ArbitrationRegister(buffer);
        case 0x000B001B:
            return length < 0x14 ? kInvalidArgument : matchmaking::SessionSearchById(buffer);
        case 0x000B001D:
            return length < 0xC ? kInvalidArgument : GetDetails(buffer);
        case 0x000B001E:
            return length < 0xC ? kInvalidArgument : MigrateHost(buffer);
        default:
            return std::nullopt;
        }
    }
}
