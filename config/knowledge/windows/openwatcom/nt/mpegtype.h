/* mpegtype.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define AM_MPEG_AUDIO_DUAL_MERGE 0L
#define AM_MPEG_AUDIO_DUAL_LEFT 1L
#define AM_MPEG_AUDIO_DUAL_RIGHT 2L
typedef struct tagAM_MPEGSTREAMTYPE { DWORD dwStreamId; DWORD dwReserved; AM_MEDIA_TYPE mt; BYTE bFormat[1]; } AM_MPEGSTREAMTYPE;
typedef struct tagAM_MPEGSYSTEMTYPE { DWORD dwBitRate; DWORD cStreams; AM_MPEGSTREAMTYPE Streams[1]; } AM_MPEGSYSTEMTYPE;
