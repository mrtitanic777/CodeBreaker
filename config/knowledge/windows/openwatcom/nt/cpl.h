/* cpl.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define CPL_INIT 1
#define CPL_GETCOUNT 2
#define CPL_INQUIRE 3
#define CPL_SELECT 4
#define CPL_DBLCLK 5
#define CPL_STOP 6
#define CPL_EXIT 7
#define CPL_NEWINQUIRE 8
#define CPL_SETUP 200
#pragma pack( __push, 1 )
typedef struct tagCPLINFO { int idIcon; int idName; int idInfo; LONG_PTR lData; } CPLINFO;
typedef CPLINFO *LPCPLINFO;
typedef struct tagNEWCPLINFOA { DWORD dwSize; DWORD dwFlags; DWORD dwHelpContext; LONG_PTR lData; HICON hIcon; CHAR szName[32]; CHAR szInfo[64]; CHAR szHelpFile[128]; } NEWCPLINFOA;
typedef NEWCPLINFOA *LPNEWCPLINFOA;
typedef struct tagNEWCPLINFOW { DWORD dwSize; DWORD dwFlags; DWORD dwHelpContext; LONG_PTR lData; HICON hIcon; WCHAR szName[32]; WCHAR szInfo[64]; WCHAR szHelpFile[128]; } NEWCPLINFOW;
typedef NEWCPLINFOW *LPNEWCPLINFOW;
#pragma pack( __pop )
