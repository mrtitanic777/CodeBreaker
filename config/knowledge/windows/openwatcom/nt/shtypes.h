/* shtypes.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef const SHCOLUMNID *LPCSHCOLUMNID;
#pragma pack( __push, 1 )
typedef struct _SHITEMID { USHORT cb; BYTE abID[1]; } SHITEMID;
typedef SHITEMID *LPSHITEMID;
typedef const SHITEMID *LPCSHITEMID;
#pragma pack( __pop )
#pragma pack( __push, 1 )
typedef struct _ITEMIDLIST { SHITEMID mkid; } ITEMIDLIST;
typedef ITEMIDLIST *LPITEMIDLIST;
typedef ITEMIDLIST *LPCITEMIDLIST;
typedef ITEMIDLIST_ABSOLUTE *PIDLIST_ABSOLUTE;
typedef const ITEMIDLIST_ABSOLUTE *PCIDLIST_ABSOLUTE;
typedef const ITEMIDLIST_ABSOLUTE *PCUIDLIST_ABSOLUTE;
typedef ITEMIDLIST_RELATIVE *PIDLIST_RELATIVE;
typedef ITEMIDLIST_RELATIVE *PUIDLIST_RELATIVE;
typedef const ITEMIDLIST_RELATIVE *PCIDLIST_RELATIVE;
typedef const ITEMIDLIST_RELATIVE *PCUIDLIST_RELATIVE;
typedef ITEMID_CHILD *PITEMID_CHILD;
typedef const ITEMID_CHILD *PCITEMID_CHILD;
typedef ITEMID_CHILD *PUITEMID_CHILD;
typedef const ITEMID_CHILD *PCUITEMID_CHILD;
typedef PCUITEMID_CHILD const *PCUITEMID_CHILD_ARRAY;
typedef PCUIDLIST_RELATIVE const *PCUIDLIST_RELATIVE_ARRAY;
typedef PCIDLIST_ABSOLUTE const *PCIDLIST_ABSOLUTE_ARRAY;
typedef PCUIDLIST_ABSOLUTE const *PCUIDLIST_ABSOLUTE_ARRAY;
#pragma pack( __pop )
#pragma pack( __push, 8 )
typedef struct _STRRET { UINT uType; union { LPWSTR pOleStr; UINT uOffset; char cStr[MAX_PATH]; } DUMMYUNIONNAME; } STRRET;
typedef STRRET *LPSTRRET;
#pragma pack( __pop )
#pragma pack( __push, 1 )
typedef struct _SHELLDETAILS { int fmt; int cxChar; STRRET str; } SHELLDETAILS;
typedef SHELLDETAILS *LPSHELLDETAILS;
#pragma pack( __pop )
typedef struct _COMDLG_FILTERSPEC { LPCWSTR pszName; LPCWSTR pszSpec; } COMDLG_FILTERSPEC;
typedef struct tagMACHINE_ID { char szName[16]; } MACHINE_ID;
typedef struct tagDOMAIN_RELATIVE_OBJECTID { GUID guidVolume; GUID guidObject; } DOMAIN_RELATIVE_OBJECTID;
