// The title as a module of Native Dashboard's process (x360.cmake: <title>.title.dll beside <title>.exe): one console,
// as on an Xbox 360, where a title runs under the system's XAM instead of being a console of its own. The dashboard
// (Native versions/17559/games.cpp) sets its environment first (NATIVE_DASH_HOST_WINDOW, NATIVE_DASH_PROFILES,
// NATIVE_DASH_SIGNED_IN, NATIVE_DASH_SIGNIN_FILE, NATIVE_DASH_LIVE_SERVER, NATIVE_DASH_LIVE_KEY,
// NATIVE_DASH_ONLINE_XUIDS), loads this module (whose C runtime reads that environment as it starts) and calls
// X360RunTitle on a thread of its own: the title's window is a child of the dashboard's, its profiles, sign-ins,
// Xbox LIVE server, LIVE key and accounts are the dashboard's. When the title ends (or goes to the dashboard, or the
// console is turned off) the runtime calls `onEnd` with logging::kEndToDashboard / kEndConsoleOff / a failure code;
// the dashboard ends the process there (starting itself again at its home for kEndToDashboard), as the console
// reloads the dashboard after a title.
//
// NATIVE_DASH_JOIN_FRIEND ("<user>:<friend's XUID>", hex): the dashboard's Guide launched this title from a friend's
// Join Session (Guide.Friends 0x9010BFD8 -> 0x9010ADC8: XamContentLaunchImageInternalEx with flag 0x20000). XAM then
// hands the title the friend's session as an accepted invite (INFER: flag 0x20000's handling is not decompiled): here,
// once that user is on Xbox LIVE, the Guide's Join Game (guide::host::JoinGame: the server's join_game, then
// XN_LIVE_INVITE_ACCEPTED and XInviteGetAcceptedInfo for the title).
#include "log.h"

#include "guide/host.h"
#include "live/client.h"

#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

int RunTitleHost(const std::filesystem::path& folder); // main.cpp

namespace
{
    void JoinFriendAfterLaunch()
    {
        const char* v = std::getenv("NATIVE_DASH_JOIN_FRIEND");
        if (!v || !*v)
            return;
        const std::string text = v;
        _putenv_s("NATIVE_DASH_JOIN_FRIEND", "");
        const size_t colon = text.find(':');
        if (colon == std::string::npos)
            return;
        const uint32_t user = uint32_t(std::strtoul(text.substr(0, colon).c_str(), nullptr, 10));
        const uint64_t xuid = std::strtoull(text.substr(colon + 1).c_str(), nullptr, 16);
        std::thread([user, xuid] {
            // OURS: up to 2 minutes for the title to start and its user to sign in to Xbox LIVE.
            for (int i = 0; i < 240; i++)
            {
                if (live::SignedIn(user))
                {
                    // The title's own listener needs a moment after the sign-in (OURS: 3 s).
                    Sleep(3000);
                    const bool ok = guide::host::JoinGame(user, xuid, 0, false);
                    Log("Title: Join Session with {:016X} for user {}: {}", xuid, user,
                        ok ? "the session handed to the title" : "not joined (log above)");
                    return;
                }
                Sleep(500);
            }
            Log("Title: Join Session with {:016X}: user {} never signed in to Xbox LIVE", xuid, user);
        }).detach();
    }
}

extern "C" __declspec(dllexport) int X360RunTitle(const wchar_t* folder, void (*onEnd)(unsigned code))
{
    logging::SetEndHandler(onEnd);
    JoinFriendAfterLaunch();
    return RunTitleHost(std::filesystem::path(folder));
}
