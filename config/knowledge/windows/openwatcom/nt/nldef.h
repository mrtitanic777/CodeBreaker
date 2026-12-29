/* nldef.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define NL_MAX_METRIC_COMPONENT 0x7FFFFFFFL
#define NET_IF_CURRENT_SESSION 0xFFFFFFFFL
typedef NL_ROUTE_PROTOCOL *PNL_ROUTE_PROTOCOL;
typedef NL_ADDRESS_TYPE *PNL_ADDRESS_TYPE;
typedef NL_ROUTE_ORIGIN *PNL_ROUTE_ORIGIN;
typedef NL_NEIGHBOR_STATE *PNL_NEIGHBOR_STATE;
typedef struct _NL_INTERFACE_OFFLOAD_ROD { BOOLEAN NlChecksumSupported : 1; BOOLEAN NlOptionsSupported : 1; BOOLEAN TlDatagramChecksumSupported : 1; BOOLEAN TlStreamChecksumSupported : 1; BOOLEAN TlStreamOptionsSupported : 1; BOOLEAN FastPathCompatible : 1; BOOLEAN TlLargeSendOffloadSupported : 1; BOOLEAN TlGiantSendOffloadSupported : 1; } NL_INTERFACE_OFFLOAD_ROD;
typedef NL_INTERFACE_OFFLOAD_ROD *PNL_INTERFACE_OFFLOAD_ROD;
typedef NL_BANDWIDTH_FLAG *PNL_BANDWIDTH_FLAG;
typedef struct _NL_PATH_BANDWIDTH_ROD { ULONG64 Bandwidth; ULONG64 Instability; BOOLEAN BandwidthPeaked; } NL_PATH_BANDWIDTH_ROD;
typedef NL_PATH_BANDWIDTH_ROD *PNL_PATH_BANDWIDTH_ROD;
typedef NL_NETWORK_CATEGORY *PNL_NETWORK_CATEGORY;
