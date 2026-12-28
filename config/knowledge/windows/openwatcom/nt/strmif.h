/* strmif.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define CDEF_CLASS_DEFAULT 0x00000001L
#define CDEF_BYPASS_CLASS_MANAGER 0x00000002L
#define CDEF_MERIT_ABOVE_DO_NOT_USE 0x00000008L
#define CDEF_DEVMON_CMGR_DEVICE 0x00000010L
#define CDEF_DEVMON_DMO 0x00000020L
#define CDEF_DEVMON_PNP_DEVICE 0x00000040L
#define CDEF_DEVMON_FILTER 0x00000080L
#define CDEF_DEVMON_SELECTIVE_MASK 0x000000F0L
#define CHARS_IN_GUID 39
#define MAX_PIN_NAME 128
#define MAX_FILTER_NAME 128
#define AM_GBF_PREVFRAMESKIPPED 1L
#define AM_GBF_NOTASYNCPOINT 2L
#define AM_GBF_NOWAIT 4L
#define AM_GBF_NODDSURFACELOCK 8L
#define KSPROPERTY_SUPPORT_GET 1
#define KSPROPERTY_SUPPORT_SET 2
#define MPEG2_PROGRAM_STREAM_MAP 0x00000000L
#define MPEG2_PROGRAM_ELEMENTARY_STREAM 0x00000001L
#define MPEG2_PROGRAM_DIRECTORY_PES_PACKET 0x00000002L
#define MPEG2_PROGRAM_PACK_HEADER 0x00000003L
#define MPEG2_PROGRAM_PES_STREAM 0x00000004L
#define MPEG2_PROGRAM_SYSTEM_HEADER 0x00000005L
#define SUBSTREAM_FILTER_VAL_NONE 0x10000000L
#define AM_GETDECODERCAP_QUERY_VMR_SUPPORT 0x00000001L
#define AM_QUERY_DECODER_VMR_SUPPORT 0x00000001L
#define AM_QUERY_DECODER_DXVA_1_SUPPORT 0x00000002L
#define AM_QUERY_DECODER_DVD_SUPPORT 0x00000003L
#define AM_QUERY_DECODER_ATSC_SD_SUPPORT 0x00000004L
#define AM_QUERY_DECODER_ATSC_HD_SUPPORT 0x00000005L
#define AM_GETDECODERCAP_QUERY_VMR9_SUPPORT 0x00000006L
#define AM_GETDECODERCAP_QUERY_EVR_SUPPORT 0x00000007L
#define VMR_NOTSUPPORTED 0x00000000L
#define VMR_SUPPORTED 0x00000001L
#define DECODER_CAP_NOTSUPPORTED 0x00000000L
#define DECODER_CAP_SUPPORTED 0x00000001L
#define DVD_TITLE_MENU 0x0000
#define DVD_STREAM_DATA_CURRENT 0x0800
#define DVD_STREAM_DATA_VMGM 0x0400
#define DVD_STREAM_DATA_VTSM 0x0401
#define DVD_DEFAULT_AUDIO_STREAM 0x000F
#define DVD_AUDIO_CAPS_AC3 0x00000001L
#define DVD_AUDIO_CAPS_MPEG2 0x00000002L
#define DVD_AUDIO_CAPS_LPCM 0x00000004L
#define DVD_AUDIO_CAPS_DTS 0x00000008L
#define DVD_AUDIO_CAPS_SDDS 0x00000010L
#define VMRDEVICENAMELEN 32
#define VMRDEVICEDESCRIPTIONLEN 256
#define VMRBITMAP_DISABLE 0x00000001L
#define VMRBITMAP_HDC 0x00000002L
#define VMRBITMAP_ENTIREDDS 0x00000004L
#define VMRBITMAP_SRCCOLORKEY 0x00000008L
#define VMRBITMAP_SRCRECT 0x00000010L
typedef struct _AMMediaType { GUID majortype; GUID subtype; BOOL bFixedSizeSamples; BOOL bTemporalCompression; ULONG lSampleSize; GUID formattype; IUnknown *pUnk; ULONG cbFormat; BYTE *pbFormat; } AM_MEDIA_TYPE;
typedef struct _AllocatorProperties { long cBuffers; long cbBuffer; long cbAlign; long cbPrefix; } ALLOCATOR_PROPERTIES;
typedef struct _PinInfo { IBaseFilter *pFilter; PIN_DIRECTION dir; WCHAR achName[MAX_PIN_NAME]; } PIN_INFO;
typedef struct _FilterInfo { WCHAR achName[MAX_FILTER_NAME]; IFilterGraph *pGraph; } FILTER_INFO;
typedef struct tagAM_SAMPLE2_PROPERTIES { DWORD cbData; DWORD dwTypeSpecificFlags; DWORD dwSampleFlags; LONG lActual; REFERENCE_TIME tStart; REFERENCE_TIME tStop; DWORD dwStreamId; AM_MEDIA_TYPE *pMediaType; BYTE *pbBuffer; LONG cbBuffer; } AM_SAMPLE2_PROPERTIES;
typedef struct REGFILTER { CLSID Clsid; LPWSTR Name; } REGFILTER;
typedef struct REGPINTYPES { const CLSID *clsMajorType; const CLSID *clsMinorType; } REGPINTYPES;
typedef struct REGFILTERPINS { LPWSTR strName; BOOL bRendered; BOOL bOutput; BOOL bZero; BOOL bMany; const CLSID *clsConnectsToFilter; const WCHAR *strConnectsToPin; UINT nMediaTypes; const REGPINTYPES *lpMediaType; } REGFILTERPINS;
typedef struct REGPINMEDIUM { CLSID clsMedium; DWORD dw1; DWORD dw2; } REGPINMEDIUM;
typedef struct REGFILTERPINS2 { DWORD dwFlags; UINT cInstances; UINT nMediaTypes; const REGPINTYPES *lpMediaType; UINT nMediums; const REGPINMEDIUM *lpMedium; const CLSID *clsPinCategory; } REGFILTERPINS2;
typedef struct REGFILTER2 { DWORD dwVersion; DWORD dwMerit; union { struct { ULONG cPins; const REGFILTERPINS *rgPins; }; struct { ULONG cPins2; const REGFILTERPINS2 *rgPins2; }; }; } REGFILTER2;
typedef struct tagQuality { QualityMessageType Type; long Proportion; REFERENCE_TIME Late; REFERENCE_TIME TimeStamp; } Quality;
typedef struct tagCOLORKEY { DWORD KeyType; DWORD PaletteIndex; COLORREF LowColorValue; COLORREF HighColorValue; } COLORKEY;
#define ADVISE_ALL (ADVISE_CLIPPING | ADVISE_PALETTE | ADVISE_COLORREY | ADVISE_POSITION)
#define ADVISE_ALL2 (ADVISE_ALL | ADVISE_DISPLAY_CHANGE)
typedef struct AM_STREAM_INFO { REFERENCE_TIME tStart; REFERENCE_TIME tStop; DWORD dwStartCookie; DWORD dwStopCookie; DWORD dwFlags; } AM_STREAM_INFO;
typedef struct _VIDEO_STREAM_CONFIG_CAPS { GUID guid; ULONG VideoStandard; SIZE InputSize; SIZE MinCroppingSize; SIZE MaxCroppingSize; int CropGranularityX; int CropGranularityY; int CropAlignX; int CropAlignY; SIZE MinOutputSize; SIZE MaxOutputSize; int OutputGranularityX; int OutputGranularityY; int StretchTapsX; int StretchTapsY; int ShrinkTapsX; int ShrinkTapsY; LONGLONG MinFrameInterval; LONGLONG MaxFrameInterval; LONG MinBitsPerSecond; LONG MaxBitsPerSecond; } VIDEO_STREAM_CONFIG_CAPS;
typedef struct _AUDIO_STREAM_CONFIG_CAPS { GUID guid; ULONG MinimumChannels; ULONG MaximumChannels; ULONG ChannelsGranularity; ULONG MinimumBitsPerSample; ULONG MaximumBitsPerSample; ULONG BitsPerSampleGranularity; ULONG MinimumSampleFrequency; ULONG MaximumSampleFrequency; ULONG SampleFrequencyGranularity; } AUDIO_STREAM_CONFIG_CAPS;
typedef TIMECODE *PTIMECODE;
typedef struct tagTIMECODE_SAMPLE { LONGLONG qwTick; TIMECODE timecode; DWORD dwUser; DWORD dwFlags; } TIMECODE_SAMPLE;
typedef TIMECODE_SAMPLE *PTIMECODE_SAMPLE;
typedef struct DVINFO { DWORD dwDVAAuxSrc; DWORD dwDVAAuxCtl; DWORD dwDVAAuxSrc1; DWORD dwDVAAuxCtl1; DWORD dwDVVAuxSrc; DWORD dwDVVAuxCtl; DWORD dwDVReserved[2]; } DVINFO;
typedef DVINFO *PDVINFO;
typedef struct STREAM_ID_MAP { ULONG stream_id; DWORD dwMediaSampleContent; ULONG ulSubstreamFilterValue; int iDataOffset; } STREAM_ID_MAP;
typedef struct _AMCOPPSignature { BYTE Signature[256]; } AMCOPPSignature;
typedef struct _AMCOPPCommand { GUID macKDI; GUID guidCommandID; DWORD dwSequence; DWORD cbSizeData; BYTE CommandData[4056]; } AMCOPPCommand;
typedef AMCOPPCommand *LPAMCOPPCommand;
typedef struct _AMCOPPStatusInput { GUID rApp; GUID guidStatusRequestID; DWORD dwSequence; DWORD cbSizeData; BYTE StatusData[4056]; } AMCOPPStatusInput;
typedef AMCOPPStatusInput *LPAMCOPPStatusInput;
typedef struct _AMCOPPStatusOutput { GUID macKDI; DWORD cbSizeData; BYTE COPPStatus[4076]; } AMCOPPStatusOutput;
typedef AMCOPPStatusOutput *LPAMCOPPStatusOutput;
typedef struct tagDVD_ATR { ULONG ulCAT; BYTE pbATRI[768]; } DVD_ATR;
typedef struct tagDVD_TIMECODE { ULONG Hours1 : 4; ULONG Hours10 : 4; ULONG Minutes1 : 4; ULONG Minutes10 : 4; ULONG Seconds1 : 4; ULONG Seconds10 : 4; ULONG Frames1 : 4; ULONG Frames10 : 2; ULONG FrameRateCode : 2; } DVD_TIMECODE;
typedef struct tagDVD_HMSF_TIMECODE { BYTE bHours; BYTE bMinutes; BYTE bSeconds; BYTE bFrames; } DVD_HMSF_TIMECODE;
typedef struct tagDVD_PLAYBACK_LOCATION2 { ULONG TitleNum; ULONG ChapterNum; DVD_HMSF_TIMECODE TimeCode; ULONG TimeCodeFlags; } DVD_PLAYBACK_LOCATION2;
typedef struct tagDVD_PLAYBACK_LOCATION { ULONG TitleNum; ULONG ChapterNum; ULONG TimeCode; } DVD_PLAYBACK_LOCATION;
typedef struct tagDVD_AudioAttributes { DVD_AUDIO_APPMODE AppMode; BYTE AppModeData; DVD_AUDIO_FORMAT AudioFormat; LCID Language; DVD_AUDIO_LANG_EXT LanguageExtension; BOOL fHasMultichannelInfo; DWORD dwFrequency; BYTE bQuantization; BYTE bNumberOfChannels; DWORD dwReserved[2]; } DVD_AudioAttributes;
typedef struct tagDVD_MUA_MixingInfo { BOOL fMixTo0; BOOL fMixTo1; BOOL fMix0InPhase; BOOL fMix1InPhase; DWORD dwSpeakerPosition; } DVD_MUA_MixingInfo;
typedef struct tagDVD_MUA_Coeff { double log2_alpha; double log2_beta; } DVD_MUA_Coeff;
typedef struct tagDVD_MultichannelAudioAttributes { DVD_MUA_MixingInfo Info[8]; DVD_MUA_Coeff Coeff[8]; } DVD_MultichannelAudioAttributes;
typedef struct tagDVD_KaraokeAttributes { BYTE bVersion; BOOL fMasterOfCeremoniesInGuideVocal1; BOOL fDuet; DVD_KARAOKE_ASSIGNMENT ChannelAssignment; WORD wChannelContents[8]; } DVD_KaraokeAttributes;
typedef struct tagDVD_VideoAttributes { BOOL fPanscanPermitted; BOOL fLetterboxPermitted; ULONG ulAspectX; ULONG ulAspectY; ULONG ulFrameRate; ULONG ulFrameHeight; DVD_VIDEO_COMPRESSION Compression; BOOL fLine21Field1InGOP; BOOL fLine21Field2InGOP; ULONG ulSourceResolutionX; ULONG ulSourceResolutionY; BOOL fIsSourceLetterboxed; BOOL fIsFilmMode; } DVD_VideoAttributes;
typedef struct tagDVD_SubpictureAttributes { DVD_SUBPICTURE_TYPE Type; DVD_SUBPICTURE_CODING CodingMode; LCID Language; DVD_SUBPICTURE_LANG_EXT LanguageExtension; } DVD_SubpictureAttributes;
typedef struct tagDVD_TitleMainAttributes { union { DVD_TITLE_APPMODE AppMode; DVD_HMSF_TIMECODE TitleLength; }; DVD_VideoAttributes VideoAttributes; ULONG ulNumberOfAudioStreams; DVD_AudioAttributes AudioAttributes[8]; DVD_MultichannelAudioAttributes MultichannelAudioAttributes[8]; ULONG ulNumberOfSubpictureStreams; DVD_SubpictureAttributes SubpictureAttributes[32]; } DVD_TitleAttributes;
typedef struct tagDVD_MenuAttributes { BOOL fCompatibleRegion[8]; DVD_VideoAttributes VideoAttributes; BOOL fAudioPresent; DVD_AudioAttributes AudioAttributes; BOOL fSubpicturePresent; DVD_SubpictureAttributes SubpictureAttributes; } DVD_MenuAttributes;
typedef struct tagDVD_DECODER_CAPS { DWORD dwSize; DWORD dwAudioCaps; double dFwdMaxRateVideo; double dFwdMaxRateAudio; double dFwdMaxRateSP; double dBwdMaxRateVideo; double dBwdMaxRateAudio; double dBwdMaxRateSP; DWORD dwRes1; DWORD dwRes2; DWORD dwRes3; DWORD dwRes4; } DVD_DECODER_CAPS;
typedef struct { HRESULT hrVPEStatus; BOOL bDvdVolInvalid; BOOL bDvdVolUnknown; BOOL bNoLine21In; BOOL bNoLine21Out; int iNumStreams; int iNumStreamsFailed; DWORD dwFailedStreamsFlag; } AM_DVD_RENDERSTATUS;
typedef struct tagVMRPRESENTATIONINFO { DWORD dwFlags; LPDIRECTDRAWSURFACE7 lpSurf; REFERENCE_TIME rtStart; REFERENCE_TIME rtEnd; SIZE szAspectRatio; RECT rcSrc; RECT rcDst; DWORD dwTypeSpecificFlags; DWORD dwInterlaceFlags; } VMRPRESENTATIONINFO;
typedef struct tagVMRALLOCATIONINFO { DWORD dwFlags; LPBITMAPINFOHEADER lpHdr; LPDDPIXELFORMAT lpPixFmt; SIZE szAspectRatio; DWORD dwMinBuffers; DWORD dwMaxBuffers; DWORD dwInterlaceFlags; SIZE szNativeSize; } VMRALLOCATIONINFO;
typedef struct _NORMALIZEDRECT { float left; float top; float right; float bottom; } NORMALIZEDRECT;
typedef NORMALIZEDRECT *PNORMALIZEDRECT;
typedef struct tagVMRGUID { GUID *pGUID; GUID GUID; } VMRGUID;
typedef struct tagVMRMONITORINFO { VMRGUID guid; RECT rcMonitor; HMONITOR hMon; DWORD dwFlags; wchar_t szDevice[VMRDEVICENAMELEN]; wchar_t szDescription[VMRDEVICEDESCRIPTIONLEN]; LARGE_INTEGER liDriverVersion; DWORD dwVendorId; DWORD dwDeviceId; DWORD dwSubSysId; DWORD dwRevision; } VMRMONITORINFO;
typedef struct _VMRFrequency { DWORD dwNumerator; DWORD dwDenominator; } VMRFrequency;
typedef struct _VMRVideoDesc { DWORD dwSize; DWORD dwSampleWidth; DWORD dwSampleHeight; BOOL SingleFieldPerSample; DWORD dwFourCC; VMRFrequency InputSampleFreq; VMRFrequency OutputFrameFreq; } VMRVideoDesc;
typedef struct _VMRDeinterlaceCaps { DWORD dwSize; DWORD dwNumPreviousOutputFrames; DWORD dwNumForwardRefSamples; DWORD dwNumBackwardRefSamples; VMRDeinterlaceTech DeinterlaceTechnology; } VMRDeinterlaceCaps;
typedef struct _VMRALPHABITMAP { DWORD dwFlags; HDC hdc; LPDIRECTDRAWSURFACE7 pDDS; RECT rSrc; NORMALIZEDRECT rDest; FLOAT fAlpha; COLORREF clrSrcKey; } VMRALPHABITMAP;
typedef VMRALPHABITMAP *PVMRALPHABITMAP;
typedef struct _VMRVIDEOSTREAMINFO { LPDIRECTDRAWSURFACE7 pddsVideoSurface; DWORD dwWidth; DWORD dwHeight; DWORD dwStrmID; FLOAT fAlpha; DDCOLORKEY ddClrKey; NORMALIZEDRECT rNormal; } VMRVIDEOSTREAMINFO;
typedef IPin *PPIN;
typedef IEnumPins *PENUMPINS;
typedef IEnumMediaTypes *PENUMMEDIATYPES;
typedef IFilterGraph *PFILTERGRAPH;
typedef IEnumFilters *PENUMFILTERS;
typedef IMediaFilter *PMEDIAFILTER;
typedef IBaseFilter *PFILTER;
typedef IReferenceClock *PREFERENCECLOCK;
typedef IReferenceClock2 *PREFERENCECLOCK2;
typedef IMediaSample *PMEDIASAMPLE;
typedef IMediaSample2 *PMEDIASAMPLE2;
typedef IMemAllocator *PMEMALLOCATOR;
typedef IMemInputPin *PMEMINPUTPIN;
typedef IAMovieSetup *PAMOVIESETUP;
typedef IMediaSeeking *PMEDIASEEKING;
typedef IEnumRegFilters *PENUMREGFILTERS;
typedef IOverlayNotify *LPOVERLAYNOTIFY;
typedef IOverlayNotify2 *POVERLAYNOTIFY2;
typedef IOverlay *POVERLAY;
typedef IMediaEventSink *PMEDIAEVENTSINK;
typedef IFileSourceFilter *PFILESOURCEFILTER;
typedef IFileSinkFilter *PFILESINKFILTER;
typedef IFileSinkFilter2 *PFILESINKFILTER2;
typedef IMediaPropertyBag *LPMEDIAPROPERTYBAG;
typedef IPersistMediaPropertyBag *LPPERSISTMEDIAPROPERTYBAG;
typedef IAMPhysicalPinInfo *PAMPHYSICALPININFO;
typedef IAMExtDevice *PEXTDEVICE;
typedef IAMExtTransport *PIAMEXTTRANSPORT;
typedef IAMTimecodeReader *PIAMTIMECODEREADER;
typedef IAMTimecodeGenerator *LPIAMTIMECODEGENERATOR;
typedef IAMTimecodeDisplay *PIAMTIMECODEDISPLAY;
typedef IAMDevMemoryAllocator *PAMDEVMEMORYALLOCATOR;
typedef IAMDevMemoryControl *PAMDEVMEMORYCONTROL;
typedef IAMStreamSelect *PAMSTREAMSELECT;
