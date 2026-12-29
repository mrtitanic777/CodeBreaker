/* win16.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#pragma pack( __push, 1 )
typedef BYTE NEAR *PBYTE;
typedef BYTE FAR *LPBYTE;
typedef int NEAR *PINT;
typedef int FAR *LPINT;
typedef WORD NEAR *PWORD;
typedef WORD FAR *LPWORD;
typedef long NEAR *PLONG;
typedef long FAR *LPLONG;
typedef DWORD NEAR *PDWORD;
typedef DWORD FAR *LPDWORD;
typedef void FAR *LPVOID;
#define FALSE 0
#define TRUE 1
typedef char NEAR *PSTR;
typedef char NEAR *NPSTR;
typedef char FAR *LPSTR;
typedef const char FAR *LPCSTR;
typedef const void NEAR *HANDLE;
DECLARE_HANDLE( HSTR );
DECLARE_HANDLE( HINSTANCE );
DECLARE_HANDLE( HTASK );
DECLARE_HANDLE( HDC );
DECLARE_HANDLE( HBITMAP );
DECLARE_HANDLE( HPEN );
DECLARE_HANDLE( HBRUSH );
DECLARE_HANDLE( HRGN );
DECLARE_HANDLE( HPALETTE );
DECLARE_HANDLE( HFONT );
DECLARE_HANDLE( HWND );
DECLARE_HANDLE( HRSRC );
DECLARE_HANDLE( HMETAFILE );
DECLARE_HANDLE( HMENU );
DECLARE_HANDLE( HICON );
DECLARE_HANDLE( HACCEL );
DECLARE_HANDLE( HDWP );
DECLARE_HANDLE32( HHOOK );
DECLARE_HANDLE( HDRVR );
typedef HANDLE *PHANDLE;
typedef HANDLE NEAR *SPHANDLE;
typedef HANDLE FAR *LPHANDLE;
typedef struct tagRECT { int left; int top; int right; int bottom; } RECT;
typedef RECT *PRECT;
typedef RECT NEAR *NPRECT;
typedef RECT FAR *LPRECT;
typedef struct tagPOINT { int x; int y; } POINT;
typedef POINT *PPOINT;
typedef POINT NEAR *NPPOINT;
typedef POINT FAR *LPPOINT;
typedef struct tagSIZE { int cx; int cy; } SIZE;
typedef SIZE *PSIZE;
typedef SIZE NEAR *NPSIZE;
typedef SIZE FAR *LPSIZE;
#define WM_SPOOLERSTATUS 0x002A
#define WF_PMODE 0x0001
#define WF_CPU286 0x0002
#define WF_CPU386 0x0004
#define WF_CPU486 0x0008
#define WF_STANDARD 0x0010
#define WF_WIN286 0x0010
#define WF_ENHANCED 0x0020
#define WF_WIN386 0x0020
#define WF_CPU086 0x0040
#define WF_CPU186 0x0080
#define WF_LARGEFRAME 0x0100
#define WF_SMALLFRAME 0x0200
#define WF_PAGING 0x0800
#define WF_WLO 0x8000
#define EW_RESTARTWINDOWS 0x00000042L
#define SEM_FAILCRITICALERRORS 0x0001
#define SEM_NOGPFAULTERRORBOX 0x0002
#define SEM_NOOPENFILEERRORBOX 0x8000
#define HINSTANCE_ERROR ((HINSTANCE)32)
#define WEP_SYSTEM_EXIT 1
#define WEP_FREE_DLL 0
#define TF_FORCEDRIVE ((BYTE)0x80)
#define DRIVE_REMOVABLE 2
#define DRIVE_FIXED 3
#define DRIVE_REMOTE 4
#define WN_SUCCESS 0x0000
#define WN_NOT_SUPPORTED 0x0001
#define WN_NET_ERROR 0x0002
#define WN_MORE_DATA 0x0003
#define WN_BAD_POINTER 0x0004
#define WN_BAD_VALUE 0x0005
#define WN_BAD_PASSWORD 0x0006
#define WN_ACCESS_DENIED 0x0007
#define WN_FUNCTION_BUSY 0x0008
#define WN_WINDOWS_ERROR 0x0009
#define WN_BAD_USER 0x000A
#define WN_OUT_OF_MEMORY 0x000B
#define WN_CANCEL 0x000C
#define WN_CONTINUE 0x000D
#define WN_NOT_CONNECTED 0x0030
#define WN_OPEN_FILES 0x0031
#define WN_BAD_NETNAME 0x0032
#define WN_BAD_LOCALNAME 0x0033
#define WN_ALREADY_CONNECTED 0x0034
#define WN_DEVICE_ERROR 0x0035
#define WN_CONNECTION_CLOSED 0x0036
#define WM_WININICHANGE 0x001A
typedef struct tagWINDEBUGINFO { UINT flags; DWORD dwOptions; DWORD dwFilter; char achAllocModule[8]; DWORD dwAllocBreak; DWORD dwAllocCount; } WINDEBUGINFO;
typedef int FAR *LPCATCHBUF;
typedef struct tagSEGINFO { UINT offSegment; UINT cbSegment; UINT flags; UINT cbAlloc; HGLOBAL h; UINT alignShift; UINT reserved[2]; } SEGINFO;
typedef SEGINFO FAR *LPSEGINFO;
typedef struct tagOFSTRUCT { BYTE cBytes; BYTE fFixedDisk; UINT nErrCode; BYTE reserved[4]; char szPathName[128]; } OFSTRUCT;
typedef OFSTRUCT *POFSTRUCT;
typedef OFSTRUCT NEAR *NPOFSTRUCT;
typedef OFSTRUCT FAR *LPOFSTRUCT;
int PASCAL WinMain( HINSTANCE, HINSTANCE, LPSTR, int );
int WINAPI AccessResource( HINSTANCE, HRSRC );
HGLOBAL WINAPI AllocResource( HINSTANCE, HRSRC, DWORD );
int WINAPI Catch( int FAR * );
void WINAPI DebugBreak( void );
void WINAPI DirectedYield( HTASK );
void WINAPI FatalAppExit( UINT, LPCSTR );
void WINAPI FatalExit( int );
HRSRC WINAPI FindResource( HINSTANCE, LPCSTR, LPCSTR );
void WINAPI FreeLibrary( HINSTANCE );
BOOL WINAPI FreeModule( HINSTANCE );
void WINAPI FreeProcInstance( FARPROC );
BOOL WINAPI FreeResource( HGLOBAL );
HGLOBAL WINAPI GetCodeHandle( FARPROC );
void WINAPI GetCodeInfo( FARPROC, SEGINFO FAR * );
UINT WINAPI GetCurrentPDB( void );
HTASK WINAPI GetCurrentTask( void );
LPSTR WINAPI GetDOSEnvironment( void );
UINT WINAPI GetDriveType( int );
DWORD WINAPI GetFreeSpace( UINT );
int WINAPI GetInstanceData( HINSTANCE, BYTE NEAR *, int );
int WINAPI GetModuleFileName( HINSTANCE, LPSTR, int );
HMODULE WINAPI GetModuleHandle( LPCSTR );
int WINAPI GetModuleUsage( HINSTANCE );
UINT WINAPI GetNumTasks( void );
UINT WINAPI GetPrivateProfileInt( LPCSTR, LPCSTR, int, LPCSTR );
int WINAPI GetPrivateProfileString( LPCSTR, LPCSTR, LPCSTR, LPSTR, int, LPCSTR );
FARPROC WINAPI GetProcAddress( HINSTANCE, LPCSTR );
UINT WINAPI GetProfileInt( LPCSTR, LPCSTR, int );
int WINAPI GetProfileString( LPCSTR, LPCSTR, LPCSTR, LPSTR, int );
UINT WINAPI GetSystemDirectory( LPSTR, UINT );
BYTE WINAPI GetTempDrive( char );
int WINAPI GetTempFileName( BYTE, LPCSTR, UINT, LPSTR );
DWORD WINAPI GetVersion( void );
DWORD WINAPI GetWinFlags( void );
UINT WINAPI GetWindowsDirectory( LPSTR, UINT );
HINSTANCE WINAPI LoadLibrary( LPCSTR );
HINSTANCE WINAPI LoadModule( LPCSTR, LPVOID );
HGLOBAL WINAPI LoadResource( HINSTANCE, HRSRC );
FARPROC WINAPI MakeProcInstance( FARPROC, HINSTANCE );
void WINAPI OutputDebugString( LPCSTR );
UINT WINAPI SetErrorMode( UINT );
RSRCHDLRPROC WINAPI SetResourceHandler( HINSTANCE, LPCSTR, RSRCHDLRPROC );
LONG WINAPI SetSwapAreaSize( UINT );
DWORD WINAPI SizeofResource( HINSTANCE, HRSRC );
void WINAPI SwapRecording( UINT );
void WINAPI SwitchStackBack( void );
void WINAPI SwitchStackTo( UINT, UINT, UINT );
void WINAPI Throw( const int FAR *, int );
void WINAPI ValidateCodeSegments( void );
UINT WINAPI WinExec( LPCSTR, UINT );
BOOL WINAPI WritePrivateProfileString( LPCSTR, LPCSTR, LPCSTR, LPCSTR );
BOOL WINAPI WriteProfileString( LPCSTR, LPCSTR, LPCSTR );
void WINAPI Yield( void );
void FAR * WINAPI LockResource( HGLOBAL );
char FAR * WINAPI LockResource( HGLOBAL );
UINT WINAPI AllocDStoCSAlias( UINT );
UINT WINAPI AllocSelector( UINT );
UINT WINAPI FreeSelector( UINT );
DWORD WINAPI GetSelectorBase( UINT );
DWORD WINAPI GetSelectorLimit( UINT );
HGLOBAL WINAPI GlobalAlloc( UINT, DWORD );
DWORD WINAPI GlobalCompact( DWORD );
DWORD WINAPI GlobalDosAlloc( DWORD );
UINT WINAPI GlobalDosFree( UINT );
void WINAPI GlobalFix( HGLOBAL );
UINT WINAPI GlobalFlags( HGLOBAL );
HGLOBAL WINAPI GlobalFree( HGLOBAL );
DWORD WINAPI GlobalHandle( UINT );
HGLOBAL WINAPI GlobalLRUNewest( HGLOBAL );
HGLOBAL WINAPI GlobalLRUOldest( HGLOBAL );
void WINAPI GlobalNotify( GNOTIFYPROC );
UINT WINAPI GlobalPageLock( HGLOBAL );
UINT WINAPI GlobalPageUnlock( HGLOBAL );
HGLOBAL WINAPI GlobalReAlloc( HGLOBAL, DWORD, UINT );
DWORD WINAPI GlobalSize( HGLOBAL );
BOOL WINAPI GlobalUnWire( HGLOBAL );
void WINAPI GlobalUnfix( HGLOBAL );
BOOL WINAPI GlobalUnlock( HGLOBAL );
void WINAPI LimitEmsPages( DWORD );
HLOCAL WINAPI LocalAlloc( UINT, UINT );
UINT WINAPI LocalCompact( UINT );
UINT WINAPI LocalFlags( HLOCAL );
HLOCAL WINAPI LocalFree( HLOCAL );
BOOL WINAPI LocalInit( UINT, UINT, UINT );
HLOCAL WINAPI LocalReAlloc( HLOCAL, UINT, UINT );
UINT WINAPI LocalShrink( HLOCAL, UINT );
UINT WINAPI LocalSize( HLOCAL );
BOOL WINAPI LocalUnlock( HLOCAL );
HGLOBAL WINAPI LockSegment( UINT );
UINT WINAPI PrestoChangoSelector( UINT, UINT );
UINT WINAPI SetHandleCount( UINT );
UINT WINAPI SetSelectorBase( UINT, DWORD );
UINT WINAPI SetSelectorLimit( UINT, DWORD );
void WINAPI UnlockSegment( UINT );
void WINAPI ValidateFreeSpaces( void );
void FAR * WINAPI GlobalLock( HGLOBAL );
void FAR * WINAPI GlobalWire( HGLOBAL );
void NEAR * WINAPI LocalLock( HLOCAL );
char FAR * WINAPI GlobalLock( HGLOBAL );
char FAR * WINAPI GlobalWire( HGLOBAL );
char NEAR * WINAPI LocalLock( HLOCAL );
HLOCAL WINAPI LocalHandle( void NEAR * );
HLOCAL WINAPI LocalHandle( UINT );
HFILE WINAPI _lclose( HFILE );
HFILE WINAPI _lcreat( LPCSTR, int );
LONG WINAPI _llseek( HFILE, LONG, int );
HFILE WINAPI _lopen( LPCSTR, int );
UINT WINAPI _lread( HFILE, void __huge *, UINT );
UINT WINAPI _lwrite( HFILE, const void __huge *, UINT );
HFILE WINAPI OpenFile( LPCSTR, OFSTRUCT FAR *, UINT );
ATOM WINAPI AddAtom( LPCSTR );
ATOM WINAPI DeleteAtom( ATOM );
ATOM WINAPI FindAtom( LPCSTR );
HLOCAL WINAPI GetAtomHandle( ATOM );
UINT WINAPI GetAtomName( ATOM, LPSTR, int );
BOOL WINAPI InitAtomTable( int );
LPSTR WINAPI lstrcat( LPSTR, LPCSTR );
LPSTR WINAPI lstrcpy( LPSTR, LPCSTR );
int WINAPI lstrlen( LPCSTR );
BOOL WINAPI IsBadCodePtr( FARPROC );
BOOL WINAPI IsBadHugeReadPtr( const void __huge *, DWORD );
BOOL WINAPI IsBadHugeWritePtr( void __huge *, DWORD );
BOOL WINAPI IsBadReadPtr( const void FAR *, UINT );
BOOL WINAPI IsBadStringPtr( const void FAR *, UINT );
BOOL WINAPI IsBadWritePtr( void FAR *, UINT );
BOOL WINAPI IsTask( HTASK );
void FAR __cdecl DebugOutput( UINT, LPCSTR, ... );
BOOL WINAPI GetWinDebugInfo( WINDEBUGINFO FAR * , UINT );
void WINAPI LogError( UINT, void FAR * );
void WINAPI LogParamError( UINT, FARPROC, void FAR* );
BOOL WINAPI SetWinDebugInfo( const WINDEBUGINFO FAR * );
long WINAPI _hread( HFILE, void __huge *, long );
long WINAPI _hwrite( HFILE, const void __huge *, long );
void WINAPI hmemcpy( void __huge *, const void __huge *, long );
LPSTR WINAPI lstrcpyn( LPSTR, LPCSTR, int );
BOOL WINAPI IsDBCSLeadByte( BYTE );
void WINAPI AnsiToOem( const char __huge *, char __huge * );
void WINAPI AnsiToOemBuff( LPCSTR, LPSTR, UINT );
void WINAPI OemToAnsi( const char __huge *, char __huge * );
void WINAPI OemToAnsiBuff( LPCSTR, LPSTR, UINT );
int WINAPI GetKBCodePage( void );
int WINAPI GetKeyNameText( LONG, LPSTR, int );
int WINAPI GetKeyboardType( int );
UINT WINAPI MapVirtualKey( UINT, UINT );
DWORD WINAPI OemKeyScan( UINT );
int WINAPI ToAscii( UINT, UINT, BYTE FAR *, DWORD FAR *, UINT );
UINT WINAPI VkKeyScan(UINT);
LPSTR WINAPI AnsiLower( LPSTR );
UINT WINAPI AnsiLowerBuff( LPSTR, UINT );
LPSTR WINAPI AnsiNext( LPCSTR );
LPSTR WINAPI AnsiPrev( LPCSTR, LPCSTR );
LPSTR WINAPI AnsiUpper( LPSTR );
UINT WINAPI AnsiUpperBuff( LPSTR, UINT );
BOOL WINAPI ExitWindows( DWORD, UINT );
DWORD WINAPI GetCurrentTime( void );
DWORD WINAPI GetTickCount( void );
DWORD WINAPI GetTimerResolution( void );
int WINAPI LoadString( HINSTANCE, UINT, LPSTR, int );
UINT WINAPI WNetAddConnection( LPSTR, LPSTR, LPSTR );
UINT WINAPI WNetCancelConnection( LPSTR, BOOL );
UINT WINAPI WNetGetConnection( LPSTR, LPSTR, UINT FAR * );
ATOM WINAPI GlobalAddAtom( LPCSTR );
ATOM WINAPI GlobalDeleteAtom( ATOM );
ATOM WINAPI GlobalFindAtom( LPCSTR );
UINT WINAPI GlobalGetAtomName( ATOM, LPSTR, int );
BOOL WINAPI IsCharAlpha( char );
BOOL WINAPI IsCharAlphaNumeric( char );
BOOL WINAPI IsCharLower( char );
BOOL WINAPI IsCharUpper( char );
int WINAPI lstrcmp( LPCSTR, LPCSTR );
int WINAPI lstrcmpi( LPCSTR, LPCSTR );
BOOL WINAPI ExitWindowsExec( LPCSTR, LPCSTR );
UINT WINAPI GetFreeSystemResources( UINT );
int WINAPI ProfInsChk( void );
void WINAPI ProfSetup( int, int );
void WINAPI ProfSampRate( int, int );
void WINAPI ProfStart( void );
void WINAPI ProfStop( void );
void WINAPI ProfClear( void );
void WINAPI ProfFlush( void );
void WINAPI ProfFinish( void );
typedef const void NEAR *HGDIOBJ;
DECLARE_HANDLE( HGDIOBJ );
#define DRIVERVERSION 0
#define TECHNOLOGY 2
#define HORZSIZE 4
#define VERTSIZE 6
#define HORZRES 8
#define VERTRES 10
#define BITSPIXEL 12
#define PLANES 14
#define NUMBRUSHES 16
#define NUMPENS 18
#define NUMMARKERS 20
#define NUMFONTS 22
#define NUMCOLORS 24
#define PDEVICESIZE 26
#define CURVECAPS 28
#define LINECAPS 30
#define POLYGONALCAPS 32
#define TEXTCAPS 34
#define CLIPCAPS 36
#define RASTERCAPS 38
#define ASPECTX 40
#define ASPECTY 42
#define ASPECTXY 44
#define LOGPIXELSX 88
#define LOGPIXELSY 90
#define SIZEPALETTE 104
#define NUMRESERVED 106
#define COLORRES 108
#define MM_TEXT 1
#define MM_LOMETRIC 2
#define MM_HIMETRIC 3
#define MM_LOENGLISH 4
#define MM_HIENGLISH 5
#define MM_TWIPS 6
#define MM_ISOTROPIC 7
#define MM_ANISOTROPIC 8
#define ABSOLUTE 1
#define RELATIVE 2
#define ERROR 0
#define NULLREGION 1
#define SIMPLEREGION 2
#define COMPLEXREGION 3
#define RGN_AND 1
#define RGN_OR 2
#define RGN_XOR 3
#define RGN_DIFF 4
#define RGN_COPY 5
#define PC_RESERVED 0x01
#define PC_EXPLICIT 0x02
#define PC_NOCOLLAPSE 0x04
#define SYSPAL_STATIC 1
#define SYSPAL_NOSTATIC 2
#define ALTERNATE 1
#define WINDING 2
#define FLOODFILLBORDER 0
#define FLOODFILLSURFACE 1
#define ETO_GRAYED 0x0001
#define ETO_OPAQUE 0x0002
#define ETO_CLIPPED 0x0004
#define TRANSPARENT 1
#define OPAQUE 2
#define TA_NOUPDATECP 0x0000
#define TA_UPDATECP 0x0001
#define TA_LEFT 0x0000
#define TA_RIGHT 0x0002
#define TA_CENTER 0x0006
#define TA_TOP 0x0000
#define TA_BOTTOM 0x0008
#define TA_BASELINE 0x0018
#define SP_NOTREPORTED 0x4000
#define SP_ERROR (-1)
#define SP_APPABORT (-2)
#define SP_USERABORT (-3)
#define SP_OUTOFDISK (-4)
#define SP_OUTOFMEMORY (-5)
#define PR_JOBSTATUS 0x0000
#define NEWFRAME 1
#define ABORTDOC 2
#define NEXTBAND 3
#define SETCOLORTABLE 4
#define GETCOLORTABLE 5
#define FLUSHOUTPUT 6
#define DRAFTMODE 7
#define QUERYESCSUPPORT 8
#define SETABORTPROC 9
#define STARTDOC 10
#define ENDDOC 11
#define GETPHYSPAGESIZE 12
#define GETPRINTINGOFFSET 13
#define GETSCALINGFACTOR 14
#define MFCOMMENT 15
#define GETPENWIDTH 16
#define SETCOPYCOUNT 17
#define SELECTPAPERSOURCE 18
#define DEVICEDATA 19
#define PASSTHROUGH 19
#define GETTECHNOLGY 20
#define GETTECHNOLOGY 20
#define SETLINECAP 21
#define SETLINEJOIN 22
#define SETMITERLIMIT 23
#define BANDINFO 24
#define DRAWPATTERNRECT 25
#define GETVECTORPENSIZE 26
#define GETVECTORBRUSHSIZE 27
#define ENABLEDUPLEX 28
#define GETSETPAPERBINS 29
#define GETSETPRINTORIENT 30
#define ENUMPAPERBINS 31
#define SETDIBSCALING 32
#define EPSPRINTING 33
#define ENUMPAPERMETRICS 34
#define GETSETPAPERMETRICS 35
#define POSTSCRIPT_DATA 37
#define POSTSCRIPT_IGNORE 38
#define MOUSETRAILS 39
#define GETEXTENDEDTEXTMETRICS 256
#define GETEXTENTTABLE 257
#define GETPAIRKERNTABLE 258
#define GETTRACKKERNTABLE 259
#define EXTTEXTOUT 512
#define GETFACENAME 513
#define ENABLERELATIVEWIDTHS 768
#define ENABLEPAIRKERNING 769
#define SETKERNTRACK 770
#define SETALLJUSTVALUES 771
#define SETCHARSET 772
#define STRETCHBLT 2048
#define GETSETSCREENPARAMS 3072
#define BEGIN_PATH 4096
#define CLIP_TO_PATH 4097
#define END_PATH 4098
#define EXT_DEVICE_CAPS 4099
#define RESTORE_CTM 4100
#define SAVE_CTM 4101
#define SET_ARC_DIRECTION 4102
#define SET_BACKGROUND_COLOR 4103
#define SET_POLY_MODE 4104
#define SET_SCREEN_ANGLE 4105
#define SET_SPREAD 4106
#define TRANSFORM_CTM 4107
#define SET_CLIP_BOX 4108
#define SET_BOUNDS 4109
#define WM_SYSCOLORCHANGE 0x0015
#define WM_QUERYNEWPALETTE 0x030F
#define WM_PALETTEISCHANGING 0x0310
#define WM_PALETTECHANGED 0x0311
typedef struct tagLOGPEN { UINT lopnStyle; POINT lopnWidth; COLORREF lopnColor; } LOGPEN;
typedef LOGPEN *PLOGPEN;
typedef LOGPEN NEAR *NPLOGPEN;
typedef LOGPEN FAR *LPLOGPEN;
typedef struct tagLOGBRUSH { UINT lbStyle; COLORREF lbColor; int lbHatch; } LOGBRUSH;
typedef LOGBRUSH *PLOGBRUSH;
typedef LOGBRUSH NEAR *NPLOGBRUSH;
typedef LOGBRUSH FAR *LPLOGBRUSH;
typedef PATTERN *PPATTERN;
typedef PATTERN NEAR *NPPATTERN;
typedef PATTERN FAR *LPPATTERN;
typedef struct tagPALETTEENTRY { BYTE peRed; BYTE peGreen; BYTE peBlue; BYTE peFlags; } PALETTEENTRY;
typedef PALETTEENTRY FAR *LPPALETTEENTRY;
typedef struct tagLOGPALETTE { WORD palVersion; WORD palNumEntries; PALETTEENTRY palPalEntry[1]; } LOGPALETTE;
typedef LOGPALETTE *PLOGPALETTE;
typedef LOGPALETTE NEAR *NPLOGPALETTE;
typedef LOGPALETTE FAR *LPLOGPALETTE;
typedef struct tagLOGFONT { int lfHeight; int lfWidth; int lfEscapement; int lfOrientation; int lfWeight; BYTE lfItalic; BYTE lfUnderline; BYTE lfStrikeOut; BYTE lfCharSet; BYTE lfOutPrecision; BYTE lfClipPrecision; BYTE lfQuality; BYTE lfPitchAndFamily; char lfFaceName[LF_FACESIZE]; } LOGFONT;
typedef LOGFONT *PLOGFONT;
typedef LOGFONT NEAR *NPLOGFONT;
typedef LOGFONT FAR *LPLOGFONT;
typedef struct tagTEXTMETRIC { int tmHeight; int tmAscent; int tmDescent; int tmInternalLeading; int tmExternalLeading; int tmAveCharWidth; int tmMaxCharWidth; int tmWeight; BYTE tmItalic; BYTE tmUnderlined; BYTE tmStruckOut; BYTE tmFirstChar; BYTE tmLastChar; BYTE tmDefaultChar; BYTE tmBreakChar; BYTE tmPitchAndFamily; BYTE tmCharSet; int tmOverhang; int tmDigitizedAspectX; int tmDigitizedAspectY; } TEXTMETRIC;
typedef TEXTMETRIC *PTEXTMETRIC;
typedef TEXTMETRIC NEAR *NPTEXTMETRIC;
typedef TEXTMETRIC FAR *LPTEXTMETRIC;
typedef struct tagPANOSE { BYTE bFamilyType; BYTE bSerifStyle; BYTE bWeight; BYTE bProportion; BYTE bContrast; BYTE bStrokeVariation; BYTE bArmStyle; BYTE bLetterform; BYTE bMidline; BYTE bXHeight; } PANOSE;
typedef PANOSE FAR *LPPANOSE;
typedef struct tagOUTLINETEXTMETRIC { UINT otmSize; TEXTMETRIC otmTextMetrics; BYTE otmFiller; PANOSE otmPanoseNumber; UINT otmfsSelection; UINT otmfsType; int otmsCharSlopeRise; int otmsCharSlopeRun; int otmItalicAngle; UINT otmEMSquare; int otmAscent; int otmDescent; UINT otmLineGap; UINT otmsCapEmHeight; UINT otmsXHeight; RECT otmrcFontBox; int otmMacAscent; int otmMacDescent; UINT otmMacLineGap; UINT otmusMinimumPPEM; POINT otmptSubscriptSize; POINT otmptSubscriptOffset; POINT otmptSuperscriptSize; POINT otmptSuperscriptOffset; UINT otmsStrikeoutSize; int otmsStrikeoutPosition; int otmsUnderscorePosition; int otmsUnderscoreSize; PSTR otmpFamilyName; PSTR otmpFaceName; PSTR otmpStyleName; PSTR otmpFullName; } OUTLINETEXTMETRIC;
typedef OUTLINETEXTMETRIC FAR *LPOUTLINETEXTMETRIC;
typedef struct tagNEWTEXTMETRIC { int tmHeight; int tmAscent; int tmDescent; int tmInternalLeading; int tmExternalLeading; int tmAveCharWidth; int tmMaxCharWidth; int tmWeight; BYTE tmItalic; BYTE tmUnderlined; BYTE tmStruckOut; BYTE tmFirstChar; BYTE tmLastChar; BYTE tmDefaultChar; BYTE tmBreakChar; BYTE tmPitchAndFamily; BYTE tmCharSet; int tmOverhang; int tmDigitizedAspectX; int tmDigitizedAspectY; DWORD ntmFlags; UINT ntmSizeEM; UINT ntmCellHeight; UINT ntmAvgWidth; } NEWTEXTMETRIC;
typedef NEWTEXTMETRIC *PNEWTEXTMETRIC;
typedef NEWTEXTMETRIC NEAR *NPNEWTEXTMETRIC;
typedef NEWTEXTMETRIC FAR *LPNEWTEXTMETRIC;
typedef struct tagENUMLOGFONT { LOGFONT elfLogFont; char elfFullName[LF_FULLFACESIZE]; char elfStyle[LF_FACESIZE]; } ENUMLOGFONT;
typedef ENUMLOGFONT FAR *LPENUMLOGFONT;
typedef struct tagGLYPHMETRICS { UINT gmBlackBoxX; UINT gmBlackBoxY; POINT gmptGlyphOrigin; int gmCellIncX; int gmCellIncY; } GLYPHMETRICS;
typedef GLYPHMETRICS FAR *LPGLYPHMETRICS;
typedef struct tagFIXED { UINT fract; int value; } FIXED;
typedef FIXED FAR *LPFIXED;
typedef struct tagMAT2 { FIXED eM11; FIXED eM12; FIXED eM21; FIXED eM22; } MAT2;
typedef MAT2 FAR *LPMAT2;
typedef struct tagPOINTFX { FIXED x; FIXED y; } POINTFX;
typedef POINTFX FAR *LPPOINTFX;
typedef struct tagTTPOLYCURVE { UINT wType; UINT cpfx; POINTFX apfx[1]; } TTPOLYCURVE;
typedef TTPOLYCURVE FAR *LPTTPOLYCURVE;
typedef struct tagTTPOLYGONHEADER { DWORD cb; DWORD dwType; POINTFX pfxStart; } TTPOLYGONHEADER;
typedef TTPOLYGONHEADER FAR *LPTTPOLYGONHEADER;
typedef struct tagABC { int abcA; UINT abcB; int abcC; } ABC;
typedef ABC FAR *LPABC;
typedef struct tagKERNINGPAIR { WORD wFirst; WORD wSecond; int iKernAmount; } KERNINGPAIR;
typedef KERNINGPAIR FAR *LPKERNINGPAIR;
typedef struct tagRASTERIZER_STATUS { int nSize; int wFlags; int nLanguageID; } RASTERIZER_STATUS;
typedef RASTERIZER_STATUS FAR *LPRASTERIZER_STATUS;
typedef struct tagBITMAP { int bmType; int bmWidth; int bmHeight; int bmWidthBytes; BYTE bmPlanes; BYTE bmBitsPixel; void FAR *bmBits; } BITMAP;
typedef BITMAP *PBITMAP;
typedef BITMAP NEAR *NPBITMAP;
typedef BITMAP FAR *LPBITMAP;
typedef struct tagRGBTRIPLE { BYTE rgbtBlue; BYTE rgbtGreen; BYTE rgbtRed; } RGBTRIPLE;
typedef RGBTRIPLE FAR *LPRGBTRIPLE;
typedef struct tagRGBQUAD { BYTE rgbBlue; BYTE rgbGreen; BYTE rgbRed; BYTE rgbReserved; } RGBQUAD;
typedef RGBQUAD FAR *LPRGBQUAD;
typedef struct tagBITMAPCOREHEADER { DWORD bcSize; short bcWidth; short bcHeight; WORD bcPlanes; WORD bcBitCount; } BITMAPCOREHEADER;
typedef BITMAPCOREHEADER *PBITMAPCOREHEADER;
typedef BITMAPCOREHEADER FAR *LPBITMAPCOREHEADER;
typedef struct tagBITMAPINFOHEADER { DWORD biSize; LONG biWidth; LONG biHeight; WORD biPlanes; WORD biBitCount; DWORD biCompression; DWORD biSizeImage; LONG biXPelsPerMeter; LONG biYPelsPerMeter; DWORD biClrUsed; DWORD biClrImportant; } BITMAPINFOHEADER;
typedef BITMAPINFOHEADER *PBITMAPINFOHEADER;
typedef BITMAPINFOHEADER FAR *LPBITMAPINFOHEADER;
typedef struct tagBITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
typedef BITMAPINFO *PBITMAPINFO;
typedef BITMAPINFO FAR *LPBITMAPINFO;
typedef struct tagBITMAPCOREINFO { BITMAPCOREHEADER bmciHeader; RGBTRIPLE bmciColors[1]; } BITMAPCOREINFO;
typedef BITMAPCOREINFO *PBITMAPCOREINFO;
typedef BITMAPCOREINFO FAR *LPBITMAPCOREINFO;
typedef struct tagBITMAPFILEHEADER { UINT bfType; DWORD bfSize; UINT bfReserved1; UINT bfReserved2; DWORD bfOffBits; } BITMAPFILEHEADER;
typedef BITMAPFILEHEADER *PBITMAPFILEHEADER;
typedef BITMAPFILEHEADER FAR *LPBITMAPFILEHEADER;
typedef struct tagMETAFILEPICT { int mm; int xExt; int yExt; HMETAFILE hMF; } METAFILEPICT;
typedef METAFILEPICT FAR *LPMETAFILEPICT;
typedef struct tagMETAHEADER { UINT mtType; UINT mtHeaderSize; UINT mtVersion; DWORD mtSize; UINT mtNoObjects; DWORD mtMaxRecord; UINT mtNoParameters; } METAHEADER;
typedef struct tagHANDLETABLE { HGDIOBJ objectHandle[1]; } HANDLETABLE;
typedef HANDLETABLE *PHANDLETABLE;
typedef HANDLETABLE FAR *LPHANDLETABLE;
typedef struct tagMETARECORD { DWORD rdSize; UINT rdFunction; UINT rdParm[1]; } METARECORD;
typedef METARECORD *PMETARECORD;
typedef METARECORD FAR *LPMETARECORD;
typedef struct { int cbSize; LPCSTR lpszDocName; LPCSTR lpszOutput; } DOCINFO;
typedef DOCINFO FAR *LPDOCINFO;
void WINAPI AnimatePalette( HPALETTE, UINT, UINT, const PALETTEENTRY FAR * );
BOOL WINAPI Arc( HDC, int, int, int, int, int, int, int, int );
BOOL WINAPI Chord( HDC, int, int, int, int, int, int, int, int );
int WINAPI CombineRgn( HRGN, HRGN, HRGN, int );
HDC WINAPI CreateCompatibleDC( HDC );
HDC WINAPI CreateDC( LPCSTR, LPCSTR, LPCSTR, const void FAR * );
HRGN WINAPI CreateEllipticRgn( int, int, int, int );
HRGN WINAPI CreateEllipticRgnIndirect( const RECT FAR * );
HDC WINAPI CreateIC( LPCSTR, LPCSTR, LPCSTR, const void FAR * );
HPALETTE WINAPI CreatePalette( const LOGPALETTE FAR * );
HRGN WINAPI CreatePolyPolygonRgn( const POINT FAR *, const int FAR *, int, int );
HRGN WINAPI CreatePolygonRgn( const POINT FAR *, int, int );
HRGN WINAPI CreateRectRgn( int, int, int, int );
HRGN WINAPI CreateRectRgnIndirect( const RECT FAR * );
HRGN WINAPI CreateRoundRectRgn( int, int, int, int, int, int );
BOOL WINAPI DPtoLP( HDC, POINT FAR *, int );
BOOL WINAPI DeleteDC( HDC );
BOOL WINAPI Ellipse( HDC, int, int, int, int );
BOOL WINAPI EqualRgn( HRGN, HRGN );
int WINAPI Escape( HDC, int, int, LPCSTR, void FAR * );
int WINAPI ExcludeClipRect( HDC, int, int, int, int );
BOOL WINAPI ExtFloodFill( HDC, int, int, COLORREF, UINT );
BOOL WINAPI ExtTextOut( HDC, int, int, UINT, const RECT FAR *, LPCSTR, UINT, int FAR * );
BOOL WINAPI FillRgn( HDC, HRGN, HBRUSH );
BOOL WINAPI FloodFill( HDC, int, int, COLORREF );
BOOL WINAPI FrameRgn( HDC, HRGN, HBRUSH, int, int );
COLORREF WINAPI GetBkColor( HDC );
int WINAPI GetBkMode( HDC );
BOOL WINAPI GetCharWidth( HDC, UINT, UINT, int FAR * );
int WINAPI GetClipBox( HDC, RECT FAR * );
DWORD WINAPI GetCurrentPosition( HDC );
DWORD WINAPI GetDCOrg( HDC );
int WINAPI GetDeviceCaps( HDC, int );
int WINAPI GetEnvironment( LPCSTR, void FAR *, UINT );
int WINAPI GetMapMode( HDC );
COLORREF WINAPI GetNearestColor( HDC, COLORREF );
UINT WINAPI GetNearestPaletteIndex( HPALETTE, COLORREF );
UINT WINAPI GetPaletteEntries( HPALETTE, UINT, UINT, PALETTEENTRY FAR * );
int WINAPI GetPolyFillMode( HDC );
int WINAPI GetRgnBox( HRGN, RECT FAR * );
UINT WINAPI GetSystemPaletteEntries( HDC, UINT, UINT, PALETTEENTRY FAR * );
UINT WINAPI GetSystemPaletteUse( HDC );
UINT WINAPI GetTextAlign( HDC );
int WINAPI GetTextCharacterExtra( HDC );
COLORREF WINAPI GetTextColor( HDC );
DWORD WINAPI GetTextExtent( HDC, LPCSTR, int );
DWORD WINAPI GetViewportExt( HDC );
DWORD WINAPI GetViewportOrg( HDC );
DWORD WINAPI GetWindowExt( HDC );
DWORD WINAPI GetWindowOrg( HDC );
int WINAPI IntersectClipRect( HDC, int, int, int, int );
BOOL WINAPI InvertRgn( HDC, HRGN );
BOOL WINAPI LPtoDP( HDC, POINT FAR *, int );
void WINAPI LineDDA( int, int, int, int, LINEDDAPROC, LPARAM );
BOOL WINAPI LineTo( HDC, int, int );
DWORD WINAPI MoveTo( HDC, int, int );
int WINAPI MulDiv( int, int, int );
int WINAPI OffsetClipRgn( HDC, int, int );
int WINAPI OffsetRgn( HRGN, int, int );
DWORD WINAPI OffsetViewportOrg( HDC, int, int );
DWORD WINAPI OffsetWindowOrg( HDC, int, int );
BOOL WINAPI PaintRgn( HDC, HRGN );
BOOL WINAPI Pie( HDC, int, int, int, int, int, int, int, int );
BOOL WINAPI PolyPolygon( HDC, const POINT FAR *, int FAR *, int );
BOOL WINAPI Polygon( HDC, const POINT FAR *, int );
BOOL WINAPI Polyline( HDC, const POINT FAR *, int );
BOOL WINAPI PtInRegion( HRGN, int, int );
BOOL WINAPI PtVisible( HDC, int, int );
BOOL WINAPI QueryAbort( HDC, int );
UINT WINAPI RealizePalette( HDC );
BOOL WINAPI RectInRegion( HRGN, const RECT FAR * );
BOOL WINAPI RectVisible( HDC, const RECT FAR * );
BOOL WINAPI Rectangle( HDC, int, int, int, int );
BOOL WINAPI ResizePalette( HPALETTE, UINT );
BOOL WINAPI RestoreDC( HDC, int );
BOOL WINAPI RoundRect( HDC, int, int, int, int, int, int );
int WINAPI SaveDC( HDC );
DWORD WINAPI ScaleViewportExt( HDC, int, int, int, int );
DWORD WINAPI ScaleWindowExt( HDC, int, int, int, int );
int WINAPI SelectClipRgn( HDC, HRGN );
HPALETTE WINAPI SelectPalette( HDC, HPALETTE, BOOL );
COLORREF WINAPI SetBkColor( HDC, COLORREF );
int WINAPI SetBkMode( HDC, int );
int WINAPI SetEnvironment( LPCSTR, const void FAR *, UINT );
int WINAPI SetMapMode( HDC, int );
UINT WINAPI SetPaletteEntries( HPALETTE, UINT, UINT, const PALETTEENTRY FAR * );
int WINAPI SetPolyFillMode( HDC, int );
void WINAPI SetRectRgn( HRGN, int, int, int, int );
UINT WINAPI SetSystemPaletteUse( HDC, UINT );
UINT WINAPI SetTextAlign( HDC, UINT );
int WINAPI SetTextCharacterExtra( HDC, int );
COLORREF WINAPI SetTextColor( HDC, COLORREF );
int WINAPI SetTextJustification( HDC, int, int );
DWORD WINAPI SetViewportExt( HDC, int, int );
DWORD WINAPI SetViewportOrg( HDC, int, int );
DWORD WINAPI SetWindowExt( HDC, int, int );
DWORD WINAPI SetWindowOrg( HDC, int, int );
BOOL WINAPI TextOut( HDC, int, int, LPCSTR, int );
int WINAPI AddFontResource( LPCSTR );
HBRUSH WINAPI CreateBrushIndirect( LOGBRUSH FAR * );
HBRUSH WINAPI CreateDIBPatternBrush( HGLOBAL, UINT );
HFONT WINAPI CreateFont( int, int, int, int, int, BYTE, BYTE, BYTE, BYTE, BYTE, BYTE, BYTE, BYTE, LPCSTR );
HFONT WINAPI CreateFontIndirect( const LOGFONT FAR * );
HBRUSH WINAPI CreateHatchBrush( int, COLORREF );
HBRUSH WINAPI CreatePatternBrush( HBITMAP );
HPEN WINAPI CreatePen( int, int, COLORREF );
HPEN WINAPI CreatePenIndirect( LOGPEN FAR * );
HBRUSH WINAPI CreateSolidBrush( COLORREF );
BOOL WINAPI DeleteObject( HGDIOBJ );
DWORD WINAPI GetAspectRatioFilter( HDC );
DWORD WINAPI GetBrushOrg( HDC );
int WINAPI GetObject( HGDIOBJ, int, void FAR * );
HGDIOBJ WINAPI GetStockObject( int );
int WINAPI GetTextFace( HDC, int, LPSTR );
BOOL WINAPI IsGDIObject( HGDIOBJ );
BOOL WINAPI RemoveFontResource( LPCSTR );
HGDIOBJ WINAPI SelectObject( HDC, HGDIOBJ );
DWORD WINAPI SetBrushOrg( HDC, int, int );
DWORD WINAPI SetMapperFlags( HDC, DWORD );
BOOL WINAPI UnrealizeObject( HGDIOBJ );
int WINAPI UpdateColors( HDC );
int WINAPI EnumObjects( HDC, int, GOBJENUMPROC, LPARAM );
int WINAPI EnumObjects( HDC, int, GOBJENUMPROC, LPSTR );
BOOL WINAPI GetTextMetrics( HDC, TEXTMETRIC FAR * );
int WINAPI EnumFonts( HDC, LPCSTR, OLDFONTENUMPROC, LPARAM );
int WINAPI EnumFonts( HDC, LPCSTR, OLDFONTENUMPROC, LPSTR );
BOOL WINAPI BitBlt( HDC, int, int, int, int, HDC, int, int, DWORD );
HBITMAP WINAPI CreateBitmap( int, int, UINT, UINT, const void FAR * );
HBITMAP WINAPI CreateBitmapIndirect( BITMAP FAR * );
HBITMAP WINAPI CreateCompatibleBitmap( HDC, int, int );
HBITMAP WINAPI CreateDIBitmap( HDC, BITMAPINFOHEADER FAR *, DWORD, const void FAR *, BITMAPINFO FAR *, UINT );
HBITMAP WINAPI CreateDiscardableBitmap( HDC, int, int );
LONG WINAPI GetBitmapBits( HBITMAP, LONG, void FAR * );
DWORD WINAPI GetBitmapDimension( HBITMAP );
int WINAPI GetDIBits( HDC, HBITMAP, UINT, UINT, void FAR *, BITMAPINFO FAR *, UINT );
COLORREF WINAPI GetPixel( HDC, int, int );
int WINAPI GetROP2( HDC );
int WINAPI GetStretchBltMode( HDC );
BOOL WINAPI PatBlt( HDC, int, int, int, int, DWORD );
LONG WINAPI SetBitmapBits( HBITMAP, DWORD, const void FAR * );
DWORD WINAPI SetBitmapDimension( HBITMAP, int, int );
int WINAPI SetDIBits( HDC, HBITMAP, UINT, UINT, const void FAR *, BITMAPINFO FAR *, UINT );
int WINAPI SetDIBitsToDevice( HDC, int, int, int, int, int, int, UINT, UINT, void FAR *, BITMAPINFO FAR *, UINT );
COLORREF WINAPI SetPixel( HDC, int, int, COLORREF );
int WINAPI SetROP2( HDC, int );
int WINAPI SetStretchBltMode( HDC, int );
BOOL WINAPI StretchBlt( HDC, int, int, int, int, HDC, int, int, int, int, DWORD );
int WINAPI StretchDIBits( HDC, int, int, int, int, int, int, int, int, const void FAR *, LPBITMAPINFO, UINT, DWORD );
HMETAFILE WINAPI CloseMetaFile( HDC );
HMETAFILE WINAPI CopyMetaFile( HMETAFILE, LPCSTR );
HDC WINAPI CreateMetaFile( LPCSTR );
BOOL WINAPI DeleteMetaFile(HMETAFILE);
BOOL WINAPI EnumMetaFile( HDC, HMETAFILE, MFENUMPROC, LPARAM );
HMETAFILE WINAPI GetMetaFile( LPCSTR );
HGLOBAL WINAPI GetMetaFileBits( HMETAFILE );
BOOL WINAPI PlayMetaFile( HDC, HMETAFILE );
void WINAPI PlayMetaFileRecord( HDC, HANDLETABLE FAR *, METARECORD FAR *, UINT );
HMETAFILE WINAPI SetMetaFileBits( HGLOBAL );
int WINAPI AbortDoc( HDC );
int WINAPI EndDoc( HDC );
int WINAPI EndPage( HDC );
UINT WINAPI GetBoundsRect( HDC, RECT FAR *, UINT );
BOOL WINAPI GetCurrentPositionEx( HDC, POINT FAR * );
BOOL WINAPI GetTextExtentPoint( HDC, LPCSTR, int, SIZE FAR * );
BOOL WINAPI GetViewportExtEx( HDC, SIZE FAR * );
BOOL WINAPI GetViewportOrgEx( HDC, POINT FAR * );
BOOL WINAPI GetWindowExtEx( HDC, SIZE FAR * );
BOOL WINAPI GetWindowOrgEx( HDC, POINT FAR * );
BOOL WINAPI MoveToEx( HDC, int, int, POINT FAR * );
BOOL WINAPI OffsetViewportOrgEx( HDC, int, int, POINT FAR * );
BOOL WINAPI OffsetWindowOrgEx( HDC, int, int, POINT FAR * );
BOOL WINAPI ScaleViewportExtEx( HDC, int, int, int, int, SIZE FAR * );
BOOL WINAPI ScaleWindowExtEx( HDC, int, int, int, int, SIZE FAR * );
int WINAPI SetAbortProc( HDC, ABORTPROC );
UINT WINAPI SetBoundsRect( HDC, const RECT FAR *, UINT );
BOOL WINAPI SetViewportExtEx( HDC, int, int, SIZE FAR * );
BOOL WINAPI SetViewportOrgEx( HDC, int, int, POINT FAR * );
BOOL WINAPI SetWindowExtEx( HDC, int, int, SIZE FAR * );
BOOL WINAPI SetWindowOrgEx( HDC, int, int, POINT FAR * );
HANDLE WINAPI SpoolFile( LPSTR, LPSTR, LPSTR, LPSTR );
int WINAPI StartDoc( HDC, DOCINFO FAR * );
int WINAPI StartPage( HDC );
BOOL WINAPI GetAspectRatioFilterEx( HDC, SIZE FAR * );
BOOL WINAPI GetBrushOrgEx( HDC, POINT FAR * );
WORD WINAPI GetOutlineTextMetrics( HDC, UINT, OUTLINETEXTMETRIC FAR * );
int WINAPI EnumFontFamilies( HDC, LPCSTR, FONTENUMPROC, LPARAM );
int WINAPI EnumFontFamilies( HDC, LPCSTR, FONTENUMPROC, LPSTR );
BOOL WINAPI CreateScalableFontResource( UINT, LPCSTR, LPCSTR, LPCSTR );
BOOL WINAPI GetCharABCWidths( HDC, UINT, UINT, ABC FAR * );
DWORD WINAPI GetFontData( HDC, DWORD, DWORD, void FAR *, DWORD );
DWORD WINAPI GetGlyphOutline( HDC, UINT, UINT, GLYPHMETRICS FAR *, DWORD, void FAR *, const MAT2 FAR * );
int WINAPI GetKerningPairs( HDC, int, KERNINGPAIR FAR * );
BOOL WINAPI GetRasterizerCaps( RASTERIZER_STATUS FAR *, int );
BOOL WINAPI GetBitmapDimensionEx( HBITMAP, SIZE FAR * );
BOOL WINAPI SetBitmapDimensionEx( HBITMAP, int, int, SIZE FAR * );
HMETAFILE WINAPI SetMetaFileBitsBetter( HGLOBAL );
void WINAPI DrawFocusRect( HDC, const RECT FAR * );
int WINAPI FillRect( HDC, const RECT FAR *, HBRUSH );
int WINAPI FrameRect( HDC, const RECT FAR *, HBRUSH );
DWORD WINAPI GetTabbedTextExtent( HDC, LPCSTR, int, int, int FAR * );
BOOL WINAPI GrayString( HDC, HBRUSH, GRAYSTRINGPROC, LPARAM, int, int, int, int, int );
void WINAPI InvertRect( HDC, const RECT FAR * );
LONG WINAPI TabbedTextOut( HDC, int, int, LPCSTR, int, int, int FAR *, int );
COLORREF WINAPI GetSysColor( int );
void WINAPI SetSysColors( int, const int FAR *, const COLORREF FAR * );
int WINAPI DrawText( HDC, LPCSTR, int, RECT FAR *, UINT );
HBITMAP WINAPI LoadBitmap( HINSTANCE, LPCSTR );
#define HWND_DESKTOP ((HWND)0)
#define CW_USEDEFAULT ((short)0x8000)
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_NOZORDER 0x0004
#define SWP_NOREDRAW 0x0008
#define SWP_NOACTIVATE 0x0010
#define SWP_FRAMECHANGED 0x0020
#define SWP_SHOWWINDOW 0x0040
#define SWP_HIDEWINDOW 0x0080
#define SWP_NOCOPYBITS 0x0100
#define SWP_NOOWNERZORDER 0x0200
#define SWP_NOSENDCHANGING 0x0400
#define SWP_DEFERERASE 0x2000
#define HWND_TOP ((HWND)0)
#define HWND_BOTTOM ((HWND)1)
#define HWND_TOPMOST ((HWND)-1)
#define HWND_NOTOPMOST ((HWND)-2)
#define GW_HWNDFIRST 0
#define GW_HWNDLAST 1
#define GW_HWNDNEXT 2
#define GW_HWNDPREV 3
#define GW_OWNER 4
#define GW_CHILD 5
#define WM_NULL 0x0000
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_MOVE 0x0003
#define WM_SIZE 0x0005
#define WM_ACTIVATE 0x0006
#define WM_SETFOCUS 0x0007
#define WM_KILLFOCUS 0x0008
#define WM_ENABLE 0x000A
#define WM_SETREDRAW 0x000B
#define WM_SETTEXT 0x000C
#define WM_GETTEXT 0x000D
#define WM_GETTEXTLENGTH 0x000E
#define WM_PAINT 0x000F
#define WM_CLOSE 0x0010
#define WM_QUERYENDSESSION 0x0011
#define WM_QUIT 0x0012
#define WM_QUERYOPEN 0x0013
#define WM_ERASEBKGND 0x0014
#define WM_ENDSESSION 0x0016
#define WM_SYSTEMERROR 0x0017
#define WM_DEVMODECHANGE 0x001B
#define WM_ACTIVATEAPP 0x001C
#define WM_TIMECHANGE 0x001E
#define WM_CANCELMODE 0x001F
#define WM_NCCREATE 0x0081
#define WM_NCDESTROY 0x0082
#define WM_NCCALCSIZE 0x0083
#define WM_NCHITTEST 0x0084
#define WM_NCPAINT 0x0085
#define WM_NCACTIVATE 0x0086
#define WM_NCMOUSEMOVE 0x00A0
#define WM_NCLBUTTONDOWN 0x00A1
#define WM_NCLBUTTONUP 0x00A2
#define WM_NCLBUTTONDBLCLK 0x00A3
#define WM_NCRBUTTONDOWN 0x00A4
#define WM_NCRBUTTONUP 0x00A5
#define WM_NCRBUTTONDBLCLK 0x00A6
#define WM_NCMBUTTONDOWN 0x00A7
#define WM_NCMBUTTONUP 0x00A8
#define WM_NCMBUTTONDBLCLK 0x00A9
#define WM_KEYFIRST 0x0100
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_DEADCHAR 0x0103
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_SYSCHAR 0x0106
#define WM_SYSDEADCHAR 0x0107
#define WM_INITDIALOG 0x0110
#define WM_COMMAND 0x0111
#define WM_SYSCOMMAND 0x0112
#define WM_TIMER 0x0113
#define WM_INITMENU 0x0116
#define WM_INITMENUPOPUP 0x0117
#define WM_SYSTIMER 0x0118
#define WM_MOUSEFIRST 0x0200
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_MBUTTONDBLCLK 0x0209
#define WM_MOUSELAST 0x0209
#define WM_PARENTNOTIFY 0x0210
#define WM_DROPFILES 0x0233
#define WM_PENWINFIRST 0x0380
#define WM_PENWINLAST 0x038F
#define WM_COALESCE_FIRST 0x0390
#define WM_COALESCE_LAST 0x039F
#define WM_USER 0x0400
#define SIZE_RESTORED 0
#define SIZE_MINIMIZED 1
#define SIZE_MAXIMIZED 2
#define SIZE_MAXSHOW 3
#define SIZE_MAXHIDE 4
#define HTERROR (-2)
#define HTTRANSPARENT (-1)
#define HTNOWHERE 0
#define HTCLIENT 1
#define HTCAPTION 2
#define HTSYSMENU 3
#define HTSIZE 4
#define HTMENU 5
#define HTHSCROLL 6
#define HTVSCROLL 7
#define HTMINBUTTON 8
#define HTMAXBUTTON 9
#define HTLEFT 10
#define HTRIGHT 11
#define HTTOP 12
#define HTTOPLEFT 13
#define HTTOPRIGHT 14
#define HTBOTTOM 15
#define HTBOTTOMLEFT 16
#define HTBOTTOMRIGHT 17
#define HTBORDER 18
#define WA_INACTIVE 0
#define WA_ACTIVE 1
#define WA_CLICKACTIVE 2
#define KF_EXTENDED 0x0100
#define KF_DLGMODE 0x0800
#define KF_MENUMODE 0x1000
#define KF_ALTDOWN 0x2000
#define KF_REPEAT 0x4000
#define KF_UP 0x8000
#define MA_ACTIVATE 1
#define MA_ACTIVATEANDEAT 2
#define MA_NOACTIVATE 3
#define IDOK 1
#define IDCANCEL 2
#define IDABORT 3
#define IDRETRY 4
#define IDIGNORE 5
#define IDYES 6
#define IDNO 7
#define ODT_MENU 1
#define ODT_LISTBOX 2
#define ODT_COMBOBOX 3
#define ODT_BUTTON 4
#define ODA_DRAWENTIRE 0x0001
#define ODA_SELECT 0x0002
#define ODA_FOCUS 0x0004
#define ODS_SELECTED 0x0001
#define ODS_GRAYED 0x0002
#define ODS_DISABLED 0x0004
#define ODS_CHECKED 0x0008
#define ODS_FOCUS 0x0010
#define WH_KEYBOARD 2
typedef struct tagMSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG;
typedef MSG *PMSG;
typedef MSG NEAR *NPMSG;
typedef MSG FAR *LPMSG;
typedef struct tagWNDCLASS { UINT style; WNDPROC lpfnWndProc; int cbClsExtra; int cbWndExtra; HINSTANCE hInstance; HICON hIcon; HCURSOR hCursor; HBRUSH hbrBackground; LPCSTR lpszMenuName; LPCSTR lpszClassName; } WNDCLASS;
typedef WNDCLASS *PWNDCLASS;
typedef WNDCLASS NEAR *NPWNDCLASS;
typedef WNDCLASS FAR *LPWNDCLASS;
typedef struct tagWINDOWPLACEMENT { UINT length; UINT flags; UINT showCmd; POINT ptMinPosition; POINT ptMaxPosition; RECT rcNormalPosition; } WINDOWPLACEMENT;
typedef WINDOWPLACEMENT *PWINDOWPLACEMENT;
typedef WINDOWPLACEMENT FAR *LPWINDOWPLACEMENT;
typedef struct tagPAINTSTRUCT { HDC hdc; BOOL fErase; RECT rcPaint; BOOL fRestore; BOOL fIncUpdate; BYTE rgbReserved[16]; } PAINTSTRUCT;
typedef PAINTSTRUCT *PPAINTSTRUCT;
typedef PAINTSTRUCT NEAR *NPPAINTSTRUCT;
typedef PAINTSTRUCT FAR *LPPAINTSTRUCT;
typedef struct tagMOUSEHOOKSTRUCT { POINT pt; HWND hwnd; UINT wHitTestCode; DWORD dwExtraInfo; } MOUSEHOOKSTRUCT;
typedef MOUSEHOOKSTRUCT FAR *LPMOUSEHOOKSTRUCT;
typedef struct tagCREATESTRUCT { void FAR *lpCreateParams; HINSTANCE hInstance; HMENU hMenu; HWND hwndParent; int cy; int cx; int y; int x; LONG style; LPCSTR lpszName; LPCSTR lpszClass; DWORD dwExStyle; } CREATESTRUCT;
typedef CREATESTRUCT FAR *LPCREATESTRUCT;
typedef struct tagWINDOWPOS { HWND hwnd; HWND hwndInsertAfter; int x; int y; int cx; int cy; UINT flags; } WINDOWPOS;
typedef WINDOWPOS FAR *LPWINDOWPOS;
typedef struct tagMINMAXINFO { POINT ptReserved; POINT ptMaxSize; POINT ptMaxPosition; POINT ptMinTrackSize; POINT ptMaxTrackSize; } MINMAXINFO;
typedef struct tagNCCALCSIZE_PARAMS { #if (WINVER >= 0x030A) RECT rgrc[3]; WINDOWPOS FAR *lppos; #else RECT rgrc[2]; #endif } NCCALCSIZE_PARAMS;
typedef NCCALCSIZE_PARAMS FAR *LPNCCALCSIZE_PARAMS;
typedef struct { UINT versionNumber; UINT offset; } MENUITEMTEMPLATEHEADER;
typedef struct { UINT mtOption; UINT mtID; char mtString[1]; } MENUITEMTEMPLATE;
typedef struct tagCLIENTCREATESTRUCT { HMENU hWindowMenu; UINT idFirstChild; } CLIENTCREATESTRUCT;
typedef CLIENTCREATESTRUCT FAR *LPCLIENTCREATESTRUCT;
typedef struct tagMDICREATESTRUCT { LPCSTR szClass; LPCSTR szTitle; HINSTANCE hOwner; int x; int y; int cx; int cy; DWORD style; LPARAM lParam; } MDICREATESTRUCT;
typedef MDICREATESTRUCT FAR *LPMDICREATESTRUCT;
typedef struct tagDRAWITEMSTRUCT { UINT CtlType; UINT CtlID; UINT itemID; UINT itemAction; UINT itemState; HWND hwndItem; HDC hDC; RECT rcItem; DWORD itemData; } DRAWITEMSTRUCT;
typedef DRAWITEMSTRUCT NEAR *PDRAWITEMSTRUCT;
typedef DRAWITEMSTRUCT FAR *LPDRAWITEMSTRUCT;
typedef struct tagMEASUREITEMSTRUCT { UINT CtlType; UINT CtlID; UINT itemID; UINT itemWidth; UINT itemHeight; DWORD itemData; } MEASUREITEMSTRUCT;
typedef MEASUREITEMSTRUCT NEAR *PMEASUREITEMSTRUCT;
typedef MEASUREITEMSTRUCT FAR *LPMEASUREITEMSTRUCT;
typedef struct tagDELETEITEMSTRUCT { UINT CtlType; UINT CtlID; UINT itemID; HWND hwndItem; DWORD itemData; } DELETEITEMSTRUCT;
typedef DELETEITEMSTRUCT NEAR *PDELETEITEMSTRUCT;
typedef DELETEITEMSTRUCT FAR *LPDELETEITEMSTRUCT;
typedef struct tagCOMPAREITEMSTRUCT { UINT CtlType; UINT CtlID; HWND hwndItem; UINT itemID1; DWORD itemData1; UINT itemID2; DWORD itemData2; } COMPAREITEMSTRUCT;
typedef COMPAREITEMSTRUCT NEAR *PCOMPAREITEMSTRUCT;
typedef COMPAREITEMSTRUCT FAR *LPCOMPAREITEMSTRUCT;
typedef struct tagCBT_CREATEWND { CREATESTRUCT FAR *lpcs; HWND hwndInsertAfter; } CBT_CREATEWND;
typedef CBT_CREATEWND FAR *LPCBT_CREATEWND;
typedef struct tagCBTACTIVATESTRUCT { BOOL fMouse; HWND hWndActive; } CBTACTIVATESTRUCT;
typedef struct tagHARDWAREHOOKSTRUCT { HWND hWnd; UINT wMessage; WPARAM wParam; LPARAM lParam; } HARDWAREHOOKSTRUCT;
typedef struct tagEVENTMSG { UINT message; UINT paramL; UINT paramH; DWORD time; } EVENTMSG;
typedef EVENTMSG *PEVENTMSG;
typedef EVENTMSG NEAR *NPEVENTMSG;
typedef EVENTMSG FAR *LPEVENTMSG;
typedef struct tagDEBUGHOOKINFO { HMODULE hModuleHook; LPARAM reserved; LPARAM lParam; WPARAM wParam; int code; } DEBUGHOOKINFO;
typedef DEBUGHOOKINFO FAR *LPDEBUGHOOKINFO;
typedef struct tagMULTIKEYHELP { UINT mkSize; BYTE mkKeylist; BYTE szKeyphrase[1]; } MULTIKEYHELP;
typedef struct { int wStructSize; int x; int y; int dx; int dy; int wMax; char rgchMember[2]; } HELPWININFO;
typedef HELPWININFO NEAR *PHELPWININFO;
typedef HELPWININFO FAR *LPHELPWININFO;
typedef struct tagDCB { BYTE Id; UINT BaudRate; BYTE ByteSize; BYTE Parity; BYTE StopBits; UINT RlsTimeout; UINT CtsTimeout; UINT DsrTimeout; UINT fBinary : 1; UINT fRtsDisable : 1; UINT fParity : 1; UINT fOutxCtsFlow : 1; UINT fOutxDsrFlow : 1; UINT fDummy : 2; UINT fDtrDisable : 1; UINT fOutX : 1; UINT fInX : 1; UINT fPeChar : 1; UINT fNull : 1; UINT fChEvt : 1; UINT fDtrflow : 1; UINT fRtsflow : 1; UINT fDummy2 : 1; char XonChar; char XoffChar; UINT XonLim; UINT XoffLim; char PeChar; char EofChar; char EvtChar; UINT TxDelay; } DCB;
typedef DCB FAR *LPDCB;
typedef struct tagCOMSTAT { #if defined( STRICT ) || (WINVER >= 0x030A) BYTE status; #else BYTE fCtsHold : 1; BYTE fDsrHold : 1; BYTE fRlsdHold : 1; BYTE fXoffHold : 1; BYTE fXoffSent : 1; BYTE fEof : 1; BYTE fTxim : 1; #endif UINT cbInQue; UINT cbOutQue; } COMSTAT;
typedef struct tagDRVCONFIGINFO { DWORD dwDCISize; LPCSTR lpszDCISectionName; LPCSTR lpszDCIAliasName; } DRVCONFIGINFO;
typedef DRVCONFIGINFO NEAR *PDRVCONFIGINFO;
typedef DRVCONFIGINFO FAR *LPDRVCONFIGINFO;
typedef struct tagDRIVERINFOSTRUCT { UINT length; HDRVR hDriver; HINSTANCE hModule; char szAliasName[128]; } DRIVERINFOSTRUCT;
typedef DRIVERINFOSTRUCT FAR *LPDRIVERINFOSTRUCT;
void WINAPI AdjustWindowRect( RECT FAR *, DWORD, BOOL );
void WINAPI AdjustWindowRectEx( RECT FAR *, DWORD, BOOL, DWORD );
BOOL WINAPI AnyPopup( void );
HDC WINAPI BeginPaint( HWND, PAINTSTRUCT FAR * );
BOOL WINAPI BringWindowToTop( HWND );
HWND WINAPI ChildWindowFromPoint( HWND, POINT );
void WINAPI ClientToScreen( HWND, POINT FAR * );
void WINAPI ClipCursor( const RECT FAR * );
void WINAPI CloseWindow( HWND );
void WINAPI CopyRect( RECT FAR *, const RECT FAR * );
void WINAPI CreateCaret( HWND, HBITMAP, int, int );
HCURSOR WINAPI CreateCursor( HINSTANCE, int, int, int, int, const void FAR *, const void FAR * );
HICON WINAPI CreateIcon( HINSTANCE, int, int, BYTE, BYTE, const void FAR *, const void FAR * );
HWND WINAPI CreateWindow( LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, void FAR * );
HWND WINAPI CreateWindowEx( DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, void FAR * );
LRESULT WINAPI DefWindowProc( HWND, UINT, WPARAM, LPARAM );
void WINAPI DestroyCaret( void );
BOOL WINAPI DestroyCursor( HCURSOR );
BOOL WINAPI DestroyIcon( HICON );
BOOL WINAPI DestroyWindow( HWND );
BOOL WINAPI DrawIcon( HDC, int, int, HICON );
BOOL WINAPI EnableWindow( HWND, BOOL );
void WINAPI EndPaint( HWND, const PAINTSTRUCT FAR * );
BOOL WINAPI EnumChildWindows( HWND, WNDENUMPROC, LPARAM );
int WINAPI EnumProps( HWND, PROPENUMPROC );
BOOL WINAPI EnumTaskWindows( HTASK, WNDENUMPROC, LPARAM );
BOOL WINAPI EnumWindows( WNDENUMPROC, LPARAM );
BOOL WINAPI EqualRect( const RECT FAR *, const RECT FAR * );
int WINAPI ExcludeUpdateRgn( HDC, HWND );
HWND WINAPI FindWindow( LPCSTR, LPCSTR );
BOOL WINAPI FlashWindow( HWND, BOOL );
HWND WINAPI GetActiveWindow( void );
int WINAPI GetAsyncKeyState( int );
HWND WINAPI GetCapture( void );
UINT WINAPI GetCaretBlinkTime( void );
void WINAPI GetCaretPos( POINT FAR * );
BOOL WINAPI GetClassInfo( HINSTANCE, LPCSTR, WNDCLASS FAR * );
int WINAPI GetClassName( HWND, LPSTR, int );
void WINAPI GetClientRect( HWND, RECT FAR * );
void WINAPI GetCursorPos( POINT FAR * );
HDC WINAPI GetDC( HWND );
HWND WINAPI GetDesktopWindow( void );
UINT WINAPI GetDoubleClickTime( void );
HWND WINAPI GetFocus( void );
int WINAPI GetKeyState( int );
void WINAPI GetKeyboardState( BYTE FAR * );
HWND WINAPI GetLastActivePopup( HWND );
HWND WINAPI GetNextWindow( HWND, UINT );
HWND WINAPI GetParent( HWND );
HANDLE WINAPI GetProp( HWND, LPCSTR );
HWND WINAPI GetSysModalWindow( void );
HWND WINAPI GetTopWindow( HWND );
BOOL WINAPI GetUpdateRect( HWND, RECT FAR *, BOOL );
int WINAPI GetUpdateRgn( HWND, HRGN, BOOL );
HWND WINAPI GetWindow( HWND, UINT );
HDC WINAPI GetWindowDC( HWND );
LONG WINAPI GetWindowLong( HWND, int );
void WINAPI GetWindowRect( HWND, RECT FAR * );
HTASK WINAPI GetWindowTask( HWND );
int WINAPI GetWindowText( HWND, LPSTR, int );
int WINAPI GetWindowTextLength( HWND );
WORD WINAPI GetWindowWord( HWND, int );
void WINAPI HideCaret( HWND );
void WINAPI InflateRect( RECT FAR *, int, int );
BOOL WINAPI IntersectRect( RECT FAR *, const RECT FAR *, const RECT FAR * );
void WINAPI InvalidateRect( HWND, const RECT FAR *, BOOL );
void WINAPI InvalidateRgn( HWND, HRGN, BOOL );
BOOL WINAPI IsChild( HWND, HWND );
BOOL WINAPI IsIconic( HWND );
BOOL WINAPI IsRectEmpty( const RECT FAR * );
BOOL WINAPI IsWindow( HWND );
BOOL WINAPI IsWindowEnabled( HWND );
BOOL WINAPI IsWindowVisible( HWND );
BOOL WINAPI IsZoomed( HWND );
BOOL WINAPI KillTimer( HWND, UINT );
HACCEL WINAPI LoadAccelerators( HINSTANCE, LPCSTR );
HCURSOR WINAPI LoadCursor( HINSTANCE, LPCSTR );
HICON WINAPI LoadIcon( HINSTANCE, LPCSTR );
BOOL WINAPI MoveWindow( HWND, int, int, int, int, BOOL );
void WINAPI OffsetRect( RECT FAR *, int, int );
BOOL WINAPI OpenIcon( HWND );
BOOL WINAPI PostMessage( HWND, UINT, WPARAM, LPARAM );
void WINAPI PostQuitMessage( int );
BOOL WINAPI PtInRect( const RECT FAR *, POINT );
ATOM WINAPI RegisterClass( const WNDCLASS FAR * );
UINT WINAPI RegisterWindowMessage( LPCSTR );
void WINAPI ReleaseCapture( void );
int WINAPI ReleaseDC( HWND, HDC );
HANDLE WINAPI RemoveProp( HWND, LPCSTR );
void WINAPI ScreenToClient( HWND, POINT FAR * );
BOOL WINAPI ScrollDC( HDC, int, int, const RECT FAR *, const RECT FAR *, HRGN, RECT FAR * );
void WINAPI ScrollWindow( HWND, int, int, const RECT FAR *, const RECT FAR * );
LRESULT WINAPI SendMessage( HWND, UINT, WPARAM, LPARAM );
HWND WINAPI SetActiveWindow( HWND );
HWND WINAPI SetCapture( HWND );
void WINAPI SetCaretBlinkTime( UINT );
void WINAPI SetCaretPos( int, int );
HCURSOR WINAPI SetCursor( HCURSOR );
void WINAPI SetCursorPos( int, int );
void WINAPI SetDoubleClickTime( UINT );
HWND WINAPI SetFocus( HWND );
void WINAPI SetKeyboardState( BYTE FAR * );
HWND WINAPI SetParent( HWND, HWND );
BOOL WINAPI SetProp( HWND, LPCSTR, HANDLE );
void WINAPI SetRect( RECT FAR *, int, int, int, int );
void WINAPI SetRectEmpty( RECT FAR * );
HWND WINAPI SetSysModalWindow( HWND );
UINT WINAPI SetTimer( HWND, UINT, UINT, TIMERPROC );
LONG WINAPI SetWindowLong( HWND, int, LONG );
BOOL WINAPI SetWindowPos( HWND, HWND, int, int, int, int, UINT );
void WINAPI SetWindowText( HWND, LPCSTR );
WORD WINAPI SetWindowWord( HWND, int, WORD );
void WINAPI ShowCaret( HWND );
int WINAPI ShowCursor( BOOL );
void WINAPI ShowOwnedPopups( HWND, BOOL );
BOOL WINAPI ShowWindow( HWND, int );
BOOL WINAPI SubtractRect( RECT FAR *, const RECT FAR *, const RECT FAR * );
BOOL WINAPI SwapMouseButton( BOOL );
BOOL WINAPI UnionRect( RECT FAR *, const RECT FAR *, const RECT FAR * );
BOOL WINAPI UnregisterClass( LPCSTR, HINSTANCE );
void WINAPI UpdateWindow( HWND );
void WINAPI ValidateRect( HWND, const RECT FAR * );
void WINAPI ValidateRgn( HWND, HRGN );
HWND WINAPI WindowFromPoint( POINT );
int FAR CDECL wsprintf( LPSTR, LPCSTR, ... );
int WINAPI wvsprintf( LPSTR, LPCSTR, const void FAR * );
LRESULT WINAPI CallWindowProc( WNDPROC, HWND, UINT, WPARAM, LPARAM );
LRESULT WINAPI CallWindowProc( FARPROC, HWND, UINT, WPARAM, LPARAM );
int WINAPI GetSystemMetrics( int );
BOOL WINAPI CallMsgFilter( MSG FAR *, int );
LONG WINAPI DispatchMessage( const MSG FAR * );
BOOL WINAPI GetInputState( void );
BOOL WINAPI GetMessage( MSG FAR *, HWND, UINT, UINT );
DWORD WINAPI GetMessagePos( void );
LONG WINAPI GetMessageTime( void );
BOOL WINAPI InSendMessage( void );
BOOL WINAPI PeekMessage( MSG FAR *, HWND, UINT, UINT, UINT );
BOOL WINAPI PostAppMessage( HTASK, UINT, WPARAM, LPARAM );
void WINAPI ReplyMessage( LRESULT );
BOOL WINAPI TranslateMessage( const MSG FAR * );
BOOL WINAPI SetMessageQueue( int );
int WINAPI TranslateAccelerator( HWND, HACCEL, MSG FAR * );
void WINAPI WaitMessage( void );
LONG WINAPI GetClassLong( HWND, int );
WORD WINAPI GetClassWord( HWND, int );
LONG WINAPI SetClassLong( HWND, int, LONG );
WORD WINAPI SetClassWord( HWND, int, WORD );
HDWP WINAPI BeginDeferWindowPos( int );
HDWP WINAPI DeferWindowPos( HDWP, HWND, HWND, int, int, int, int, UINT );
BOOL WINAPI EndDeferWindowPos( HDWP );
BOOL WINAPI AppendMenu( HMENU, UINT, UINT, LPCSTR );
BOOL WINAPI ChangeMenu( HMENU, UINT, LPCSTR, UINT, UINT );
BOOL WINAPI CheckMenuItem( HMENU, UINT, UINT );
HMENU WINAPI CreateMenu( void );
HMENU WINAPI CreatePopupMenu( void );
BOOL WINAPI DeleteMenu( HMENU, UINT, UINT );
BOOL WINAPI DestroyMenu( HMENU );
void WINAPI DrawMenuBar( HWND );
BOOL WINAPI EnableMenuItem( HMENU, UINT, UINT );
HMENU WINAPI GetMenu( HWND );
DWORD WINAPI GetMenuCheckMarkDimensions( void );
int WINAPI GetMenuItemCount( HMENU );
UINT WINAPI GetMenuItemID( HMENU, int );
UINT WINAPI GetMenuState( HMENU, UINT, UINT );
int WINAPI GetMenuString( HMENU, UINT, LPSTR, int, UINT );
HMENU WINAPI GetSubMenu( HMENU, int );
HMENU WINAPI GetSystemMenu( HWND, BOOL );
BOOL WINAPI HiliteMenuItem( HWND, HMENU, UINT, UINT );
BOOL WINAPI InsertMenu( HMENU, UINT, UINT, UINT, LPCSTR );
HMENU WINAPI LoadMenu( HINSTANCE, LPCSTR );
HMENU WINAPI LoadMenuIndirect( const void FAR * );
BOOL WINAPI ModifyMenu( HMENU, UINT, UINT, UINT, LPCSTR );
BOOL WINAPI RemoveMenu( HMENU, UINT, UINT );
BOOL WINAPI SetMenu( HWND, HMENU );
BOOL WINAPI SetMenuItemBitmaps( HMENU, UINT, UINT, HBITMAP, HBITMAP );
BOOL WINAPI TrackPopupMenu( HMENU, UINT, int, int, int, HWND, const RECT FAR * );
BOOL WINAPI EnableScrollBar( HWND, int, UINT );
int WINAPI GetScrollPos( HWND, int );
void WINAPI GetScrollRange( HWND, int, int FAR *, int FAR * );
int WINAPI SetScrollPos( HWND, int, int, BOOL );
void WINAPI SetScrollRange( HWND, int, int, int, BOOL );
void WINAPI ShowScrollBar( HWND, int, BOOL );
BOOL WINAPI ChangeClipboardChain( HWND, HWND );
BOOL WINAPI CloseClipboard( void );
int WINAPI CountClipboardFormats( void );
BOOL WINAPI EmptyClipboard( void );
UINT WINAPI EnumClipboardFormats( UINT );
HANDLE WINAPI GetClipboardData( UINT );
int WINAPI GetClipboardFormatName( UINT, LPSTR, int );
HWND WINAPI GetClipboardOwner( void );
HWND WINAPI GetClipboardViewer( void );
int WINAPI GetPriorityClipboardFormat( UINT FAR *, int );
BOOL WINAPI IsClipboardFormatAvailable( UINT );
BOOL WINAPI OpenClipboard( HWND );
UINT WINAPI RegisterClipboardFormat( LPCSTR );
HANDLE WINAPI SetClipboardData( UINT, HANDLE );
HWND WINAPI SetClipboardViewer( HWND );
void WINAPI MessageBeep( UINT );
int WINAPI MessageBox( HWND, LPCSTR, LPCSTR, UINT );
UINT WINAPI ArrangeIconicWindows( HWND );
LRESULT WINAPI DefFrameProc( HWND, HWND, UINT, WPARAM, LPARAM );
LRESULT WINAPI DefMDIChildProc( HWND, UINT, WPARAM, LPARAM );
BOOL WINAPI TranslateMDISysAccel( HWND, MSG FAR * );
void WINAPI CheckDlgButton( HWND, int, UINT );
void WINAPI CheckRadioButton( HWND, int, int, int );
HWND WINAPI CreateDialog( HINSTANCE, LPCSTR, HWND, DLGPROC );
HWND WINAPI CreateDialogIndirect( HINSTANCE, const void FAR *, HWND, DLGPROC );
HWND WINAPI CreateDialogIndirectParam( HINSTANCE, const void FAR *, HWND, DLGPROC, LPARAM );
HWND WINAPI CreateDialogParam( HINSTANCE, LPCSTR, HWND, DLGPROC, LPARAM );
LRESULT WINAPI DefDlgProc( HWND, UINT, WPARAM, LPARAM );
int WINAPI DialogBox( HINSTANCE, LPCSTR, HWND, DLGPROC );
int WINAPI DialogBoxIndirect( HINSTANCE, HGLOBAL, HWND, DLGPROC );
int WINAPI DialogBoxIndirectParam( HINSTANCE, HGLOBAL, HWND, DLGPROC, LPARAM );
int WINAPI DialogBoxParam( HINSTANCE, LPCSTR, HWND, DLGPROC, LPARAM );
int WINAPI DlgDirList( HWND, LPSTR, int, int, UINT );
int WINAPI DlgDirListComboBox( HWND, LPSTR, int, int, UINT );
BOOL WINAPI DlgDirSelect( HWND, LPSTR, int );
BOOL WINAPI DlgDirSelectComboBox( HWND, LPSTR, int );
void WINAPI EndDialog( HWND, int );
DWORD WINAPI GetDialogBaseUnits( void );
int WINAPI GetDlgCtrlID( HWND );
HWND WINAPI GetDlgItem( HWND, int );
UINT WINAPI GetDlgItemInt( HWND, int, BOOL FAR *, BOOL );
int WINAPI GetDlgItemText( HWND, int, LPSTR, int );
HWND WINAPI GetNextDlgGroupItem( HWND, HWND, BOOL );
HWND WINAPI GetNextDlgTabItem( HWND, HWND, BOOL );
UINT WINAPI IsDlgButtonChecked( HWND, int );
void WINAPI MapDialogRect( HWND, RECT FAR * );
LRESULT WINAPI SendDlgItemMessage( HWND, int, UINT, WPARAM, LPARAM );
void WINAPI SetDlgItemInt( HWND, int, UINT, BOOL );
void WINAPI SetDlgItemText( HWND, int, LPCSTR );
BOOL WINAPI IsDialogMessage( HWND, MSG FAR * );
BOOL WINAPI EnableHardwareInput( BOOL );
BOOL WINAPI UnhookWindowsHook( int, HOOKPROC );
LRESULT WINAPI DefHookProc( int, WPARAM, LPARAM, HHOOK FAR * );
HHOOK WINAPI SetWindowsHook( int, HOOKPROC );
LRESULT WINAPI DefHookProc( int, WPARAM, LPARAM, HOOKPROC FAR * );
HOOKPROC WINAPI SetWindowsHook( int, HOOKPROC );
BOOL WINAPI WinHelp( HWND, LPCSTR, UINT, DWORD );
int WINAPI BuildCommDCB( LPCSTR, DCB FAR * );
int WINAPI ClearCommBreak( int );
int WINAPI CloseComm( int );
LONG WINAPI EscapeCommFunction( int, int );
int WINAPI FlushComm( int, int );
int WINAPI GetCommError( int, COMSTAT FAR * );
UINT WINAPI GetCommEventMask( int, int );
int WINAPI GetCommState( int, DCB FAR * );
int WINAPI OpenComm( LPCSTR, UINT, UINT );
int WINAPI ReadComm( int, void FAR *, int );
int WINAPI SetCommBreak( int );
UINT FAR * WINAPI SetCommEventMask( int, UINT );
int WINAPI SetCommState( const DCB FAR * );
int WINAPI TransmitCommChar( int, char );
int WINAPI UngetCommChar( int, char );
int WINAPI WriteComm( int, const void FAR *, int );
HCURSOR WINAPI CopyCursor( HINSTANCE, HCURSOR );
HICON WINAPI CopyIcon( HINSTANCE, HICON );
void WINAPI GetClipCursor( RECT FAR * );
HCURSOR WINAPI GetCursor( void );
HDC WINAPI GetDCEx( register HWND, HRGN, DWORD );
LONG WINAPI GetSystemDebugState( void );
BOOL WINAPI GetWindowPlacement( HWND, WINDOWPLACEMENT FAR * );
BOOL WINAPI LockInput( HANDLE, HWND, BOOL );
BOOL WINAPI LockWindowUpdate( HWND );
void WINAPI MapWindowPoints( HWND, HWND, POINT FAR *, UINT );
BOOL WINAPI RedrawWindow( HWND, const RECT FAR *, HRGN, UINT );
int WINAPI ScrollWindowEx( HWND, int, int, const RECT FAR *, const RECT FAR *, HRGN, RECT FAR *, UINT );
BOOL WINAPI SetWindowPlacement( HWND, const WINDOWPLACEMENT FAR * );
BOOL WINAPI SystemParametersInfo( UINT, UINT, VOID FAR *, UINT );
LPARAM WINAPI GetMessageExtraInfo( void );
DWORD WINAPI GetQueueStatus( UINT );
BOOL WINAPI QuerySendMessage( HANDLE, HANDLE, HANDLE, LPMSG );
BOOL WINAPI IsMenu( HMENU );
HWND WINAPI GetOpenClipboardWindow( void );
BOOL WINAPI DlgDirSelectEx( HWND, LPSTR, int, int );
BOOL WINAPI DlgDirSelectComboBoxEx( HWND, LPSTR, int, int );
LRESULT WINAPI CallNextHookEx( HHOOK, int, WPARAM, LPARAM );
HHOOK WINAPI SetWindowsHookEx( int, HOOKPROC, HINSTANCE, HTASK );
BOOL WINAPI UnhookWindowsHookEx( HHOOK );
BOOL WINAPI EnableCommNotification( int, HWND, int, int );
LRESULT WINAPI CloseDriver( HDRVR, LPARAM, LPARAM );
LRESULT WINAPI DefDriverProc( DWORD, HDRVR, UINT, LPARAM, LPARAM );
BOOL WINAPI GetDriverInfo( HDRVR, DRIVERINFOSTRUCT FAR * );
HINSTANCE WINAPI GetDriverModuleHandle( HDRVR );
HDRVR WINAPI GetNextDriver( HDRVR, DWORD );
HDRVR WINAPI OpenDriver( LPCSTR, LPCSTR, LPARAM );
LRESULT WINAPI SendDriverMessage( HDRVR, UINT, LPARAM, LPARAM );
void WINAPI CloseSound( void );
int WINAPI CountVoiceNotes( int );
int FAR * WINAPI GetThresholdEvent( void );
int WINAPI GetThresholdStatus( void );
int WINAPI OpenSound( void );
int WINAPI StartSound( void );
int WINAPI StopSound( void );
int WINAPI SetSoundNoise( int, int );
int WINAPI SetVoiceAccent( int, int, int, int, int );
int WINAPI SetVoiceEnvelope( int, int, int );
int WINAPI SetVoiceNote( int, int, int, int );
int WINAPI SetVoiceQueueSize( int, int );
int WINAPI SetVoiceSound( int, DWORD, int );
int WINAPI SetVoiceThreshold( int, int );
int WINAPI SyncAllVoices( void );
int WINAPI WaitSoundState( int );
#pragma pack( __pop )
