/* ctl3d.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define CTL3D_BUTTONS 0x0001
#define CTL3D_LISTBOXES 0x0002
#define CTL3D_EDITS 0x0004
#define CTL3D_COMBOS 0x0008
#define CTL3D_STATICTEXTS 0x0010
#define CTL3D_STATICFRAMES 0x0020
#define CTL3D_ALL 0xffff
#define CTL3D_NODLGWINDOW 0x00010000
#define CTL3D_NOBORDER 0
#define CTL3D_BORDER 1
#define CTL3D_NOSUBCLASS 0
#define CTL3D_SUBCLASS 1
#define CTL3D_3DCHECK 26567
BOOL Init32Ctl3d( void );
void Fini32Ctl3d( void );
BOOL WINAPI Ctl3dAutoSubclass( HANDLE );
BOOL WINAPI Ctl3dColorChange( void );
HBRUSH WINAPI Ctl3dCtlColor( HDC, LONG );
HBRUSH WINAPI Ctl3dCtlColorEx( UINT, WPARAM, LPARAM );
LONG WINAPI Ctl3dDlgFramePaint( HWND, UINT, WPARAM, LPARAM );
BOOL WINAPI Ctl3dEnabled( void );
WORD WINAPI Ctl3dGetVer( void );
BOOL WINAPI Ctl3dRegister( HANDLE );
BOOL WINAPI Ctl3dSubclassCtl( HWND );
BOOL WINAPI Ctl3dSubclassDlg( HWND, WORD );
BOOL WINAPI Ctl3dSubclassDlgEx( HWND, DWORD );
BOOL WINAPI Ctl3dUnregister( HANDLE );
VOID WINAPI Ctl3dWinIniChange( void );
