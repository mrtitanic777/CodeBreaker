/* ipxrip.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define IPX_ROUTE_FILTER_PERMIT 1L
#define IPX_ROUTE_FILTER_DENY 2L
#define RIP_BASE_ENTRY 0
#define RIP_INTERFACE_TABLE 1
typedef struct _RIP_GLOBAL_INFO { DWORD EventLogMask; } RIP_GLOBAL_INFO;
typedef RIP_GLOBAL_INFO *PRIP_GLOBAL_INFO;
typedef struct _RIP_IF_INFO { ULONG AdminState; ULONG UpdateMode; ULONG PacketType; ULONG Supply; ULONG Listen; ULONG PeriodicUpdateInterval; ULONG AgeIntervalMultiplier; } RIP_IF_INFO;
typedef RIP_IF_INFO *PRIP_IF_INFO;
typedef struct _RIP_ROUTE_FILTER_INFO { UCHAR Network[4]; UCHAR Mask[4]; } RIP_ROUTE_FILTER_INFO;
typedef RIP_ROUTE_FILTER_INFO *PRIP_ROUTE_FILTER_INFO;
typedef struct _RIP_IF_FILTERS { ULONG SupplyFilterAction; ULONG SupplyFilterCount; ULONG ListenFilterAction; ULONG ListenFilterCount; RIP_ROUTE_FILTER_INFO RouteFilter[1]; } RIP_IF_FILTERS;
typedef RIP_IF_FILTERS *PRIP_IF_FILTERS;
typedef struct _RIP_IF_CONFIG { RIP_IF_INFO RipIfInfo; RIP_IF_FILTERS RipIfFilters; } RIP_IF_CONFIG;
typedef RIP_IF_CONFIG *PRIP_IF_CONFIG;
typedef struct _RIPMIB_BASE { ULONG RIPOperState; } RIPMIB_BASE;
typedef RIPMIB_BASE *PRIPMIB_BASE;
typedef struct _RIP_IF_STATS { ULONG RipIfOperState; ULONG RipIfInputPackets; ULONG RipIfOutputPackets; } RIP_IF_STATS;
typedef RIP_IF_STATS *PRIP_IF_STATS;
typedef struct _RIP_INTERFACE { ULONG InterfaceIndex; RIP_IF_INFO RipIfInfo; RIP_IF_STATS RipIfStats; } RIP_INTERFACE;
typedef RIP_INTERFACE *PRIP_INTERFACE;
typedef struct _RIP_MIB_GET_INPUT_DATA { ULONG TableId; ULONG InterfaceIndex; } RIP_MIB_GET_INPUT_DATA;
typedef RIP_MIB_GET_INPUT_DATA *PRIP_MIB_GET_INPUT_DATA;
typedef struct _RIP_MIB_SET_INPUT_DATA { ULONG TableId; RIP_INTERFACE RipInterface; } RIP_MIB_SET_INPUT_DATA;
typedef RIP_MIB_SET_INPUT_DATA *PRIP_MIB_SET_INPUT_DATA;
