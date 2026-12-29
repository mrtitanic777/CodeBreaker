/* fdi.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef void *HFDI;
typedef struct { long cbCabinet; USHORT cFolders; USHORT cFiles; USHORT setID; USHORT iCabinet; BOOL fReserve; BOOL hasprev; BOOL hasnext; } FDICABINETINFO, FAR *PFDICABINETINFO;
typedef struct { LONG cb; char FAR *psz1; char FAR *psz2; char FAR *psz3; void FAR *pv; INT_PTR hf; USHORT date; USHORT time; USHORT attribs; USHORT setID; USHORT iCabinet; USHORT iFolder; FDIERROR fdie; } FDINOTIFICATION, *PFDINOTIFICATION;
typedef struct { int erfOper; int erfType; BOOL fError; } ERF, FAR *PERF;
BOOL DIAMONDAPI FDICopy( HFDI, char *, char *, int, PFNFDINOTIFY, PFNFDIDECRYPT, void * );
HFDI DIAMONDAPI FDICreate( PFNALLOC, PFNFREE, PFNOPEN, PFNREAD, PFNWRITE, PFNCLOSE, PFNSEEK, int, PERF );
BOOL DIAMONDAPI FDIDestroy( HFDI );
BOOL DIAMONDAPI FDIIsCabinet( HFDI, INT_PTR, PFDICABINETINFO );
BOOL DIAMONDAPI FDITruncateCabinet( HFDI, char *, USHORT );
