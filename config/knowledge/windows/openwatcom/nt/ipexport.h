/* ipexport.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define MAX_ADAPTER_NAME 128
#define IP_STATUS_BASE 11000L
#define IP_SUCCESS 0L
#define IP_FLAG_REVERSE 0x01
#define IP_FLAG_DF 0x02
#define IP_OPT_EOL 0x00
#define IP_OPT_NOP 0x01
#define IP_OPT_RR 0x07
#define IP_OPT_TS 0x44
#define IP_OPT_SECURITY 0x82
#define IP_OPT_LSRR 0x83
#define IP_OPT_SID 0x88
#define IP_OPT_SSRR 0x89
#define IP_OPT_ROUTER_ALERT 0x94
#define MAX_OPT_SIZE 40
typedef struct ip_option_information { UCHAR Ttl; UCHAR Tos; UCHAR Flags; UCHAR OptionsSize; PUCHAR OptionsData; } IP_OPTION_INFORMATION;
typedef IP_OPTION_INFORMATION *PIP_OPTION_INFORMATION;
typedef struct icmp_echo_reply { IPAddr Address; ULONG Status; ULONG RoundTripTime; USHORT DataSize; USHORT Reserved; PVOID Data; struct ip_option_information Options; } ICMP_ECHO_REPLY;
typedef ICMP_ECHO_REPLY *PICMP_ECHO_REPLY;
#pragma pack( __push, 1 )
typedef struct _IPV6_ADDRESS_EX { USHORT sin6_port; ULONG sin6_flowinfo; USHORT sin6_addr[8]; ULONG sin6_scope_id; } IPV6_ADDRESS_EX;
typedef IPV6_ADDRESS_EX *PIPV6_ADDRESS_EX;
#pragma pack( __pop )
typedef struct icmpv6_echo_reply_lh { IPV6_ADDRESS_EX Address; ULONG Status; unsigned int RoundTripTime; } ICMPV6_ECHO_REPLY_LH;
typedef ICMPV6_ECHO_REPLY_LH *PICMPV6_ECHO_REPLY_LH;
typedef ICMPV6_ECHO_REPLY_LH *PICMPV6_ECHO_REPLY;
typedef struct arp_send_reply { IPAddr DestAddress; IPAddr SrcAddress; } ARP_SEND_REPLY;
typedef ARP_SEND_REPLY *PARP_SEND_REPLY;
typedef struct tcp_reserve_port_range { USHORT UpperRange; USHORT LowerRange; } TCP_RESERVE_PORT_RANGE;
typedef TCP_RESERVE_PORT_RANGE *PTCP_RESERVE_PORT_RANGE;
typedef struct _IP_ADAPTER_INDEX_MAP { ULONG Index; WCHAR Name[MAX_ADAPTER_NAME]; } IP_ADAPTER_INDEX_MAP;
typedef IP_ADAPTER_INDEX_MAP *PIP_ADAPTER_INDEX_MAP;
typedef struct _IP_INTERFACE_INFO { LONG NumAdapters; IP_ADAPTER_INDEX_MAP Adapter[1]; } IP_INTERFACE_INFO;
typedef IP_INTERFACE_INFO *PIP_INTERFACE_INFO;
typedef struct _IP_UNIDIRECTIONAL_ADAPTER_ADDRESS { ULONG NumAdapters; IPAddr Address[1]; } IP_UNIDIRECTIONAL_ADAPTER_ADDRESS;
typedef IP_UNIDIRECTIONAL_ADAPTER_ADDRESS *PIP_UNIDIRECTIONAL_ADAPTER_ADDRESS;
typedef struct _IP_ADAPTER_ORDER_MAP { ULONG NumAdapters; ULONG AdapterOrder[1]; } IP_ADAPTER_ORDER_MAP;
typedef IP_ADAPTER_ORDER_MAP *PIP_ADAPTER_ORDER_MAP;
typedef struct _IP_MCAST_COUNTER_INFO { ULONG64 InMcastOctets; ULONG64 OutMcastOctets; ULONG64 InMcastPkts; ULONG64 OutMcastPkts; } IP_MCAST_COUNTER_INFO;
typedef IP_MCAST_COUNTER_INFO *PIP_MCAST_COUNTER_INFO;
