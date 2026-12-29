/* variant.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef OLECHAR FAR *LPOLESTR;
typedef const OLECHAR FAR *LPCOLESTR;
typedef OLECHAR FAR *BSTR;
typedef BSTR FAR *LPBSTR;
#define FADF_AUTO 0x0001
#define FADF_STATIC 0x0002
#define FADF_EMBEDDED 0x0004
#define FADF_FIXEDSIZE 0x0010
#define FADF_BSTR 0x0100
#define FADF_UNKNOWN 0x0200
#define FADF_DISPATCH 0x0400
#define FADF_VARIANT 0x0800
#define VARIANT_TRUE 0xFFFF
#define VARIANT_FALSE 0
#define VT_VECTOR 0x1000
#define VT_ARRAY 0x2000
#define VT_BYREF 0x4000
#define VT_RESERVED 0x8000
typedef struct FARSTRUCT tagSAFEARRAYBOUND { unsigned long cElements; long lLbound; } SAFEARRAYBOUND;
typedef SAFEARRAYBOUND FAR *LPSAFEARRAYBOUND;
typedef struct FARSTRUCT tagSAFEARRAY { unsigned short cDims; unsigned short fFeatures; unsigned short cbElements; unsigned short cLocks; unsigned long handle; void HUGEP *pvData; SAFEARRAYBOUND rgsabound[1]; } SAFEARRAY;
typedef SAFEARRAY FAR *LPSAFEARRAY;
typedef struct FARSTRUCT tagCY { unsigned long Lo; long Hi; } CY;
typedef struct FARSTRUCT tagVARIANT { VARTYPE vt; unsigned short wReserved1; unsigned short wReserved2; unsigned short wReserved3; union { unsigned char bVal; short iVal; long lVal; float fltVal; double dblVal; #if !defined( __cplusplus ) && !defined( bool ) VARIANT_BOOL bool; #endif VARIANT_BOOL boolVal; SCODE scode; CY cyVal; DATE date; BSTR bstrVal; IUnknown FAR *punkVal; IDispatch FAR *pdispVal; SAFEARRAY FAR *parray; unsigned char FAR *pbVal; short FAR *piVal; long FAR *plVal; float FAR *pfltVal; double FAR *pdblVal; VARIANT_BOOL FAR *pbool; VARIANT_BOOL FAR *pboolVal; SCODE FAR *pscode; CY FAR *pcyVal; DATE FAR *pdate; BSTR FAR *pbstrVal; IUnknown FAR * FAR *ppunkVal; IDispatch FAR * FAR *ppdispVal; SAFEARRAY FAR * FAR *pparray; struct FARSTRUCT tagVARIANT FAR *pvarVal; void FAR *byref; #ifdef NONAMELESSUNION } u; #else };
typedef VARIANT FAR *LPVARIANT;
typedef VARIANT FAR *LPVARIANTARG;
