/* scode.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef SCODE *PSCODE;
typedef void FAR *HRESULT;
#define NOERROR 0
#define SEVERITY_SUCCESS 0
#define SEVERITY_ERROR 1
#define FACILITY_NULL 0x0000
#define FACILITY_RPC 0x0001
#define FACILITY_DISPATCH 0x0002
#define FACILITY_STORAGE 0x0003
#define FACILITY_ITF 0x0004
#define S_OK 0L
STDAPI PropagateResult( HRESULT, SCODE );
