/* dsquery.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define DSQPF_NOSAVE 0x00000001L
#define DSQPF_SAVELOCATION 0x00000002L
#define DSQPF_SHOWHIDDENOBJECTS 0x00000004L
#define DSQPF_ENABLEADMINFEATURES 0x00000008L
#define DSQPF_ENABLEADVANCEDFEATURES 0x00000010L
#define DSQPF_HASCREDENTIALS 0x00000020L
#define DSQPF_NOCHOOSECOLUMNS 0x00000040L
#define DSCOLUMNPROP_ADSPATH (-1L)
#define DSCOLUMNPROP_OBJECTCLASS (-2L)
typedef struct { DWORD cbStruct; DWORD dwFlags; LPWSTR pDefaultScope; LPWSTR pDefaultSaveLocation; LPWSTR pUserName; LPWSTR pPassword; LPWSTR pServer; } DSQUERYINITPARAMS;
typedef DSQUERYINITPARAMS *LPDSQUERYINITPARAMS;
typedef struct { DWORD dwFlags; INT fmt; INT cx; INT idsName; LONG offsetProperty; DWORD dwReserved; } DSCOLUMN;
typedef DSCOLUMN *LPDSCOLUMN;
typedef struct { DWORD cbStruct; DWORD dwFlags; HINSTANCE hInstance; LONG offsetQuery; LONG iColumns; DWORD dwReserved; DSCOLUMN aColumns[1]; } DSQUERYPARAMS;
typedef DSQUERYPARAMS *LPDSQUERYPARAMS;
typedef struct { DWORD cbStruct; LONG cClasses; DWORD offsetClass[1]; } DSQUERYCLASSLIST;
typedef DSQUERYCLASSLIST *LPDSQUERYCLASSINIT;
