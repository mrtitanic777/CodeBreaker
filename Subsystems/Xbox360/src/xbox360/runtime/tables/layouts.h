// tables/layouts.h -- the console's structure layouts the runtime reads and writes in guest memory: sizes and offsets.
//
// Clean-room facts (docs/xbox360/runtime.md, 3.3): the big-endian, 32-bit layout of each structure a title shares with XAM,
// written down as the runtime relies on them (the kernel/*.cpp comments). `codebreaker xbox sdk-import` checks each against
// an installed SDK (src/recompile/sdk_tables_test.cpp); nothing here comes from SDK files.
#pragma once

#include <cstdint>

namespace tables
{
    // field nullptr: the structure's size.
    struct LayoutFact
    {
        const char* type;
        const char* field;
        uint32_t value;
    };

    inline constexpr LayoutFact kLayouts[] = {
        { "XOVERLAPPED", nullptr, 0x1C },
        { "XOVERLAPPED", "InternalLow", 0x0 },
        { "XOVERLAPPED", "InternalHigh", 0x4 },
        { "XOVERLAPPED", "InternalContext", 0x8 },
        { "XOVERLAPPED", "hEvent", 0xC },
        { "XOVERLAPPED", "pCompletionRoutine", 0x10 },
        { "XOVERLAPPED", "dwCompletionContext", 0x14 },
        { "XOVERLAPPED", "dwExtendedError", 0x18 },
        { "XINPUT_GAMEPAD", nullptr, 0xC },
        { "XINPUT_GAMEPAD", "wButtons", 0x0 },
        { "XINPUT_GAMEPAD", "bLeftTrigger", 0x2 },
        { "XINPUT_GAMEPAD", "bRightTrigger", 0x3 },
        { "XINPUT_GAMEPAD", "sThumbLX", 0x4 },
        { "XINPUT_GAMEPAD", "sThumbLY", 0x6 },
        { "XINPUT_GAMEPAD", "sThumbRX", 0x8 },
        { "XINPUT_GAMEPAD", "sThumbRY", 0xA },
        { "XINPUT_STATE", nullptr, 0x10 },
        { "XINPUT_STATE", "dwPacketNumber", 0x0 },
        { "XINPUT_STATE", "Gamepad", 0x4 },
        { "XINPUT_VIBRATION", nullptr, 0x4 },
        { "XINPUT_VIBRATION", "wLeftMotorSpeed", 0x0 },
        { "XINPUT_VIBRATION", "wRightMotorSpeed", 0x2 },
        { "XINPUT_CAPABILITIES", nullptr, 0x14 },
        { "XINPUT_CAPABILITIES", "Type", 0x0 },
        { "XINPUT_CAPABILITIES", "SubType", 0x1 },
        { "XINPUT_CAPABILITIES", "Flags", 0x2 },
        { "XINPUT_CAPABILITIES", "Gamepad", 0x4 },
        { "XINPUT_CAPABILITIES", "Vibration", 0x10 },
        { "XINPUT_KEYSTROKE", nullptr, 0x8 },
        { "XINPUT_KEYSTROKE", "VirtualKey", 0x0 },
        { "XINPUT_KEYSTROKE", "Unicode", 0x2 },
        { "XINPUT_KEYSTROKE", "Flags", 0x4 },
        { "XINPUT_KEYSTROKE", "UserIndex", 0x6 },
        { "XINPUT_KEYSTROKE", "HidCode", 0x7 },
        { "XNKID", nullptr, 0x8 },
        { "XNKID", "ab", 0x0 },
        { "XNADDR", nullptr, 0x24 },
        { "XNADDR", "ina", 0x0 },
        { "XNADDR", "inaOnline", 0x4 },
        { "XNADDR", "wPortOnline", 0x8 },
        { "XNADDR", "abEnet", 0xA },
        { "XNADDR", "abOnline", 0x10 },
        { "XSESSION_INFO", nullptr, 0x3C },
        { "XSESSION_INFO", "sessionID", 0x0 },
        { "XSESSION_INFO", "hostAddress", 0x8 },
        { "XSESSION_INFO", "keyExchangeKey", 0x2C },
        { "XCONTENT_DATA", nullptr, 0x134 },
        { "XCONTENT_DATA", "DeviceID", 0x0 },
        { "XCONTENT_DATA", "dwContentType", 0x4 },
        { "XCONTENT_DATA", "szDisplayName", 0x8 },
        { "XCONTENT_DATA", "szFileName", 0x108 },
        { "XDEVICE_DATA", nullptr, 0x50 },
        { "XDEVICE_DATA", "DeviceID", 0x0 },
        { "XDEVICE_DATA", "DeviceType", 0x4 },
        { "XDEVICE_DATA", "ulDeviceBytes", 0x8 },
        { "XDEVICE_DATA", "ulDeviceFreeBytes", 0x10 },
        { "XDEVICE_DATA", "wszFriendlyName", 0x18 },
        { "XUSER_SIGNIN_INFO", nullptr, 0x28 },
        { "XUSER_SIGNIN_INFO", "xuid", 0x0 },
        { "XUSER_SIGNIN_INFO", "dwInfoFlags", 0x8 },
        { "XUSER_SIGNIN_INFO", "UserSigninState", 0xC },
        { "XUSER_SIGNIN_INFO", "dwGuestNumber", 0x10 },
        { "XUSER_SIGNIN_INFO", "dwSponsorUserIndex", 0x14 },
        { "XUSER_SIGNIN_INFO", "szUserName", 0x18 },
        { "XUSER_DATA", nullptr, 0x10 },
        { "XUSER_DATA", "type", 0x0 },
        { "XUSER_DATA", "nData", 0x8 },
        { "XINVITE_INFO", nullptr, 0x54 },
        { "XINVITE_INFO", "xuidInvitee", 0x0 },
        { "XINVITE_INFO", "xuidInviter", 0x8 },
        { "XINVITE_INFO", "dwTitleID", 0x10 },
        { "XINVITE_INFO", "hostInfo", 0x14 },
        { "XINVITE_INFO", "fFromGameInvite", 0x50 },
    };
}
