/* lmconfig.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef struct _CONFIG_INFO_0 { LPWSTR cfgi0_key; LPWSTR cfgi0_data; } CONFIG_INFO_0;
typedef CONFIG_INFO_0 *PCONFIG_INFO_0;
typedef CONFIG_INFO_0 *LPCONFIG_INFO_0;
NET_API_STATUS NET_API_FUNCTION NetConfigGet( LPCWSTR, LPCWSTR, LPCWSTR, LPBYTE * );
NET_API_STATUS NET_API_FUNCTION NetConfigGetAll( LPCWSTR, LPCWSTR, LPBYTE * );
NET_API_STATUS NET_API_FUNCTION NetConfigSet( LPCWSTR, LPCWSTR, LPCWSTR, DWORD, DWORD, LPBYTE, DWORD );
