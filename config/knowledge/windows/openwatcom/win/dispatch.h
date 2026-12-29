/* dispatch.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define STDOLE_MAJORVERNUM 1
#define STDOLE_MINORVERNUM 0
#define STDOLE_LCID 0x0000
#define VARIANT_NOVALUEPROP 0x0001
#define VAR_TIMEVALUEONLY 0x0001
#define VAR_DATEVALUEONLY 0x0002
#define ID_DEFAULTINST (-2)
#define IDLFLAG_NONE 0x0000
#define IDLFLAG_FIN 0x0001
#define IDLFLAG_FOUT 0x0002
#define IDLFLAG_FLCID 0x0004
#define IDLFLAG_FRETVAL 0x0008
#define DISPATCH_METHOD 0x00000001L
#define DISPATCH_PROPERTYGET 0x00000002L
#define DISPATCH_PROPERTYPUT 0x00000004L
#define DISPATCH_PROPERTYPUTREF 0x00000008L
#define IMPLTYPEFLAG_FDEFAULT 0x0001
#define IMPLTYPEFLAG_FSOURCE 0x0002
#define IMPLTYPEFLAG_FRESTRICTED 0x0004
#define DISPID_VALUE 0
#define DISPID_UNKNOWN (-1)
#define DISPID_PROPERTYPUT (-3)
#define DISPID_NEWENUM (-4)
#define DISPID_EVALUATE (-5)
#define DISPID_CONSTRUCTOR (-6)
#define DISPID_DESTRUCTOR (-7)
#define DISPID_COLLECT (-8)
#define ACTIVEOBJECT_STRONG 0x00000000L
#define ACTIVEOBJECT_WEAK 0x00000001L
typedef struct FARSTRUCT tagTLIBATTR { GUID guid; LCID lcid; SYSKIND syskind; unsigned short wMajorVerNum; unsigned short wMinorVerNum; unsigned short wLibFlags; } TLIBATTR;
typedef TLIBATTR FAR *LPTLIBATTR;
typedef struct FARSTRUCT tagTYPEDESC { union { struct FARSTRUCT tagTYPEDESC FAR *lptdesc; struct FARSTRUCT tagARRAYDESC FAR *lpadesc; HREFTYPE hreftype; #ifdef NONAMELESSUNION } u; #else };
typedef struct FARSTRUCT tagARRAYDESC { TYPEDESC tdescElem; unsigned short cDims; SAFEARRAYBOUND rgbounds[1]; } ARRAYDESC;
typedef struct FARSTRUCT tagIDLDESC { BSTR bstrIDLInfo; unsigned short wIDLFlags; } IDLDESC;
typedef IDLDESC FAR *LPIDLDESC;
typedef struct FARSTRUCT tagELEMDESC { TYPEDESC tdesc; IDLDESC idldesc; } ELEMDESC;
typedef ELEMDESC FAR *LPELEMDESC;
typedef struct FARSTRUCT tagTYPEATTR { GUID guid; LCID lcid; unsigned long dwReserved; MEMBERID memidConstructor; MEMBERID memidDestructor; OLECHAR FAR *lpstrSchema; unsigned long cbSizeInstance; TYPEKIND typekind; unsigned short cFuncs; unsigned short cVars; unsigned short cImplTypes; unsigned short cbSizeVft; unsigned short cbAlignment; unsigned short wTypeFlags; unsigned short wMajorVerNum; unsigned short wMinorVerNum; TYPEDESC tdescAlias; IDLDESC idldescType; } TYPEATTR;
typedef TYPEATTR FAR *LPTYPEATTR;
typedef struct FARSTRUCT tagDISPPARAMS { VARIANTARG FAR *rgvarg; DISPID FAR *rgdispidNamedArgs; unsigned int cArgs; unsigned int cNamedArgs; } DISPPARAMS;
typedef struct FARSTRUCT tagEXCEPINFO { unsigned short wCode; unsigned short wReserved; BSTR bstrSource; BSTR bstrDescription; BSTR bstrHelpFile; unsigned long dwHelpContext; void FAR *pvReserved; HRESULT (STDAPICALLTYPE *pfnDeferredFillIn)( struct tagEXCEPINFO FAR * ); SCODE scode; } EXCEPINFO;
typedef EXCEPINFO FAR *LPEXCEPINFO;
typedef struct FARSTRUCT tagFUNCDESC { MEMBERID memid; SCODE FAR *lprgscode; ELEMDESC FAR *lprgelemdescParam; FUNCKIND funckind; INVOKEKIND invkind; CALLCONV callconv; short cParams; short cParamsOpt; short oVft; short cScodes; ELEMDESC elemdescFunc; unsigned short wFuncFlags; } FUNCDESC;
typedef FUNCDESC FAR *LPFUNCDESC;
typedef struct FARSTRUCT tagVARDESC { MEMBERID memid; OLECHAR FAR *lpstrSchema; union { unsigned long oInst; VARIANT FAR *lpvarValue; #ifdef NONAMELESSUNION } u; #else };
typedef VARDESC FAR *LPVARDESC;
typedef BINDPTR FAR *LPBINDPTR;
typedef struct FARSTRUCT tagPARAMDATA { OLECHAR FAR *szName; VARTYPE vt; } PARAMDATA;
typedef PARAMDATA FAR *LPPARAMDATA;
typedef struct FARSTRUCT tagMETHODDATA { OLECHAR FAR *szName; PARAMDATA FAR *ppdata; DISPID dispid; unsigned int iMeth; CALLCONV cc; unsigned int cArgs; unsigned short wFlags; VARTYPE vtReturn; } METHODDATA;
typedef METHODDATA FAR *LPMETHODDATA;
typedef struct FARSTRUCT tagINTERFACEDATA { METHODDATA FAR *pmethdata; unsigned int cMembers; } INTERFACEDATA;
typedef INTERFACEDATA FAR *LPINTERFACEDATA;
typedef ITypeLib FAR *LPTYPELIB;
typedef ITypeInfo FAR *LPTYPEINFO;
typedef ITypeComp FAR *LPTYPECOMP;
typedef ICreateTypeLib FAR *LPCREATETYPELIB;
typedef ICreateTypeInfo FAR *LPCREATETYPEINFO;
typedef IEnumVARIANT FAR *LPENUMVARIANT;
typedef IDispatch FAR *LPDISPATCH;
STDAPI CreateDispTypeInfo( INTERFACEDATA FAR *, LCID, ITypeInfo FAR * FAR * );
STDAPI CreateErrorInfo( ICreateErrorInfo FAR * FAR * );
STDAPI CreateStdDispatch( IUnknown FAR *, void FAR *, ITypeInfo FAR *, IUnknown FAR * FAR * );
STDAPI DispGetIDsOfNames( ITypeInfo FAR *, OLECHAR FAR * FAR *, unsigned int, DISPID FAR * );
STDAPI DispGetParam( DISPPARAMS FAR *, unsigned int, VARTYPE, VARIANT FAR *, unsigned int FAR * );
STDAPI DispInvoke( void FAR *, ITypeInfo FAR *, DISPID, unsigned short, DISPPARAMS FAR *, VARIANT FAR *, EXCEPINFO FAR *, unsigned int FAR * );
STDAPI_( int ) DosDateTimeToVariantTime( unsigned short, unsigned short, double FAR * );
STDAPI GetActiveObject( REFCLSID, void FAR *, IUnknown FAR * FAR * );
STDAPI GetErrorInfo( unsigned long, IErrorInfo FAR * FAR * );
STDAPI RegisterActiveObject( IUnknown FAR *, REFCLSID, unsigned long, unsigned long FAR * );
STDAPI RevokeActiveObject( unsigned long, void FAR * );
STDAPI SafeArrayAccessData( SAFEARRAY FAR *, void HUGEP * FAR * );
STDAPI SafeArrayAllocData( SAFEARRAY FAR * );
STDAPI SafeArrayAllocDescriptor( unsigned int, SAFEARRAY FAR * FAR * );
STDAPI SafeArrayCopy( SAFEARRAY FAR *, SAFEARRAY FAR * FAR * );
STDAPI_( SAFEARRAY FAR * ) SafeArrayCreate( VARTYPE, unsigned int, SAFEARRAYBOUND FAR * );
STDAPI SafeArrayDestroy( SAFEARRAY FAR * );
STDAPI SafeArrayDestroyData( SAFEARRAY FAR * );
STDAPI SafeArrayDestroyDescriptor( SAFEARRAY FAR * );
STDAPI_( unsigned int ) SafeArrayGetDim( SAFEARRAY FAR * );
STDAPI SafeArrayGetElement( SAFEARRAY FAR *, long FAR *, void FAR * );
STDAPI_( unsigned int ) SafeArrayGetElemsize( SAFEARRAY FAR * );
STDAPI SafeArrayGetLBound( SAFEARRAY FAR *, unsigned int, long FAR * );
STDAPI SafeArrayGetUBound( SAFEARRAY FAR *, unsigned int, long FAR * );
STDAPI SafeArrayLock( SAFEARRAY FAR * );
STDAPI SafeArrayPtrOfIndex( SAFEARRAY FAR *, long FAR *, void HUGEP * FAR * );
STDAPI SafeArrayPutElement( SAFEARRAY FAR *, long FAR *, void FAR * );
STDAPI SafeArrayRedim( SAFEARRAY FAR *, SAFEARRAYBOUND FAR * );
STDAPI SafeArrayUnaccessData( SAFEARRAY FAR * );
STDAPI SafeArrayUnlock( SAFEARRAY FAR * );
STDAPI SetErrorInfo( unsigned long, IErrorInfo FAR * );
STDAPI_( BSTR ) SysAllocString( const OLECHAR FAR * );
STDAPI_( BSTR ) SysAllocStringLen( const OLECHAR FAR *, unsigned int );
STDAPI_( void ) SysFreeString( BSTR );
STDAPI_( int ) SysReAllocString( BSTR FAR *, const OLECHAR FAR * );
STDAPI_( int ) SysReAllocStringLen( BSTR FAR *, const OLECHAR FAR *, unsigned int );
STDAPI_( unsigned int ) SysStringLen( BSTR );
STDAPI VarBoolFromCy( CY, VARIANT_BOOL FAR * );
STDAPI VarBoolFromDate( DATE, VARIANT_BOOL FAR * );
STDAPI VarBoolFromDisp( IDispatch FAR *, LCID, VARIANT_BOOL FAR * );
STDAPI VarBoolFromI2( short, VARIANT_BOOL FAR * );
STDAPI VarBoolFromI4( long, VARIANT_BOOL FAR * );
STDAPI VarBoolFromR4( float, VARIANT_BOOL FAR * );
STDAPI VarBoolFromR8( double, VARIANT_BOOL FAR * );
STDAPI VarBoolFromStr( OLECHAR FAR *, LCID, unsigned long, VARIANT_BOOL FAR * );
STDAPI VarBoolFromUI1( unsigned char, VARIANT_BOOL FAR * );
STDAPI VarBstrFromBool( VARIANT_BOOL, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromCy( CY, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromDate( DATE, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromDisp( IDispatch FAR *, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromI2( short, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromI4( long, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromR4( float, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromR8( double, LCID, unsigned long, BSTR FAR * );
STDAPI VarBstrFromUI1( unsigned char, LCID, unsigned long, BSTR FAR * );
STDAPI VarCyFromBool( VARIANT_BOOL, CY FAR * );
STDAPI VarCyFromDate( DATE, CY FAR * );
STDAPI VarCyFromDisp( IDispatch FAR *, LCID, CY FAR * );
STDAPI VarCyFromI2( short, CY FAR * );
STDAPI VarCyFromI4( long, CY FAR * );
STDAPI VarCyFromR4( float, CY FAR * );
STDAPI VarCyFromR8( double, CY FAR * );
STDAPI VarCyFromStr( OLECHAR FAR *, LCID, unsigned long, CY FAR * );
STDAPI VarCyFromUI1( unsigned char, CY FAR * );
STDAPI VarDateFromBool( VARIANT_BOOL, DATE FAR * );
STDAPI VarDateFromCy( CY, DATE FAR * );
STDAPI VarDateFromDisp( IDispatch FAR *, LCID, DATE FAR * );
STDAPI VarDateFromI2( short, DATE FAR * );
STDAPI VarDateFromI4( long, DATE FAR * );
STDAPI VarDateFromR4( float, DATE FAR * );
STDAPI VarDateFromR8( double, DATE FAR * );
STDAPI VarDateFromStr( OLECHAR FAR *, LCID, unsigned long, DATE FAR * );
STDAPI VarDateFromUI1( unsigned char, DATE FAR * );
STDAPI VarI2FromBool( VARIANT_BOOL, short FAR * );
STDAPI VarI2FromCy( CY, short FAR * );
STDAPI VarI2FromDate( DATE, short FAR * );
STDAPI VarI2FromDisp( IDispatch FAR *, LCID, short FAR * );
STDAPI VarI2FromI4( long, short FAR * );
STDAPI VarI2FromR4( float, short FAR * );
STDAPI VarI2FromR8( double, short FAR * );
STDAPI VarI2FromStr( OLECHAR FAR *, LCID, unsigned long, short FAR * );
STDAPI VarI2FromUI1( unsigned char, short FAR * );
STDAPI VarI4FromBool( VARIANT_BOOL, long FAR * );
STDAPI VarI4FromCy( CY, long FAR * );
STDAPI VarI4FromDate( DATE, long FAR * );
STDAPI VarI4FromDisp( IDispatch FAR *, LCID, long FAR * );
STDAPI VarI4FromI2( short, long FAR * );
STDAPI VarI4FromR4( float, long FAR * );
STDAPI VarI4FromR8( double, long FAR * );
STDAPI VarI4FromStr( OLECHAR FAR *, LCID, unsigned long, long FAR * );
STDAPI VarI4FromUI1( unsigned char, long FAR * );
STDAPI VarR4FromBool( VARIANT_BOOL, float FAR * );
STDAPI VarR4FromCy( CY, float FAR * );
STDAPI VarR4FromDate( DATE, float FAR * );
STDAPI VarR4FromDisp( IDispatch FAR *, LCID, float FAR * );
STDAPI VarR4FromI2( short, float FAR * );
STDAPI VarR4FromI4( long, float FAR * );
STDAPI VarR4FromR8( double, float FAR * );
STDAPI VarR4FromStr( OLECHAR FAR *, LCID, unsigned long, float FAR * );
STDAPI VarR4FromUI1( unsigned char, float FAR * );
STDAPI VarR8FromBool( VARIANT_BOOL, double FAR * );
STDAPI VarR8FromCy( CY, double FAR * );
STDAPI VarR8FromDate( DATE, double FAR * );
STDAPI VarR8FromDisp( IDispatch FAR *, LCID, double FAR * );
STDAPI VarR8FromI2( short, double FAR * );
STDAPI VarR8FromI4( long, double FAR * );
STDAPI VarR8FromR4( float, double FAR * );
STDAPI VarR8FromStr( OLECHAR FAR *, LCID, unsigned long, double FAR * );
STDAPI VarR8FromUI1( unsigned char, double FAR * );
STDAPI VarUI1FromBool( VARIANT_BOOL, unsigned char FAR * );
STDAPI VarUI1FromCy( CY, unsigned char FAR * );
STDAPI VarUI1FromDate( DATE, unsigned char FAR * );
STDAPI VarUI1FromDisp( IDispatch FAR *, LCID, unsigned char FAR * );
STDAPI VarUI1FromI2( short, unsigned char FAR * );
STDAPI VarUI1FromI4( long, unsigned char FAR * );
STDAPI VarUI1FromR4( float, unsigned char FAR * );
STDAPI VarUI1FromR8( double, unsigned char FAR * );
STDAPI VarUI1FromStr( OLECHAR FAR *, LCID, unsigned long, unsigned char FAR * );
STDAPI VariantChangeType( VARIANTARG FAR *, VARIANTARG FAR *, unsigned short, VARTYPE );
STDAPI VariantChangeTypeEx( VARIANTARG FAR *, VARIANTARG FAR *, LCID, unsigned short, VARTYPE );
STDAPI VariantClear( VARIANTARG FAR * );
STDAPI VariantCopy( VARIANTARG FAR *, VARIANTARG FAR * );
STDAPI VariantCopyInd( VARIANT FAR *, VARIANTARG FAR * );
STDAPI_( void ) VariantInit( VARIANTARG FAR * );
STDAPI_( int ) VariantTimeToDosDateTime( double, unsigned short FAR *, unsigned short FAR * );
STDAPI CreateTypeLib( SYSKIND, const OLECHAR FAR *, ICreateTypeLib FAR * FAR * );
STDAPI_( unsigned long ) LHashValOfNameSys( SYSKIND, LCID, const OLECHAR FAR * );
STDAPI LoadRegTypeLib( REFGUID, unsigned short, unsigned short, LCID, ITypeLib FAR * FAR * );
STDAPI LoadTypeLib( const OLECHAR FAR *, ITypeLib FAR * FAR * );
STDAPI_( unsigned long ) OaBuildVersion( void );
STDAPI QueryPathOfRegTypeLib( REFGUID, unsigned short, unsigned short, LCID, LPBSTR );
STDAPI RegisterTypeLib( ITypeLib FAR *, OLECHAR FAR *, OLECHAR FAR * );
