/* stress.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#pragma pack( __push, 1 )
#define EDS_WIN 1
#define EDS_CUR 2
#define EDS_TEMP 3
int WINAPI AllocDiskSpace( long, UINT );
int WINAPI AllocFileHandles( int );
BOOL WINAPI AllocGDIMem( UINT );
BOOL WINAPI AllocMem( DWORD );
BOOL WINAPI AllocUserMem( UINT );
void WINAPI FreeAllMem( void );
void WINAPI FreeAllGDIMem( void );
void WINAPI FreeAllUserMem( void );
int WINAPI GetFreeFileHandles( void );
void WINAPI UnAllocDiskSpace( UINT );
void WINAPI UnAllocFileHandles( void );
#pragma pack( __pop )
