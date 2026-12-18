// The dashboard's XAM: see kernel/dash_live.h.

#include "kernel/dash_live.h"

#include "kernel/kernel.h"
#include "kernel/spa.h"
#include "log.h"
#include "xui/system_ui.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <format>
#include <span>
#include <string>
#include <thread>
#include <type_traits>

namespace kernel::dashlive
{
    namespace
    {
        struct Api
        {
            int (*nextToast)(uint32_t*, uint32_t*, char16_t*, uint32_t, char*, uint32_t) = nullptr;
            uint32_t (*partyInvite)(uint32_t, uint64_t) = nullptr;
            uint32_t (*partyJoin)(uint32_t, uint64_t) = nullptr;
            bool complete = false;
        };

        // The dashboard's toasts into this system UI (OURS: taken every 100 ms; XAM queues them itself).
        void PumpToasts(int (*next)(uint32_t*, uint32_t*, char16_t*, uint32_t, char*, uint32_t))
        {
            for (;;)
            {
                uint32_t type = 0, user = 0;
                char16_t text[512];
                char icon[260];
                while (next(&type, &user, text, 512, icon, 260))
                {
                    if (icon[0])
                        xui::QueueCustomNotification(user, text, icon);
                    else
                        xui::QueueNotification(type, user, text);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }

        const Api& Exports()
        {
            static const Api api = [] {
                Api a;
                if (!logging::InHostProcess())
                    return a;
                const HMODULE self = GetModuleHandleW(nullptr);
                auto get = [&](auto& fn, const char* name) {
                    fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(self, name));
                    return fn != nullptr;
                };
                a.complete = get(a.nextToast, "NativeDashNextToast") & get(a.partyInvite, "NativeDashPartyInvite") &
                             get(a.partyJoin, "NativeDashPartyJoin");
                if (a.complete)
                {
                    Log("Live: the dashboard's toasts and Xbox LIVE Party are in use (one XAM for the console)");
                    std::thread(PumpToasts, a.nextToast).detach();
                }
                return a;
            }();
            return api;
        }
    }

    bool Available()
    {
        return Exports().complete;
    }

    namespace
    {
        struct AwardsApi
        {
            int (*titleSpa)(uint32_t, const uint8_t*, size_t) = nullptr;
            uint32_t (*gamerPicture)(uint32_t, uint32_t, uint32_t, uint32_t) = nullptr;
            int (*avatarAsset)(uint32_t, uint32_t, uint32_t) = nullptr;
            bool complete = false;
        };

        const AwardsApi& Awards()
        {
            static const AwardsApi api = [] {
                AwardsApi a;
                if (!logging::InHostProcess())
                    return a;
                const HMODULE self = GetModuleHandleW(nullptr);
                auto get = [&](auto& fn, const char* name) {
                    fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(self, name));
                    return fn != nullptr;
                };
                a.complete = get(a.titleSpa, "NativeDashTitleSpa") & get(a.gamerPicture, "NativeDashAwardGamerPicture") &
                             get(a.avatarAsset, "NativeDashAwardAvatarAsset");
                if (a.complete)
                {
                    // XAM reads the running title's SPA: the dashboard is handed it once
                    const std::span<const uint8_t> spa = kernel::spa::Resource(std::format("{:08X}", kernel::TitleId()));
                    if (spa.empty() || !a.titleSpa(kernel::TitleId(), spa.data(), spa.size()))
                        Log("Live: the dashboard did not take the title's SPA: its awards are not kept");
                    else
                        Log("Live: the title's gamer pictures and avatar awards are the dashboard's");
                }
                return a;
            }();
            return api;
        }
    }

    bool AwardsAvailable()
    {
        return Awards().complete;
    }

    uint32_t AwardGamerPicture(uint32_t user, uint32_t title, uint32_t largeTile, uint32_t smallTile)
    {
        return Awards().complete ? Awards().gamerPicture(user, title, largeTile, smallTile) : 0x32u; // ERROR_NOT_SUPPORTED
    }

    int AwardAvatarAsset(uint32_t user, uint32_t title, uint32_t award)
    {
        return Awards().complete ? Awards().avatarAsset(user, title, award) : -1;
    }

    uint32_t PartyInvite(uint32_t user, uint64_t xuid)
    {
        return Exports().complete ? Exports().partyInvite(user, xuid) : 0x80004005u;
    }

    uint32_t PartyJoin(uint32_t user, uint64_t inviter)
    {
        return Exports().complete ? Exports().partyJoin(user, inviter) : 0x80004005u;
    }
}
