/* objbase.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define CLSCTX_INPROC (CLSCTX_INPROC_SERVER | CLSCTX_INPROC_HANDLER)
#define CWCSTORAGENAME 32
#define STGM_DIRECT 0x00000000L
#define STGM_TRANSACTED 0x00010000L
#define STGM_SIMPLE 0x08000000L
#define STGM_READ 0x00000000L
#define STGM_WRITE 0x00000001L
#define STGM_READWRITE 0x00000002L
#define STGM_SHARE_DENY_NONE 0x00000040L
#define STGM_SHARE_DENY_READ 0x00000030L
#define STGM_SHARE_DENY_WRITE 0x00000020L
#define STGM_SHARE_EXCLUSIVE 0x00000010L
#define STGM_PRIORITY 0x00040000L
#define STGM_DELETEONRELEASE 0x04000000L
#define STGM_CREATE 0x00001000L
#define STGM_CONVERT 0x00020000L
#define STGM_FAILIFTHERE 0x00000000L
#define STGM_NOSNAPSHOT 0x00200000L
#define ASYNC_MODE_COMPATIBILITY 0x00000001L
#define ASYNC_MODE_DEFAULT 0x00000000L
#define STGTY_REPEAT 0x00000100L
#define STG_TOEND 0xFFFFFFFFL
#define STG_LAYOUT_SEQUENTIAL 0x00000000L
#define STG_LAYOUT_INTERLEAVED 0x00000001L
#define STGFMT_STORAGE 0L
#define STGFMT_NATIVE 1L
#define STGFMT_FILE 2L
#define STGFMT_ANY 4L
#define STGFMT_DOCFILE 5L
#define STGFMT_DOCUMENT 0L
typedef struct tagSOleTlsDataPublic { void *pvReserved0[2]; DWORD dwReserved0[3]; void *pvReserved1[1]; DWORD dwReserved1[3]; void *pvReserved2[4]; DWORD dwReserved2[1]; void *pCurrentCtx; } SOleTlsDataPublic;
typedef struct tagSTGOPTIONS { USHORT usVersion; USHORT reserved; ULONG ulSectorSize; #if (STGOPTIONS_VERSION >= 2) const WCHAR *pwcsTemplateFile; #endif } STGOPTIONS;
STDAPI DllCanUnloadNow( void );
STDAPI DllGetClassObject( REFCLSID, REFIID, LPVOID * );
WINOLEAPI BindMoniker( LPMONIKER, DWORD, REFIID, LPVOID * );
WINOLEAPI CLSIDFromProgID( LPCOLESTR, LPCLSID );
WINOLEAPI CLSIDFromProgIDEx( LPCOLESTR, LPCLSID );
WINOLEAPI CLSIDFromString( LPOLESTR, LPCLSID );
WINOLEAPI_( ULONG ) CoAddRefServerProcess( void );
WINOLEAPI_( DWORD ) CoBuildVersion( VOID );
WINOLEAPI CoCreateFreeThreadedMarshaler( LPUNKNOWN, LPUNKNOWN * );
WINOLEAPI CoCreateGuid( GUID * );
WINOLEAPI CoCreateInstance( REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID * );
WINOLEAPI CoDisconnectObject( LPUNKNOWN, DWORD );
WINOLEAPI_( BOOL ) CoDosDateTimeToFileTime( WORD, WORD, FILETIME * );
WINOLEAPI CoFileTimeNow( FILETIME * );
WINOLEAPI_( BOOL ) CoFileTimeToDosDateTime( FILETIME *, LPWORD, LPWORD );
WINOLEAPI_( void ) CoFreeAllLibraries( void );
WINOLEAPI_( void ) CoFreeLibrary( HINSTANCE );
WINOLEAPI_( void ) CoFreeUnusedLibraries( void );
WINOLEAPI CoGetClassObject( REFCLSID, DWORD, LPVOID, REFIID, LPVOID * );
WINOLEAPI_( DWORD ) CoGetCurrentProcess( void );
WINOLEAPI CoGetInterfaceAndReleaseStream( LPSTREAM, REFIID, LPVOID * );
WINOLEAPI CoGetMalloc( DWORD, LPMALLOC * );
WINOLEAPI CoGetMarshalSizeMax( ULONG *, REFIID, LPUNKNOWN, DWORD, LPVOID, DWORD );
WINOLEAPI CoGetObject( LPCWSTR, BIND_OPTS *, REFIID, void ** );
WINOLEAPI CoGetObjectContext( REFIID, LPVOID * );
WINOLEAPI CoGetPSClsid( REFIID, CLSID * );
WINOLEAPI CoGetStandardMarshal( REFIID, LPUNKNOWN, DWORD, LPVOID, DWORD, LPMARSHAL * );
WINOLEAPI CoGetStdMarshalEx( LPUNKNOWN, DWORD, LPUNKNOWN * );
WINOLEAPI CoGetTreatAsClass( REFCLSID, LPCLSID );
WINOLEAPI CoInitialize( LPVOID );
WINOLEAPI CoInstall( IBindCtx *, DWORD, uCLSSPEC *, QUERYCONTEXT *, LPWSTR );
WINOLEAPI_( BOOL ) CoIsHandlerConnected( LPUNKNOWN );
WINOLEAPI_( BOOL ) CoIsOle1Class( REFCLSID );
WINOLEAPI_( HINSTANCE ) CoLoadLibrary( LPOLESTR, BOOL );
WINOLEAPI CoLockObjectExternal( LPUNKNOWN, BOOL, BOOL );
WINOLEAPI CoMarshalHresult( LPSTREAM, HRESULT );
WINOLEAPI CoMarshalInterThreadInterfaceInStream( REFIID, LPUNKNOWN, LPSTREAM * );
WINOLEAPI CoMarshalInterface( LPSTREAM, REFIID, LPUNKNOWN, DWORD, LPVOID, DWORD );
WINOLEAPI CoRegisterClassObject( REFCLSID, LPUNKNOWN, DWORD, DWORD, LPDWORD );
WINOLEAPI CoRegisterMallocSpy( LPMALLOCSPY );
WINOLEAPI CoRegisterMessageFilter( LPMESSAGEFILTER, LPMESSAGEFILTER * );
WINOLEAPI CoRegisterPSClsid( REFIID, REFCLSID );
WINOLEAPI CoRegisterSurrogate( LPSURROGATE );
WINOLEAPI CoReleaseMarshalData( LPSTREAM );
WINOLEAPI_( ULONG ) CoReleaseServerProcess( void );
WINOLEAPI CoResumeClassObjects( void );
WINOLEAPI CoRevokeClassObject( DWORD );
WINOLEAPI CoRevokeMallocSpy( void );
WINOLEAPI CoSuspendClassObjects( void );
WINOLEAPI_( LPVOID ) CoTaskMemAlloc( SIZE_T );
WINOLEAPI_( void ) CoTaskMemFree( LPVOID );
WINOLEAPI_( LPVOID ) CoTaskMemRealloc( LPVOID, SIZE_T );
WINOLEAPI CoTreatAsClass( REFCLSID, REFCLSID );
WINOLEAPI_( void ) CoUninitialize( void );
WINOLEAPI CoUnmarshalHresult( LPSTREAM, HRESULT * );
WINOLEAPI CoUnmarshalInterface( LPSTREAM, REFIID, LPVOID * );
WINOLEAPI CreateAntiMoniker( LPMONIKER * );
WINOLEAPI CreateBindCtx( DWORD, LPBC * );
WINOLEAPI CreateClassMoniker( REFCLSID, LPMONIKER * );
WINOLEAPI CreateDataAdviseHolder( LPDATAADVISEHOLDER * );
WINOLEAPI CreateDataCache( LPUNKNOWN, REFCLSID, REFIID, LPVOID * );
WINOLEAPI CreateFileMoniker( LPCOLESTR, LPMONIKER * );
WINOLEAPI CreateGenericComposite( LPMONIKER, LPMONIKER, LPMONIKER * );
WINOLEAPI CreateItemMoniker( LPCOLESTR, LPCOLESTR, LPMONIKER * );
WINOLEAPI CreateObjrefMoniker( LPUNKNOWN, LPMONIKER * );
WINOLEAPI CreatePointerMoniker( LPUNKNOWN, LPMONIKER * );
WINOLEAPI CreateStdProgressIndicator( HWND, LPCOLESTR, IBindStatusCallback *, IBindStatusCallback ** );
WINOLEAPI GetClassFile( LPCOLESTR, CLSID * );
WINOLEAPI GetRunningObjectTable( DWORD, LPRUNNINGOBJECTTABLE * );
WINOLEAPI IIDFromString( LPOLESTR, LPIID );
WINOLEAPI MkParseDisplayName( LPBC, LPCOLESTR, ULONG *, LPMONIKER * );
WINOLEAPI MonikerCommonPrefixWith( LPMONIKER, LPMONIKER, LPMONIKER * );
WINOLEAPI MonikerRelativePathTo( LPMONIKER, LPMONIKER, LPMONIKER *, BOOL );
WINOLEAPI ProgIDFromCLSID( REFCLSID, LPOLESTR * );
WINOLEAPI StgCreateDocfile( const WCHAR *, DWORD, DWORD, IStorage ** );
WINOLEAPI StgCreateDocfileOnILockBytes( ILockBytes *, DWORD, DWORD, IStorage ** );
WINOLEAPI StgCreateStorageEx( const WCHAR *, DWORD, DWORD, DWORD, STGOPTIONS *, PSECURITY_DESCRIPTOR, REFIID, void ** );
WINOLEAPI StgGetIFillLockBytesOnFile( OLECHAR const *, IFillLockBytes ** );
WINOLEAPI StgGetIFillLockBytesOnILockBytes( ILockBytes *, IFillLockBytes ** );
WINOLEAPI StgIsStorageFile( const WCHAR * );
WINOLEAPI StgIsStorageILockBytes( ILockBytes * );
WINOLEAPI StgOpenAsyncDocfileOnIFillLockBytes( IFillLockBytes *, DWORD, DWORD, IStorage ** );
WINOLEAPI StgOpenStorage( const WCHAR *, IStorage *, DWORD, SNB, DWORD, IStorage ** );
WINOLEAPI StgOpenStorageEx( const WCHAR *, DWORD, DWORD, DWORD, STGOPTIONS *, PSECURITY_DESCRIPTOR, REFIID, void ** );
WINOLEAPI StgOpenStorageOnILockBytes( ILockBytes *, IStorage *, DWORD, SNB, DWORD, IStorage ** );
WINOLEAPI StgSetTimes( const WCHAR *, const FILETIME *, const FILETIME *, const FILETIME * );
WINOLEAPI StringFromCLSID( REFCLSID, LPOLESTR * );
WINOLEAPI_( int ) StringFromGUID2( REFGUID, LPOLESTR, int );
WINOLEAPI StringFromIID( REFIID, LPOLESTR * );
WINOLEAPI CoCopyContext( IUnknown *, IUnknown ** );
WINOLEAPI CoCreateInstanceEx( REFCLSID, IUnknown *, DWORD, COSERVERINFO *, DWORD, MULTI_QI * );
WINOLEAPI CoGetCallContext( REFIID, void ** );
WINOLEAPI CoGetCallerTID( LPDWORD );
WINOLEAPI CoGetCurrentLogicalThreadId( GUID * );
WINOLEAPI CoGetInstanceFromFile( COSERVERINFO *, CLSID *, IUnknown *, DWORD, DWORD, OLECHAR *, DWORD, MULTI_QI * );
WINOLEAPI CoGetInstanceFromIStorage( COSERVERINFO *, CLSID *, IUnknown *, DWORD, IStorage *, DWORD, MULTI_QI * );
WINOLEAPI CoImpersonateClient( void );
WINOLEAPI CoInitializeEx( LPVOID, DWORD );
WINOLEAPI CoInitializeSecurity( PSECURITY_DESCRIPTOR, LONG, SOLE_AUTHENTICATION_SERVICE *, void *, DWORD, DWORD, void *, DWORD, void * );
WINOLEAPI CoQueryAuthenticationServices( DWORD *, SOLE_AUTHENTICATION_SERVICE ** );
WINOLEAPI CoQueryClientBlanket( DWORD *, DWORD *, OLECHAR **, DWORD *, DWORD *, RPC_AUTHZ_HANDLE *, DWORD * );
WINOLEAPI CoQueryProxyBlanket( IUnknown *, DWORD *, DWORD *, OLECHAR **, DWORD *, DWORD *, RPC_AUTH_IDENTITY_HANDLE *, DWORD * );
WINOLEAPI CoRegisterChannelHook( REFGUID, IChannelHook * );
WINOLEAPI CoRevertToSelf( void );
WINOLEAPI CoSetProxyBlanket( IUnknown *, DWORD, DWORD, OLECHAR *, DWORD, DWORD, RPC_AUTH_IDENTITY_HANDLE, DWORD );
WINOLEAPI CoSwitchCallContext( IUnknown *, IUnknown ** );
WINOLEAPI CoWaitForMultipleHandles( DWORD, DWORD, ULONG, LPHANDLE, LPDWORD );
WINOLEAPI CoAllowSetForegroundWindow( IUnknown *, LPVOID );
WINOLEAPI CoCancelCall( DWORD, ULONG );
WINOLEAPI CoEnableCallCancellation( LPVOID );
WINOLEAPI CoDisableCallCancellation( LPVOID );
WINOLEAPI CoGetCancelObject( DWORD, REFIID, void ** );
WINOLEAPI CoSetCancelObject( IUnknown * );
WINOLEAPI CoTestCancel( void );
WINOLEAPI DcomChannelSetHResult( LPVOID, ULONG *, HRESULT );
WINOLEAPI_( void ) CoFreeUnusedLibrariesEx( DWORD, DWORD );
WINOLEAPI CoGetContextToken( ULONG_PTR * );
WINOLEAPI CoGetSystemSecurityPermissions( COMSD, PSECURITY_DESCRIPTOR * );
WINOLEAPI CoInvalidateRemoteMachineBindings( LPOLESTR );
WINOLEAPI CoRegisterInitializeSpy( LPINITIALIZESPY, ULARGE_INTEGER * );
WINOLEAPI CoRevokeInitializeSpy( ULARGE_INTEGER );
WINOLEAPI CoDisconnectContext( DWORD );
WINOLEAPI CoGetApartmentType( APTTYPE *, APTTYPEQUALIFIER * );
WINOLEAPI StgOpenLayoutDocfile( OLECHAR const *, DWORD, DWORD, IStorage ** );
