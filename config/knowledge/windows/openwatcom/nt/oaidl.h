/* oaidl.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define FADF_AUTO 0x0001
#define FADF_STATIC 0x0002
#define FADF_EMBEDDED 0x0004
#define FADF_FIXEDSIZE 0x0010
#define FADF_RECORD 0x0020
#define FADF_HAVEIID 0x0040
#define FADF_HAVEVARTYPE 0x0080
#define FADF_BSTR 0x0100
#define FADF_UNKNOWN 0x0200
#define FADF_DISPATCH 0x0400
#define FADF_VARIANT 0x0800
#define PARAMFLAG_NONE 0x0000
#define PARAMFLAG_FIN 0x0001
#define PARAMFLAG_FOUT 0x0002
#define PARAMFLAG_FLCID 0x0004
#define PARAMFLAG_FRETVAL 0x0008
#define PARAMFLAG_FOPT 0x0010
#define PARAMFLAG_FHASDEFAULT 0x0020
#define PARAMFLAG_FHASCUSTDATA 0x0040
#define IMPLTYPEFLAG_FDEFAULT 0x0001
#define IMPLTYPEFLAG_FSOURCE 0x0002
#define IMPLTYPEFLAG_FRESTRICTED 0x0004
#define IMPLTYPEFLAG_FDEFAULTVTABLE 0x0008
#define DISPID_UNKNOWN (-1)
#define DISPID_VALUE 0
#define DISPID_PROPERTYPUT (-3)
#define DISPID_NEWENUM (-4)
#define DISPID_EVALUATE (-5)
#define DISPID_CONSTRUCTOR (-6)
#define DISPID_DESTRUCTOR (-7)
#define DISPID_COLLECT (-8)
typedef struct tagSAFEARRAYBOUND { ULONG cElements; LONG lLbound; } SAFEARRAYBOUND;
typedef SAFEARRAYBOUND *LPSAFEARRAYBOUND;
typedef struct tagSAFEARRAY { USHORT cDims; USHORT fFeatures; ULONG cbElements; ULONG cLocks; PVOID pvData; SAFEARRAYBOUND rgsabound[1]; } SAFEARRAY;
typedef SAFEARRAY *LPSAFEARRAY;
typedef struct tagVARIANT { union { struct __tagVARIANT { VARTYPE vt; WORD wReserved1; WORD wReserved2; WORD wReserved3; union { LONGLONG llVal; LONG lVal; BYTE bVal; SHORT iVal; FLOAT fltVal; DOUBLE dblVal; VARIANT_BOOL boolVal; SCODE scode; CY cyVal; DATE date; BSTR bstrVal; IUnknown *punkVal; IDispatch *pdispVal; SAFEARRAY *parray; BYTE *pbVal; SHORT *piVal; LONG *plVal; LONGLONG *pllVal; FLOAT *pfltVal; DOUBLE *pdblVal; VARIANT_BOOL *pboolVal; SCODE *pscode; CY *pcyVal; DATE *pdate; BSTR *pbstrVal; IUnknown **ppunkVal; IDispatch **ppdispVal; SAFEARRAY **pparray; struct tagVARIANT *pvarVal; PVOID byref; CHAR cVal; USHORT uiVal; ULONG ulVal; ULONGLONG ullVal; INT intVal; UINT uintVal; DECIMAL *pdecVal; CHAR *pcVal; USHORT *puiVal; ULONG *pulVal; ULONGLONG *pullVal; INT *pintVal; UINT *puintVal; struct __tagBRECORD { PVOID pvRecord; IRecordInfo *pRecInfo; } __VARIANT_NAME_4; } __VARIANT_NAME_3; } __VARIANT_NAME_2; DECIMAL decVal; } __VARIANT_NAME_1; } VARIANT;
typedef VARIANT *LPVARIANT;
typedef VARIANT *LPVARIANTARG;
typedef struct tagTYPEDESC { union { struct tagTYPEDESC *lptdesc; struct tagARRAYDESC *lpadesc; HREFTYPE hreftype; }; VARTYPE vt; } TYPEDESC;
typedef struct tagARRAYDESC { TYPEDESC tdescElem; USHORT cDims; SAFEARRAYBOUND rgbounds[1]; } ARRAYDESC;
typedef struct tagPARAMDESCEX { ULONG cBytes; VARIANTARG varDefaultValue; } PARAMDESCEX;
typedef PARAMDESCEX *LPPARAMDESCEX;
typedef struct tagPARAMDESC { LPPARAMDESCEX pparamdescex; USHORT wParamFlags; } PARAMDESC;
typedef PARAMDESC *LPPARAMDESC;
typedef struct tagIDLDESC { ULONG_PTR dwReserved; USHORT wIDLFlags; } IDLDESC;
typedef IDLDESC *LPIDLDESC;
typedef struct tagELEMDESC { TYPEDESC tdesc; union { IDLDESC idldesc; PARAMDESC paramdesc; }; } ELEMDESC;
typedef ELEMDESC *LPELEMDESC;
typedef struct tagTYPEATTR { GUID guid; LCID lcid; DWORD dwReserved; MEMBERID memidConstructor; MEMBERID memidDestructor; LPOLESTR lpstrSchema; ULONG cbSizeInstance; TYPEKIND typekind; WORD cFuncs; WORD cVars; WORD cImplTypes; WORD cbSizeVft; WORD cbAlignment; WORD wTypeFlags; WORD wMajorVerNum; WORD wMinorVerNum; TYPEDESC tdescAlias; IDLDESC idldescType; } TYPEATTR;
typedef TYPEATTR *LPTYPEATTR;
typedef struct tagDISPPARAMS { VARIANTARG *rgvarg; DISPID *rgdispidNamedArgs; UINT cArgs; UINT cNamedArgs; } DISPPARAMS;
typedef struct tagEXCEPINFO { WORD wCode; WORD wReserved; BSTR bstrSource; BSTR bstrDescription; BSTR bstrHelpFile; DWORD dwHelpContext; PVOID pvReserved; HRESULT (__stdcall *pfnDeferredFillIn)( struct tagEXCEPINFO * ); SCODE scode; } EXCEPINFO;
typedef EXCEPINFO *LPEXCEPINFO;
typedef struct tagFUNCDESC { MEMBERID memid; SCODE *lprgscode; ELEMDESC *lprgelemdescParam; FUNCKIND funckind; INVOKEKIND invkind; CALLCONV callconv; SHORT cParams; SHORT cParamsOpt; SHORT oVft; SHORT cScodes; ELEMDESC elemdescFunc; WORD wFuncFlags; } FUNCDESC;
typedef FUNCDESC *LPFUNCDESC;
typedef struct tagVARDESC { MEMBERID memid; LPOLESTR lpstrSchema; union { ULONG oInst; VARIANT *lpvarValue; }; ELEMDESC elemdescVar; WORD wVarFlags; VARKIND varkind; } VARDESC;
typedef VARDESC *LPVARDESC;
typedef struct tagCLEANLOCALSTORAGE { IUnknown *pInterface; PVOID pStorage; DWORD flags; } CLEANLOCALSTORAGE;
typedef struct tagCUSTDATAITEM { GUID guid; VARIANTARG varValue; } CUSTDATAITEM;
typedef CUSTDATAITEM *LPCUSTDATAITEM;
typedef struct tagCUSTDATA { DWORD cCustData; LPCUSTDATAITEM prgCustData; } CUSTDATA;
typedef CUSTDATA *LPCUSTDATA;
typedef struct tagBINDPTR { FUNCDESC *lpfuncdesc; VARDESC *lpvardesc; ITypeComp *lptcomp; } BINDPTR;
typedef BINDPTR *LPBINDPTR;
typedef struct tagTLIBATTR { GUID guid; LCID lcid; SYSKIND syskind; WORD wMajorVerNum; WORD wMinorVerNum; WORD wLibFlags; } TLIBATTR;
typedef TLIBATTR *LPTLIBATTR;
typedef ICreateTypeInfo *LPCREATETYPEINFO;
typedef ICreateTypeInfo2 *LPCREATETYPEINFO2;
typedef ICreateTypeLib *LPCREATETYPELIB;
typedef ICreateTypeLib2 *LPCREATETYPELIB2;
typedef IDispatch *LPDISPATCH;
typedef IEnumVARIANT *LPENUMVARIANT;
typedef ITypeComp *LPTYPECOMP;
typedef ITypeInfo *LPTYPEINFO;
typedef ITypeInfo2 *LPTYPEINFO2;
typedef ITypeLib *LPTYPELIB;
typedef ITypeLib2 *LPTYPELIB2;
typedef ITypeChangeEvents *LPTYPECHANGEEVENTS;
typedef IErrorInfo *LPERRORINFO;
typedef ICreateErrorInfo *LPCREATEERRORINFO;
typedef ISupportErrorInfo *LPSUPPORTERRORINFO;
typedef IRecordInfo *LPRECORDINFO;
typedef IErrorLog *LPERRORLOG;
typedef IPropertyBag *LPPROPERTYBAG;
