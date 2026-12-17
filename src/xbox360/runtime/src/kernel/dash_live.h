#pragma once

// The dashboard's XAM (Native Dashboard's NativeDashNextToast / NativeDashParty* exports, its versions/17559/games.cpp):
// a console has one XAM, whose toasts show over the running title and whose Xbox LIVE Party is the Guide's in every
// title. When this title runs inside Native Dashboard (logging::InHostProcess) and the dashboard has these exports,
// its toasts (friend requests, messages, party invites, friends online) show in this runtime's system UI and the
// Guide's Invite to Party / Join Party use its party, whose invites real consoles read. Otherwise Available() is
// false and the runtime keeps its own (kernel/xam_live.cpp, live/client.h).

#include <cstdint>

namespace kernel::dashlive
{
    bool Available();
    // XamPartySendInvite / XamPartyJoinEx (a party invite's session, else the inviter's party): the HRESULT.
    uint32_t PartyInvite(uint32_t user, uint64_t xuid);
    uint32_t PartyJoin(uint32_t user, uint64_t inviter);

    // A title's awards kept by the dashboard's XAM (NativeDashAwardGamerPicture / NativeDashAwardAvatarAsset: the gamer
    // picture package and the profile's avatar award records, with XAM's toasts), given the title's SPA first
    // (NativeDashTitleSpa, once). AwardsAvailable() false: the dashboard has none of these (not hosted, or older).
    bool AwardsAvailable();
    // XamWriteGamerTile with fAward (XUserAwardGamerPicture): a Win32 error.
    uint32_t AwardGamerPicture(uint32_t user, uint32_t title, uint32_t largeTile, uint32_t smallTile);
    // XGI 0xB0071 for one { user, award id } (XUserAwardAvatarAssets): 1 newly awarded, 0 before, -1 no profile there.
    int AwardAvatarAsset(uint32_t user, uint32_t title, uint32_t award);
}
