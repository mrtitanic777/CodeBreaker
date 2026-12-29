/* lmerrlog.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define LOGFLAGS_FORWARD 0x00000000L
#define LOGFLAGS_BACKWARD 0x00000001L
#define LOGFLAGS_SEEK 0x00000002L
typedef struct _HLOG { DWORD time; DWORD last_flags; DWORD offset; DWORD rec_offset; } HLOG;
typedef HLOG *PHLOG;
typedef HLOG *LPHLOG;
#define ERRLOG_BASE 3100L
#define ERRLOG2_BASE 5700L
typedef struct _ERROR_LOG { DWORD el_len; DWORD el_reserved; DWORD el_time; DWORD el_error; LPWSTR el_name; LPWSTR el_text; LPBYTE el_data; DWORD el_data_size; DWORD el_nstrings; } ERROR_LOG;
typedef ERROR_LOG *PERROR_LOG;
typedef ERROR_LOG *LPERROR_LOG;
NET_API_STATUS NET_API_FUNCTION NetErrorLogClear( LPCWSTR, LPCWSTR, LPBYTE );
NET_API_STATUS NET_API_FUNCTION NetErrorLogRead( LPCWSTR, LPWSTR, LPHLOG, DWORD, LPDWORD, DWORD, DWORD, LPBYTE *, DWORD, LPDWORD, LPDWORD );
NET_API_STATUS NET_API_FUNCTION NetErrorLogWrite( LPBYTE, DWORD, LPCWSTR, LPBYTE, DWORD, LPBYTE, DWORD, LPBYTE );
