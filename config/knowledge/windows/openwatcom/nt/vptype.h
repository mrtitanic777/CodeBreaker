/* vptype.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef struct _AMVPSIZE { DWORD dwWidth; DWORD dwHeight; } AMVPSIZE;
typedef AMVPSIZE *LPAMVPSIZE;
typedef struct _AMVPDIMINFO { DWORD dwFieldWidth; DWORD dwFieldHeight; DWORD dwVBIWidth; DWORD dwVBIHeight; RECT rcValidRegion; } AMVPDIMINFO;
typedef AMVPDIMINFO *LPAMVPDIMINFO;
typedef struct _AMVPDATAINFO { DWORD dwSize; DWORD dwMicrosecondsPerField; AMVPDIMINFO amvpDimInfo; DWORD dwPictAspectRatioX; DWORD dwPictAspectRatioY; BOOL bEnableDoubleClick; BOOL bEnableVACT; BOOL bDataIsInterlaced; LONG lHalfLinesOdd; BOOL bFieldPolarityInverted; DWORD dwNumLinesInVREF; LONG lHalfLinesEven; DWORD dwReserved1; } AMVPDATAINFO;
typedef AMVPDATAINFO *LPAMVPDATAINFO;
