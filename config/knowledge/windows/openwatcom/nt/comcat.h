/* comcat.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define CATDESC_MAX 128
typedef struct tagCATEGORYINFO { CATID catid; LCID lcid; OLECHAR szDescription[CATDESC_MAX]; } CATEGORYINFO;
typedef CATEGORYINFO *LPCATEGORYINFO;
typedef IEnumGUID *LPENUMGUID;
typedef IEnumCATEGORYINFO *LPENUMCATEGORYINFO;
typedef ICatRegister *LPCATREGISTER;
typedef ICatInformation *LPCATINFORMATION;
