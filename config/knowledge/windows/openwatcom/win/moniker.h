/* moniker.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef IRunningObjectTable FAR *LPRUNNINGOBJECTTABLE;
typedef IEnumMoniker FAR *LPENUMMONIKER;
typedef IMoniker FAR *LPMONIKER;
#define ROTFLAGS_REGISTRATIONKEEPSALIVE 0x00000001L
typedef struct FARSTRUCT tagBIND_OPTS { DWORD cbStruct; DWORD grfFlags; DWORD grfMode; DWORD dwTickCountDeadline; } BIND_OPTS;
typedef BIND_OPTS FAR *LPBIND_OPTS;
typedef IBindCtx FAR *LPBC;
typedef IBindCtx FAR *LPBINDCTX;
typedef IMoniker FAR *LPMONIKER;
typedef IRunningObjectTable FAR *LPRUNNINGOBJECTTABLE;
typedef IEnumMoniker FAR *LPENUMMONIKER;
STDAPI BindMoniker( LPMONIKER, DWORD, REFIID, LPVOID FAR * );
STDAPI CreateAntiMoniker( LPMONIKER FAR * );
STDAPI CreateBindCtx( DWORD, LPBC FAR * );
STDAPI CreateFileMoniker( LPSTR, LPMONIKER FAR * );
STDAPI CreateGenericComposite( LPMONIKER, LPMONIKER, LPMONIKER FAR * );
STDAPI CreateItemMoniker( LPSTR, LPSTR, LPMONIKER FAR * );
STDAPI CreatePointerMoniker( LPUNKNOWN, LPMONIKER FAR * );
STDAPI GetClassFile( LPCSTR, CLSID FAR * );
STDAPI GetRunningObjectTable( DWORD, LPRUNNINGOBJECTTABLE FAR * );
STDAPI MkParseDisplayName( LPBC, LPSTR, ULONG FAR *, LPMONIKER FAR * );
STDAPI MonikerCommonPrefixWith( LPMONIKER, LPMONIKER, LPMONIKER FAR * );
STDAPI MonikerRelativePathTo( LPMONIKER, LPMONIKER, LPMONIKER FAR *, BOOL );
