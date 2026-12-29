/* dde.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#pragma pack( __push, 1 )
#define WM_DDE_FIRST 0x03E0
typedef struct tagDDEACK { unsigned short bAppReturnCode : 8; unsigned short reserved : 6; unsigned short fBusy : 1; unsigned short fAck : 1; } DDEACK;
typedef struct tagDDEADVISE { unsigned short reserved : 14; unsigned short fDeferUpd : 1; unsigned short fAckReq : 1; short cfFormat; } DDEADVISE;
typedef struct tagDDEDATA { unsigned short unused : 12; unsigned short fResponse : 1; unsigned short fRelease : 1; unsigned short reserved : 1; unsigned short fAckReq : 1; short cfFormat; BYTE Value[1]; } DDEDATA;
typedef struct tagDDEPOKE { unsigned short unused : 13; unsigned short fRelease : 1; unsigned short fReserved : 2; short cfFormat; BYTE Value[1]; } DDEPOKE;
typedef struct tagDDELN { unsigned short unused : 13; unsigned short fRelease : 1; unsigned short fDeferUpd : 1; unsigned short fAckReq : 1; short cfFormat; } DDELN;
typedef struct tagDDEUP { unsigned short unused : 12; unsigned short fAck : 1; unsigned short fRelease : 1; unsigned short fReserved : 1; unsigned short fAckReq : 1; short cfFormat; BYTE rgb[1]; } DDEUP;
#pragma pack( __pop )
