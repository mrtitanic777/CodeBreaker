/* dvobj.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef IAdviseSink FAR *LPADVISESINK;
typedef IMoniker FAR *LPMONIKER;
typedef CLIPFORMAT FAR *LPCLIPFORMAT;
#define UPDFCACHE_NODATACACHE 0x00000001L
#define UPDFCACHE_ONSAVECACHE 0x00000002L
#define UPDFCACHE_ONSTOPCACHE 0x00000004L
#define UPDFCACHE_NORMALCACHE 0x00000008L
#define UPDFCACHE_IFBLANK 0x00000010L
#define UPDFCACHE_ONLYIFBLANK 0x80000000L
#define UPDFCACHE_IFBLANKORONSAVECACHE (UPDFCACHE_IFBLANK | UPDFCACHE_ONSAVECACHE)
typedef struct FARSTRUCT tagDVTARGETDEVICE { DWORD tdSize; WORD tdDriverNameOffset; WORD tdDeviceNameOffset; WORD tdPortNameOffset; WORD tdExtDevmodeOffset; BYTE tdData[1]; } DVTARGETDEVICE;
typedef struct FARSTRUCT tagFORMATETC { CLIPFORMAT cfFormat; DVTARGETDEVICE FAR *ptd; DWORD dwAspect; LONG lindex; DWORD tymed; } FORMATETC;
typedef FORMATETC *LPFORMATETC;
typedef struct FARSTRUCT tagSTGMEDIUM { DWORD tymed; union { HANDLE hGlobal; LPSTR lpszFileName; IStream FAR *pstm; IStorage FAR *pstg; #ifdef NONAMELESSUNION } u; #else };
typedef STGMEDIUM FAR *LPSTGMEDIUM;
typedef struct FARSTRUCT tagSTATDATA { FORMATETC formatetc; DWORD advf; IAdviseSink FAR *pAdvSink; DWORD dwConnection; } STATDATA;
typedef STATDATA FAR *LPSTATDATA;
typedef IEnumFORMATETC FAR *LPENUMFORMATETC;
typedef IEnumSTATDATA FAR *LPENUMSTATDATA;
typedef IDataObject FAR *LPDATAOBJECT;
typedef IViewObject FAR *LPVIEWOBJECT;
typedef IViewObject2 FAR *LPVIEWOBJECT2;
typedef IAdviseSink FAR *LPADVISESINK;
typedef IAdviseSink2 FAR *LPADVISESINK2;
typedef IDataAdviseHolder FAR *LPDATAADVISEHOLDER;
typedef IOleCache FAR *LPOLECACHE;
typedef IOleCache2 FAR *LPOLECACHE2;
typedef IOleCacheControl FAR *LPOLECACHECONTROL;
STDAPI CreateDataAdviseHolder( LPDATAADVISEHOLDER FAR * );
STDAPI CreateDataCache( LPUNKNOWN, REFCLSID, REFIID, LPVOID FAR * );
