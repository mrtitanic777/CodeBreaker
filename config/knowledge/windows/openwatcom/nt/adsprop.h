/* adsprop.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef struct _ADSPROPINITPARAMS { DWORD dwSize; DWORD dwFlags; HRESULT hr; IDirectoryObject *pDsObj; LPWSTR pwzCN; PADS_ATTR_INFO pWritableAttrs; } ADSPROPINITPARAMS;
typedef ADSPROPINITPARAMS *PADSPROPINITPARAMS;
typedef struct _ADSPROPERROR { HWND hwndPage; PWSTR pszPageTitle; PWSTR pszObjPath; PWSTR pszObjClass; HRESULT hr; PWSTR pszError; } ADSPROPERROR;
typedef ADSPROPERROR *PADSPROPERROR;
STDAPI_( BOOL ) ADsPropCheckIfWritable( const PWSTR, const PADS_ATTR_INFO );
STDAPI ADsPropCreateNotifyObj( LPDATAOBJECT, PWSTR, HWND * );
STDAPI_( BOOL ) ADsPropGetInitInfo( HWND, PADSPROPINITPARAMS );
STDAPI_( BOOL ) ADsPropSendErrorMessage( HWND, PADSPROPERROR );
STDAPI_( BOOL ) ADsPropSetHwnd( HWND, HWND );
STDAPI_( BOOL ) ADsPropSetHwndWithTitle( HWND, HWND, PTSTR );
STDAPI_( BOOL ) ADsPropShowErrorDialog( HWND, HWND );
