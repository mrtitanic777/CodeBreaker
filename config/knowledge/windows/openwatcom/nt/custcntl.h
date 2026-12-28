/* custcntl.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define CCHCCCLASS 32
#define CCHCCDESC 32
#define CCHCCTEXT 256
#define CCF_NOTEXT 0x00000001L
typedef struct tagCCSTYLEA { DWORD flStyle; DWORD flExtStyle; CHAR szText[CCHCCTEXT]; LANGID lgid; WORD wReserved1; } CCSTYLEA;
typedef CCSTYLEA *LPCCSTYLEA;
typedef struct tagCCSTYLEW { DWORD flStyle; DWORD flExtStyle; WCHAR szText[CCHCCTEXT]; LANGID lgid; WORD wReserved1; } CCSTYLEW;
typedef CCSTYLEW *LPCCSTYLEW;
typedef struct tagCCSTYLEFLAGA { DWORD flStyle; DWORD flStyleMask; LPSTR pszStyle; } CCSTYLEFLAGA;
typedef CCSTYLEFLAGA *LPCCSTYLEFLAGA;
typedef struct tagCCSTYLEFLAGW { DWORD flStyle; DWORD flStyleMask; LPWSTR pszStyle; } CCSTYLEFLAGW;
typedef CCSTYLEFLAGW *LPCCSTYLEFLAGW;
typedef struct tagCCINFOA { CHAR szClass[CCHCCCLASS]; DWORD flOptions; CHAR szDesc[CCHCCDESC]; UINT cxDefault; UINT cyDefault; DWORD flStyleDefault; DWORD flExtStyleDefault; DWORD flCtrlTypeMask; CHAR szTextDefault[CCHCCTEXT]; INT cStyleFlags; LPCCSTYLEFLAGA aStyleFlags; LPFNCCSTYLEA lpfnStyle; LPFNCCSIZETOTEXTA lpfnSizeToText; DWORD dwReserved1; DWORD dwReserved2; } CCINFOA;
typedef CCINFOA *LPCCINFOA;
typedef struct tagCCINFOW { WCHAR szClass[CCHCCCLASS]; DWORD flOptions; WCHAR szDesc[CCHCCDESC]; UINT cxDefault; UINT cyDefault; DWORD flStyleDefault; DWORD flExtStyleDefault; DWORD flCtrlTypeMask; WCHAR szTextDefault[CCHCCTEXT]; INT cStyleFlags; LPCCSTYLEFLAGW aStyleFlags; LPFNCCSTYLEW lpfnStyle; LPFNCCSIZETOTEXTW lpfnSizeToText; DWORD dwReserved1; DWORD dwReserved2; } CCINFOW;
typedef CCINFOW *LPCCINFOW;
