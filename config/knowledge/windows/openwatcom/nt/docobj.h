/* docobj.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define PAGESET_TOLASTPAGE 0xFFFF
typedef struct tagPAGERANGE { LONG nFromPage; LONG nToPage; } PAGERANGE;
typedef struct tagPAGESET { ULONG cbStruct; BOOL fOddPages; BOOL fEvenPages; ULONG cPageRange; PAGERANGE rgPages[1]; } PAGESET;
typedef struct _tagOLECMD { ULONG cmdID; DWORD cmdf; } OLECMD;
typedef struct _tagOLECMDTEXT { DWORD cmdtextf; ULONG cwActual; ULONG cwBuf; wchar_t rgwz[1]; } OLECMDTEXT;
typedef IOleDocument *LPOLEDOCUMENT;
typedef IOleDocumentSite *LPOLEDOCUMENTSITE;
typedef IOleDocumentView *LPOLEDOCUMENTVIEW;
typedef IEnumOleDocumentViews *LPENUMOLEDOCUMENTVIEWS;
typedef IContinueCallback *LPCONTINUECALLBACK;
typedef IPrint *LPPRINT;
typedef IOleCommandTarget *LPOLECOMMANDTARGET;
