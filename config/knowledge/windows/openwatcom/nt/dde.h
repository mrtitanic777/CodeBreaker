/* dde.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define WM_DDE_FIRST 0x03E0
typedef struct { unsigned short bAppReturnCode : 8; unsigned short reserved : 6; unsigned short fBusy : 1; unsigned short fAck : 1; } DDEACK;
typedef struct { unsigned short reserved : 14; unsigned short fDeferUpd : 1; unsigned short fAckReq : 1; short cfFormat; } DDEADVISE;
typedef struct { unsigned short unused : 12; unsigned short fResponse : 1; unsigned short fRelease : 1; unsigned short reserved : 1; unsigned short fAckReq : 1; short cfFormat; BYTE Value[1]; } DDEDATA;
typedef struct { unsigned short unused : 13; unsigned short fRelease : 1; unsigned short fReserved : 2; short cfFormat; BYTE Value[1]; } DDEPOKE;
typedef struct { unsigned short unused : 13; unsigned short fRelease : 1; unsigned short fDeferUpd : 1; unsigned short fAckReq : 1; short cfFormat; } DDELN;
typedef struct { unsigned short unused : 12; unsigned short fAck : 1; unsigned short fRelease : 1; unsigned short fReserved : 1; unsigned short fAckReq : 1; short cfFormat; BYTE rgb[1]; } DDEUP;
WINUSERAPI BOOL WINAPI DdeSetQualityOfService( HWND, CONST SECURITY_QUALITY_OF_SERVICE *, PSECURITY_QUALITY_OF_SERVICE );
WINUSERAPI BOOL WINAPI FreeDDElParam( UINT, LPARAM );
WINUSERAPI BOOL WINAPI ImpersonateDdeClientWindow( HWND, HWND );
WINUSERAPI LPARAM WINAPI PackDDElParam( UINT, UINT_PTR, UINT_PTR );
WINUSERAPI LPARAM WINAPI ReuseDDElParam( LPARAM, UINT, UINT, UINT_PTR, UINT_PTR );
WINUSERAPI BOOL WINAPI UnpackDDElParam( UINT, LPARAM, PUINT_PTR, PUINT_PTR );
