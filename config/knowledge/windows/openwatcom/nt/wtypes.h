/* wtypes.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef OLECHAR *LPOLESTR;
typedef const OLECHAR *LPCOLESTR;
typedef SCODE *PSCODE;
typedef void *HCONTEXT;
typedef OLECHAR *BSTR;
typedef BSTR *LPBSTR;
DECLARE_HANDLE( HMETAFILEPICT );
#define ROTFLAGS_REGISTRATIONKEEPSALIVE 0x00000001L
#define ROTFLAGS_ALLOWANYCLIENT 0x00000002L
#define ROTREGFLAGS_ALLOWANYCLIENT 0x00000001L
#define APPIDREGFLAGS_ACTIVATE_IUSERVER_INDESKTOP 0x00000001L
#define APPIDREGFLAGS_SECURE_SERVER_PROCESS_SD_AND_BIND 0x00000002L
#define APPIDREGFLAGS_ISSUE_ACTIVATION_RPC_AT_IDENTITY 0x00000004L
#define ROT_COMPARE_MAX 2048
#define DCOMSCM_ACTIVATION_USE_ALL_AUTHNSERVICES 0x00000001L
#define DCOMSCM_ACTIVATION_DISALLOW_UNSECURE_CALL 0x00000002L
#define DCOMSCM_RESOLVE_USE_ALL_AUTHNSERVICES 0x00000004L
#define DCOMSCM_RESOLVE_DISALLOW_UNSECURE_CALL 0x00000008L
#define DCOMSCM_PING_USE_MID_AUTHNSERVICE 0x00000010L
#define DCOMSCM_PING_DISALLOW_UNSECURE_CALL 0x00000020L
#define WDT_INPROC_CALL 0x48746457
#define WDT_REMOTE_CALL 0x52746457
#define WDT_INPROC64_CALL 0x50746457
#define DECIMAL_NEG 0x80
#define VARIANT_TRUE (-1)
#define VARIANT_FALSE 0
typedef struct _COAUTHIDENTITY { USHORT *User; ULONG UserLength; USHORT *Domain; ULONG DomainLength; USHORT *Password; ULONG PasswordLength; ULONG Flags; } COAUTHIDENTITY;
typedef struct _COAUTHINFO { DWORD dwAuthnSvc; DWORD dwAuthzSvc; LPWSTR pwszServerPrincName; DWORD dwAuthnLevel; DWORD dwImpersonationLevel; COAUTHIDENTITY *pAuthIdentityData; DWORD dwCapabilities; } COAUTHINFO;
#define CLSCTX_VALID_MASK (CLSCTX_INPROC_SERVER | CLSCTX_INPROC_HANDLER | CLSCTX_LOCAL_SERVER | CLSCTX_INPROC_SERVER16 | CLSCTX_REMOT_SERVER | CLSCTX_NO_CODE_DOWNLOAD | CLSCTX_NO_CUSTOM_MARSHAL | CLSCTX_ENABLE_CODE_DOWNLOAD | CLSCTX_NO_FAILURE_LOG | CLSCTX_DISABLE_AAA | CLSCTX_ENABLE_AAA | CLSCTX_FROM_DEFAULT_CONTEXT | CLSCTX_ACTIVATE_32_BIT_SERVER | CLSCTX_ACTIVATE_64_BIT_SERVER | CLSCTX_ENABLE_CLOAKING | CLSCTX_PS_DLL)
typedef struct _BYTE_BLOB { unsigned long clSize; byte abData[1]; } BYTE_BLOB;
typedef BYTE_BLOB *UP_BYTE_BLOB;
typedef struct _WORD_BLOB { unsigned long clSize; unsigned short asData[1]; } WORD_BLOB;
typedef WORD_BLOB *UP_WORD_BLOB;
typedef struct _DWORD_BLOB { unsigned long clSize; unsigned long alData[1]; } DWORD_BLOB;
typedef DWORD_BLOB *UP_DWORD_BLOB;
typedef struct _FLAGGED_BYTE_BLOB { unsigned long fFlags; unsigned long clSize; byte abData[1]; } FLAGGED_BYTE_BLOB;
typedef FLAGGED_BYTE_BLOB *UP_FLAGGED_BYTE_BLOB;
typedef struct _FLAGGED_WORD_BLOB { unsigned long fFlags; unsigned long clSize; unsigned short asData[1]; } FLAGGED_WORD_BLOB;
typedef FLAGGED_WORD_BLOB *UP_FLAGGED_WORD_BLOB;
typedef struct _BYTE_SIZEDARR { unsigned long clSize; byte *pData; } BYTE_SIZEDARR;
typedef struct _SHORT_SIZEDARR { unsigned long clSize; unsigned short *pData; } WORD_SIZEDARR;
typedef struct _LONG_SIZEDARR { unsigned long clSize; unsigned long *pData; } DWORD_SIZEDARR;
typedef struct _HYPER_SIZEDARR { unsigned long clSize; hyper *pData; } HYPER_SIZEDARR;
typedef CY *LPCY;
typedef struct tagDEC { USHORT wReserved; union { struct { BYTE scale; BYTE sign; }; USHORT signscale; }; ULONG Hi32; union { struct { ULONG Lo32; ULONG Mid32; }; ULONGLONG Lo64; }; } DECIMAL;
typedef DECIMAL *LPDECIMAL;
typedef struct tagBSTRBLOB { ULONG cbSize; BYTE *pData; } BSTRBLOB;
typedef BSTRBLOB *LPBSTRBLOB;
typedef struct tagBLOB { ULONG cbSize; BYTE *pBlobData; } BLOB;
typedef BLOB *LPBLOB;
typedef struct tagCLIPDATA { ULONG cbSize; long ulClipFmt; BYTE *pClipData; } CLIPDATA;
typedef struct _tagpropertykey { GUID fmtid; DWORD pid; } PROPERTYKEY;
typedef struct tagCSPLATFORM { DWORD dwPlatformId; DWORD dwVersionHi; DWORD dwVersionLo; DWORD dwProcessorArch; } CSPLATFORM;
typedef struct tagQUERYCONTEXT { DWORD dwContext; CSPLATFORM Platform; LCID Locale; DWORD dwVersionHi; DWORD dwVersionLo; } QUERYCONTEXT;
