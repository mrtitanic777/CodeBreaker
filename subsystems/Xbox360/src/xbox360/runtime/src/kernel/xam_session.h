#pragma once

#include <cstdint>
#include <optional>

// What a title's sessions are, for the XGI messages that ask about them (app 0xFB): kept from the create, join, leave,
// start, end and modify messages (kernel/xam_matchmaking.h has their layouts), on Xbox LIVE or not.
namespace kernel::sessions
{
    // XSessionCreate succeeded: `buffer` is its message, filled.
    void Created(uint32_t buffer);
    // Another session message, seen before it is answered.
    void Seen(uint32_t message, uint32_t buffer, uint32_t length);
    // The answer to the messages that read or move a session; nullopt for any other:
    //   0xB001A XSessionArbitrationRegister { session object, flags, nonce (64 bits), 300, size of the results,
    //                                  XSESSION_REGISTRATION_RESULTS* }
    //   0xB001B XSessionSearchByID   { user index, XNKID, size of the results, XSESSION_SEARCHRESULT_HEADER* }
    //   0xB001D XSessionGetDetails   { session object, DWORD* size, XSESSION_LOCAL_DETAILS* }
    //   0xB001E XSessionMigrateHost  { session object, user index, XSESSION_INFO* }
    // INFER: the layouts from Gears of War 3's requests (issue 17), not from XAM's handlers.
    std::optional<uint32_t> Answer(uint32_t message, uint32_t buffer, uint32_t length);
}
