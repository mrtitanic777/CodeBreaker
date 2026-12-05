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
#include "log.h"

#include <windows.h>

#include <filesystem>

int RunTitleHost(const std::filesystem::path& folder); // main.cpp

extern "C" __declspec(dllexport) int X360RunTitle(const wchar_t* folder, void (*onEnd)(unsigned code))
{
    logging::SetEndHandler(onEnd);
    return RunTitleHost(std::filesystem::path(folder));
}
