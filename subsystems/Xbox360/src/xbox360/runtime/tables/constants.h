// tables/constants.h -- the SDK constants the runtime uses, by name: the values a title passes in and gets back.
//
// Clean-room facts (docs/xbox360/runtime.md, 3.3): the console's published numbers (error codes, notification IDs, profile
// setting IDs, flags), written down as the runtime relies on them. `codebreaker xbox sdk-import` checks each against an
// installed SDK (src/recompile/sdk_tables_test.cpp); nothing here comes from SDK files.
#pragma once

#include <cstdint>

namespace tables
{
    struct Constant
    {
        const char* name;
        uint32_t value;
    };

    inline constexpr Constant kConstants[] = {
        { "DLL_PROCESS_ATTACH", 0x00000001 },
        { "DLL_PROCESS_DETACH", 0x00000000 },
        { "ERROR_FUNCTION_FAILED", 0x0000065B },
        { "ERROR_INVALID_PARAMETER", 0x00000057 },
        { "ERROR_IO_INCOMPLETE", 0x000003E4 },
        { "ERROR_IO_PENDING", 0x000003E5 },
        { "ERROR_NOT_FOUND", 0x00000490 },
        { "ERROR_NO_SUCH_USER", 0x00000525 },
        { "ERROR_OUTOFMEMORY", 0x0000000E },
        { "EXCEPTION_EXECUTE_HANDLER", 0x00000001 },
        { "E_INVALIDARG", 0x80070057 },
        { "E_NOTIMPL", 0x80004001 },
        { "SO_BROADCAST", 0x00000020 },
        { "SO_LINGER", 0x00000080 },
        { "STATUS_INVALID_HANDLE", 0xC0000008 },
        { "STATUS_PENDING", 0x00000103 },
        { "S_FALSE", 0x00000001 },
        { "S_OK", 0x00000000 },
        { "TCP_NODELAY", 0x00000001 },
        { "WSAEALREADY", 0x00002735 },
        { "WSAEMSGSIZE", 0x00002738 },
        { "WSANOTINITIALISED", 0x0000276D },
        { "WSASYSNOTREADY", 0x0000276B },
        { "WSA_WAIT_FAILED", 0xFFFFFFFF },
        { "WSA_WAIT_IO_COMPLETION", 0x000000C0 },
        { "WSA_WAIT_TIMEOUT", 0x00000102 },
        { "XACHIEVEMENT_DETAILS_ACHIEVED", 0x00020000 },
        { "XBACKGROUND_DOWNLOAD_MODE_AUTO", 0x00000002 },
        { "XBDM_NOERR", 0x02DA0000 },
        { "XINPUT_GAMEPAD_TRIGGER_THRESHOLD", 0x0000001E },
        { "XNET_GET_XNADDR_ETHERNET", 0x00000002 },
        { "XNET_GET_XNADDR_ONLINE", 0x00000080 },
        { "XNET_GET_XNADDR_TROUBLESHOOT", 0x00008000 },
        { "XN_LIVE_INVITE_ACCEPTED", 0x02000002 },
        { "XN_SYS_SIGNINCHANGED", 0x0000000A },
        { "XONLINE_E_LOGON_CONNECTION_LOST", 0x80151004 },
        { "XONLINE_E_LOGON_NOT_LOGGED_ON", 0x80151802 },
        { "XONLINE_E_LOGON_NO_NETWORK_CONNECTION", 0x80151000 },
        { "XONLINE_NAT_OPEN", 0x00000001 },
        { "XONLINE_S_LOGON_CONNECTION_ESTABLISHED", 0x001510F0 },
        { "XONLINE_S_LOGON_DISCONNECTED", 0x001510F1 },
        { "XPARTY_USER_ISLOCAL", 0x00000001 },
        { "XPROFILE_GAMERCARD_CRED", 0x10040006 },
        { "XPROFILE_GAMERCARD_MOTTO", 0x402C0011 },
        { "XPROFILE_GAMERCARD_REP", 0x5004000B },
        { "XPROFILE_GAMERCARD_ZONE", 0x10040004 },
        { "XSESSION_SEARCH_MAX_IDS", 0x00000064 },
        { "XSESSION_SEARCH_MAX_PARAMS", 0x0000001E },
        { "XSESSION_SEARCH_MAX_RETURNS", 0x00000032 },
        { "XSTORAGE_MAX_MEMORY_BUFFER_SIZE", 0x05F5E100 },
        { "XUSER_DATA_TYPE_INT32", 0x00000001 },
        { "XUSER_DATA_TYPE_NULL", 0x000000FF },
    };
}
