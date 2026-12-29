/* mprapi.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define PID_IPX 0x0000002BL
#define PID_IP 0x00000021L
#define PID_IPV6 0x00000057L
#define PID_NBF 0x0000003FL
#define PID_ATALK 0x00000029L
#define MAX_INTERFACE_NAME_LEN 256
#define MAX_TRANSPORT_NAME_LEN 40
#define MAX_MEDIA_NAME 16
#define MAX_PORT_NAME 16
#define MAX_DEVICE_NAME 128
#define MAX_PHONE_NUMBER_LEN 128
#define MAX_DEVICETYPE_NAME 16
#define MPR_INTERFACE_OUT_OF_RESOURCES 0x00000001L
#define MPR_INTERFACE_ADMIN_DISABLED 0x00000002L
#define MPR_INTERFACE_CONNECTION_FAILURE 0x00000004L
#define MPR_INTERFACE_SERVICE_PAUSED 0x00000008L
#define MPR_INTERFACE_DIALOUT_HOURS_RESTRICTION 0x00000010L
#define MPR_INTERFACE_NO_MEDIA_SENSE 0x00000020L
#define MPR_INTERFACE_NO_DEVICE 0x00000040L
#define IPADDRESSLEN 15
#define IPXADDRESSLEN 22
#define ATADDRESSLEN 32
#define MAXIPADRESSLEN 64
#define PPP_IPCP_VJ 0x00000001L
#define RAS_FLAGS_PPP_CONNECTION 0x00000001L
#define RAS_FLAGS_MESSENGER_PRESENT 0x00000002L
#define RAS_FLAGS_QUARANTINE_PRESENT 0x00000008L
typedef struct _MPR_INTERFACE_0 { WCHAR wszInterfaceName[MAX_INTERFACE_NAME_LEN + 1]; HANDLE hInterface; BOOL fEnabled; ROUTER_INTERFACE_TYPE dwIfType; ROUTER_CONNECTION_STATE dwConnectionState; DWORD fUnReachabilityReasons; DWORD dwLastError; } MPR_INTERFACE_0;
typedef MPR_INTERFACE_0 *PMPR_INTERFACE_0;
typedef struct _MPR_INTERFACE_1 { WCHAR wszInterfaceName[MAX_INTERFACE_NAME_LEN + 1]; HANDLE hInterface; BOOL fEnabled; ROUTER_INTERFACE_TYPE dwIfType; ROUTER_CONNECTION_STATE dwConnectionState; DWORD fUnReachabilityReasons; DWORD dwLastError; LPWSTR lpwsDialoutHoursRestriction; } MPR_INTERFACE_1;
typedef MPR_INTERFACE_1 *PMPR_INTERFACE_1;
typedef struct _MPR_INTERFACE_2 { WCHAR wszInterfaceName[MAX_INTERFACE_NAME_LEN + 1]; HANDLE hInterface; BOOL fEnabled; ROUTER_INTERFACE_TYPE dwIfType; ROUTER_CONNECTION_STATE dwConnectionState; DWORD fUnReachabilityReasons; DWORD dwLastError; DWORD dwfOptions; WCHAR szLocalPhoneNumber[RAS_MaxPhoneNumber + 1]; PWCHAR szAlternates; DWORD ipaddr; DWORD ipaddrDns; DWORD ipaddrDnsAlt; DWORD ipaddrWins; DWORD ipaddrWinsAlt; DWORD dwfNetProtocols; WCHAR szDeviceType[MPR_MaxDeviceType + 1]; WCHAR szDeviceName[MPR_MaxDeviceName + 1]; WCHAR szX25PadType[MPR_MaxPadType + 1]; WCHAR szX25Address[MPR_MaxX25Address + 1]; WCHAR szX25Facilities[MPR_MaxFacilities + 1]; WCHAR szX25UserData[MPR_MaxUserData + 1]; DWORD dwChannels; DWORD dwSubEntries; DWORD dwDialMode; DWORD dwDialExtraPercent; DWORD dwDialExtraSampleSeconds; DWORD dwHangUpExtraPercent; DWORD dwHangUpExtraSampleSeconds; DWORD dwIdleDisconnectSeconds; DWORD dwType; DWORD dwEncryptionType; DWORD dwCustomAuthKey; DWORD dwCustomAuthDataSize; LPBYTE lpbCustomAuthData; GUID guidId; DWORD dwVpnStrategy; } MPR_INTERFACE_2;
typedef MPR_INTERFACE_2 *PMPR_INTERFACE_2;
typedef struct _MPR_INTERFACE_3 { WCHAR wszInterfaceName[MAX_INTERFACE_NAME_LEN + 1]; HANDLE hInterface; BOOL fEnabled; ROUTER_INTERFACE_TYPE dwIfType; ROUTER_CONNECTION_STATE dwConnectionState; DWORD fUnReachabilityReasons; DWORD dwLastError; DWORD dwfOptions; WCHAR szLocalPhoneNumber[RAS_MaxPhoneNumber + 1]; PWCHAR szAlternates; DWORD ipaddr; DWORD ipaddrDns; DWORD ipaddrDnsAlt; DWORD ipaddrWins; DWORD ipaddrWinsAlt; DWORD dwfNetProtocols; WCHAR szDeviceType[MPR_MaxDeviceType + 1]; WCHAR szDeviceName[MPR_MaxDeviceName + 1]; WCHAR szX25PadType[MPR_MaxPadType + 1]; WCHAR szX25Address[MPR_MaxX25Address + 1]; WCHAR szX25Facilities[MPR_MaxFacilities + 1]; WCHAR szX25UserData[MPR_MaxUserData + 1]; DWORD dwChannels; DWORD dwSubEntries; DWORD dwDialMode; DWORD dwDialExtraPercent; DWORD dwDialExtraSampleSeconds; DWORD dwHangUpExtraPercent; DWORD dwHangUpExtraSampleSeconds; DWORD dwIdleDisconnectSeconds; DWORD dwType; DWORD dwEncryptionType; DWORD dwCustomAuthKey; DWORD dwCustomAuthDataSize; LPBYTE lpbCustomAuthData; GUID guidId; DWORD dwVpnStrategy; ULONG AddressCount; IN6_ADDR ipv6addrDns; IN6_ADDR ipv6addrDnsAlt; IN6_ADDR *ipv6addr; } MPR_INTERFACE_3;
typedef MPR_INTERFACE_3 *PMPR_INTERFACE_3;
typedef struct _MPR_IPINIP_INTERFACE_0 { WCHAR wszFriendlyName[MAX_INTERFACE_NAME_LEN + 1]; GUID Guid; } MPR_IPINIP_INTERFACE_0;
typedef MPR_IPINIP_INTERFACE_0 *PMPR_IPINIP_INTERFACE_0;
typedef struct _MPR_DEVICE_0 { WCHAR szDeviceType[MPR_MaxDeviceType + 1]; WCHAR szDeviceName[MPR_MaxDeviceName + 1]; } MPR_DEVICE_0;
typedef MPR_DEVICE_0 *PMPR_DEVICE_0;
typedef struct _MPR_DEVICE_1 { WCHAR szDeviceType[MPR_MaxDeviceType + 1]; WCHAR szDeviceName[MPR_MaxDeviceName + 1]; WCHAR szLocalPhoneNumber[MPR_MaxPhoneNumber + 1]; PWCHAR szAlternates; } MPR_DEVICE_1;
typedef MPR_DEVICE_1 *PMPR_DEVICE_1;
typedef struct _MPR_CREDENTIALSEX_0 { DWORD dwSize; LPBYTE lpbCredentialsInfo; } MPR_CREDENTIALSEX_0;
typedef MPR_CREDENTIALSEX_0 *PMPR_CREDENTIALSEX_0;
typedef struct _MPR_CREDENTIALSEX_1 { DWORD dwSize; LPBYTE lpbCredentialsInfo; } MPR_CREDENTIALSEX_1;
typedef MPR_CREDENTIALSEX_1 *PMPR_CREDENTIALSEX_1;
typedef struct _MPR_TRANSPORT_0 { DWORD dwTransportId; HANDLE hTransport; WCHAR wszTransportName[MAX_TRANSPORT_NAME_LEN + 1]; } MPR_TRANSPORT_0;
typedef MPR_TRANSPORT_0 *PMPR_TRANSPORT_0;
typedef struct _MPR_IFTRANSPORT_0 { DWORD dwTransportId; HANDLE hIfTransport; WCHAR wszIfTransportName[MAX_TRANSPORT_NAME_LEN + 1]; } MPR_IFTRANSPORT_0;
typedef MPR_IFTRANSPORT_0 *PMPR_IFTRANSPORT_0;
typedef struct _MPR_SERVER_0 { BOOL fLanOnlyMode; DWORD dwUpTime; DWORD dwTotalPorts; DWORD dwPortsInUse; } MPR_SERVER_0;
typedef MPR_SERVER_0 *PMPR_SERVER_0;
typedef struct _MPR_SERVER_1 { DWORD dwNumPptpPorts; DWORD dwPptpPortFlags; DWORD dwNumL2tpPorts; DWORD dwL2tpPortFlags; } MPR_SERVER_1;
typedef MPR_SERVER_1 *PMPR_SERVER_1;
typedef struct _MPR_SERVER_2 { DWORD dwNumPptpPorts; DWORD dwPptpPortFlags; DWORD dwNumL2tpPorts; DWORD dwL2tpPortFlags; DWORD dwNumSstpPorts; DWORD dwSstpPortFlags; } MPR_SERVER_2;
typedef MPR_SERVER_2 *PMPR_SERVER_2;
typedef struct _RAS_PORT_0 { HANDLE hPort; HANDLE hConnection; RAS_PORT_CONDITION dwPortCondition; DWORD dwTotalNumberOfCalls; DWORD dwConnectDuration; WCHAR wszPortName[MAX_PORT_NAME + 1]; WCHAR wszMediaName[MAX_MEDIA_NAME + 1]; WCHAR wszDeviceName[MAX_DEVICE_NAME + 1]; WCHAR wszDeviceType[MAX_DEVICETYPE_NAME + 1]; } RAS_PORT_0;
typedef RAS_PORT_0 *PRAS_PORT_0;
typedef struct _RAS_PORT_1 { HANDLE hPort; HANDLE hConnection; RAS_HARDWARE_CONDITION dwHardwareCondition; DWORD dwLineSpeed; DWORD dwBytesXmitted; DWORD dwBytesRcved; DWORD dwFramesXmitted; DWORD dwFramesRcved; DWORD dwCrcErr; DWORD dwTimeoutErr; DWORD dwAlignmentErr; DWORD dwHardwareOverrunErr; DWORD dwFramingErr; DWORD dwBufferOverrunErr; DWORD dwCompressionRatioIn; DWORD dwCompressionRatioOut; } RAS_PORT_1;
typedef RAS_PORT_1 *PRAS_PORT_1;
typedef struct _PPP_NBFCP_INFO { DWORD dwError; WCHAR wszWksta[NETBIOS_NAME_LEN + 1]; } PPP_NBFCP_INFO;
typedef struct _PPP_IPCP_INFO { DWORD dwError; WCHAR wszAddress[IPADDRESSLEN + 1]; WCHAR wszRemoteAddress[IPADDRESSLEN + 1]; } PPP_IPCP_INFO;
typedef struct _PPP_IPCP_INFO2 { DWORD dwError; WCHAR wszAddress[IPADDRESSLEN + 1]; WCHAR wszRemoteAddress[IPADDRESSLEN + 1]; DWORD dwOptions; DWORD dwRemoteOptions; } PPP_IPCP_INFO2;
typedef struct _PPP_IPXCP_INFO { DWORD dwError; WCHAR wszAddress[IPXADDRESSLEN + 1]; } PPP_IPXCP_INFO;
typedef struct _PPP_ATCP_INFO { DWORD dwError; WCHAR wszAddress[ATADDRESSLEN + 1]; } PPP_ATCP_INFO;
typedef struct _PPP_IPV6_CP_INFO { DWORD dwVersion; DWORD dwSize; DWORD dwError; BYTE bInterfaceIdentifier[8]; BYTE bRemoteInterfaceIdentifier[8]; DWORD dwOptions; DWORD dwRemoteOptions; BYTE bPrefix[8]; DWORD dwPrefixLength; } PPP_IPV6_CP_INFO;
typedef struct _PPP_INFO { PPP_NBFCP_INFO nbf; PPP_IPCP_INFO ip; PPP_IPXCP_INFO ipx; PPP_ATCP_INFO at; } PPP_INFO;
typedef struct _PPP_CCP_INFO { DWORD dwError; DWORD dwCompressionAlgorithm; DWORD dwOptions; DWORD dwRemoteCompressionAlgorithm; DWORD dwRemoteOptions; } PPP_CCP_INFO;
typedef struct _PPP_LCP_INFO { DWORD dwError; DWORD dwAuthenticationProtocol; DWORD dwAuthenticationData; DWORD dwRemoteAuthenticationProtocol; DWORD dwRemoteAuthenticationData; DWORD dwTerminateReason; DWORD dwRemoteTerminateReason; DWORD dwOptions; DWORD dwRemoteOptions; DWORD dwEapTypeId; DWORD dwRemoteEapTypeId; } PPP_LCP_INFO;
typedef struct _PPP_INFO_2 { PPP_NBFCP_INFO nbf; PPP_IPCP_INFO ip; PPP_IPXCP_INFO ipx; PPP_ATCP_INFO at; PPP_CCP_INFO ccp; PPP_LCP_INFO lcp; } PPP_INFO_2;
typedef struct _PPP_INFO_3 { PPP_NBFCP_INFO nbf; PPP_IPCP_INFO2 ip; PPP_IPV6_CP_INFO ipv6; PPP_CCP_INFO ccp; PPP_LCP_INFO lcp; } PPP_INFO_3;
typedef struct _RAS_CONNECTION_0 { HANDLE hConnection; HANDLE hInterface; DWORD dwConnectDuration; ROUTER_INTERFACE_TYPE dwInterfaceType; DWORD dwConnectionFlags; WCHAR wszInterfaceName[MAX_INTERFACE_NAME_LEN + 1]; WCHAR wszUserName[UNLEN + 1]; WCHAR wszLogonDomain[DNLEN + 1]; WCHAR wszRemoteComputer[NETBIOS_NAME_LEN + 1]; } RAS_CONNECTION_0;
typedef RAS_CONNECTION_0 *PRAS_CONNECTION_0;
typedef struct _RAS_CONNECTION_1 { HANDLE hConnection; HANDLE hInterface; PPP_INFO PppInfo; DWORD dwBytesXmitted; DWORD dwBytesRcved; DWORD dwFramesXmitted; DWORD dwFramesRcved; DWORD dwCrcErr; DWORD dwTimeoutErr; DWORD dwAlignmentErr; DWORD dwHardwareOverrunErr; DWORD dwFramingErr; DWORD dwBufferOverrunErr; DWORD dwCompressionRatioIn; DWORD dwCompressionRatioOut; } RAS_CONNECTION_1;
typedef RAS_CONNECTION_1 *PRAS_CONNECTION_1;
typedef struct _RAS_CONNECTION_2 { HANDLE hConnection; WCHAR wszUserName[UNLEN + 1]; ROUTER_INTERFACE_TYPE dwInterfaceType; GUID guid; PPP_INFO_2 PppInfo2; } RAS_CONNECTION_2;
typedef RAS_CONNECTION_2 *PRAS_CONNECTION_2;
typedef struct _RAS_CONNECTION_3 { DWORD dwVersion; DWORD dwSize; HANDLE hConnection; WCHAR wszUserName[UNLEN + 1]; ROUTER_INTERFACE_TYPE dwInterfaceType; GUID guid; PPP_INFO_3 PppInfo3; RAS_QUARANTINE_STATE rasQuarState; FILETIME timer; } RAS_CONNECTION_3;
typedef RAS_CONNECTION_3 *PRAS_CONNECTION_3;
typedef struct _RAS_USER_0 { BYTE bfPrivilege; WCHAR wszPhoneNumber[MAX_PHONE_NUMBER_LEN + 1]; } RAS_USER_0;
typedef RAS_USER_0 *PRAS_USER_0;
typedef struct _RAS_USER_1 { BYTE bfPrivilege; WCHAR wszPhoneNumber[MAX_PHONE_NUMBER_LEN + 1]; BYTE bfPrivilege2; } RAS_USER_1;
typedef RAS_USER_1 *PRAS_USER_1;
typedef struct _MPR_FILTER_0 { BOOL fEnable; } MPR_FILTER_0;
typedef MPR_FILTER_0 *PMPR_FILTER_0;
typedef struct _MPRAPI_OBJECT_HEADER { UCHAR revision; UCHAR type; USHORT size; } MPRAPI_OBJECT_HEADER;
typedef MPRAPI_OBJECT_HEADER *PMPRAPI_OBJECT_HEADER;
typedef MPRAPI_OBJECT_TYPE *PMPRAPI_OBJECT_TYPE;
typedef struct _PPP_PROJECTION_INFO { DWORD dwIPv4NegotiationError; WCHAR wszAddress[IPADDRESSLEN + 1]; WCHAR wszRemoteAddress[IPADDRESSLEN + 1]; DWORD dwIPv4Options; DWORD dwIPv4RemoteOptions; ULONG64 IPv4SubInterfaceIndex; DWORD dwIPv6NegotiationError; BYTE bInterfaceIdentifier[8]; BYTE bRemoteInterfaceIdentifier[8]; BYTE bPrefix[8]; DWORD dwPrefixLength; ULONG64 IPv6SubInterfaceIndex; DWORD dwLcpError; DWORD dwAuthenticationProtocol; DWORD dwAuthenticationData; DWORD dwRemoteAuthenticationProtocol; DWORD dwRemoteAuthenticationData; DWORD dwLcpTerminateReason; DWORD dwLcpRemoteTerminateReason; DWORD dwLcpOptions; DWORD dwLcpRemoteOptions; DWORD dwEapTypeId; DWORD dwRemoteEapTypeId; DWORD dwCcpError; DWORD dwCompressionAlgorithm; DWORD dwCcpOptions; DWORD dwRemoteCompressionAlgorithm; DWORD dwCcpRemoteOptions; } PPP_PROJECTION_INFO;
typedef PPP_PROJECTION_INFO *PPPP_PROJECTION_INFO;
typedef struct _IKEV2_PROJECTION_INFO { DWORD dwIPv4NegotiationError; WCHAR wszAddress[IPADDRESSLEN + 1]; WCHAR wszRemoteAddress[IPADDRESSLEN + 1]; ULONG64 IPv4SubInterfaceIndex; DWORD dwIPv6NegotiationError; BYTE bInterfaceIdentifier[8]; BYTE bRemoteInterfaceIdentifier[8]; BYTE bPrefix[8]; DWORD dwPrefixLength; ULONG64 IPv6SubInterfaceIndex; DWORD dwOptions; DWORD dwAuthenticationProtocol; DWORD dwEapTypeId; DWORD dwCompressionAlgorithm; DWORD dwEncryptionMethod; } IKEV2_PROJECTION_INFO;
typedef IKEV2_PROJECTION_INFO *PIKEV2_PROJECTION_INFO;
typedef struct _PROJECTION_INFO { UCHAR projectionInfoType; union { PPP_PROJECTION_INFO PppProjectionInfo; IKEV2_PROJECTION_INFO Ikev2ProjectionInfo; }; } PROJECTION_INFO;
typedef PROJECTION_INFO *PPROJECTION_INFO;
typedef struct _RAS_CONNECTION_EX { MPRAPI_OBJECT_HEADER Header; DWORD dwConnectDuration; ROUTER_INTERFACE_TYPE dwInterfaceType; DWORD dwConnectionFlags; WCHAR wszInterfaceName[MAX_INTERFACE_NAME_LEN + 1]; WCHAR wszUserName[UNLEN + 1]; WCHAR wszLogonDomain[DNLEN + 1]; WCHAR wszRemoteComputer[NETBIOS_NAME_LEN + 1]; GUID guid; RAS_QUARANTINE_STATE rasQuarState; FILETIME probationTime; DWORD dwBytesXmited; DWORD dwBytesRcved; DWORD dwFramesXmited; DWORD dwFramesRcved; DWORD dwCrcErr; DWORD dwTimeoutErr; DWORD dwAlignmentErr; DWORD dwHardwareOverrunErr; DWORD dwFramingErr; DWORD dwBufferOverrunErr; DWORD dwCompressionRatioIn; DWORD dwCompressionRatioOut; DWORD dwNumSwitchOvers; WCHAR wszRemoteEndpointAddress[MAXIPADRESSLEN + 1]; WCHAR wszLocalEndpointAddress[MAXIPADRESSLEN + 1]; PROJECTION_INFO ProjectionInfo; HANDLE hConnection; HANDLE hInterface; } RAS_CONNECTION_EX;
typedef RAS_CONNECTION_EX *PRAS_CONNECTION_EX;
typedef struct _IKEV2_TUNNEL_CONFIG_PARAMS { DWORD dwIdleTimeout; DWORD dwNetworkBlackoutTime; DWORD dwSaLifeTime; DWORD dwSaDataSizeForRenegotiation; DWORD dwConfigOptions; DWORD dwTotalCertificates; CERT_NAME_BLOB *certificateNames; } IKEV2_TUNNEL_CONFIG_PARAMS;
typedef IKEV2_TUNNEL_CONFIG_PARAMS *PIKEV2_TUNNEL_CONFIG_PARAMS;
typedef struct _IKEV2_CONFIG_PARAMS { DWORD dwNumPorts; DWORD dwPortFlags; DWORD dwTunnelConfigParamFlags; IKEV2_TUNNEL_CONFIG_PARAMS TunnelConfigParams; } IKEV2_CONFIG_PARAMS;
typedef IKEV2_CONFIG_PARAMS *PIKEV2_CONFIG_PARAMS;
typedef struct _PPTP_CONFIG_PARAMS { DWORD dwNumPorts; DWORD dwPortFlags; } PPTP_CONFIG_PARAMS;
typedef PPTP_CONFIG_PARAMS *PPPTP_CONFIG_PARAMS;
typedef struct _L2TP_CONFIG_PARAMS { DWORD dwNumPorts; DWORD dwPortFlags; } L2TP_CONFIG_PARAMS;
typedef L2TP_CONFIG_PARAMS *PL2TP_CONFIG_PARAMS;
typedef struct _SSTP_CERT_INFO { BOOL isDefault; CRYPT_HASH_BLOB certBlob; } SSTP_CERT_INFO;
typedef SSTP_CERT_INFO *PSSTP_CERT_INFO;
typedef struct _SSTP_CONFIG_PARAMS { DWORD dwNumPorts; DWORD dwPortFlags; BOOL isUseHttps; DWORD certAlgorithm; SSTP_CERT_INFO sstpCertDetails; } SSTP_CONFIG_PARAMS;
typedef SSTP_CONFIG_PARAMS *PSSTP_CONFIG_PARAMS;
typedef struct _MPRAPI_TUNNEL_CONFIG_PARAMS { IKEV2_CONFIG_PARAMS IkeConfigParams; PPTP_CONFIG_PARAMS PptpConfigParams; L2TP_CONFIG_PARAMS L2tpConfigParams; SSTP_CONFIG_PARAMS SstpConfigParams; } MPRAPI_TUNNEL_CONFIG_PARAMS;
typedef MPRAPI_TUNNEL_CONFIG_PARAMS *PMPRAPI_TUNNEL_CONFIG_PARAMS;
typedef struct _MPR_SERVER_EX { MPRAPI_OBJECT_HEADER Header; DWORD fLanOnlyMode; DWORD dwUpTime; DWORD dwTotalPorts; DWORD dwPortsInUse; DWORD Reserved; MPRAPI_TUNNEL_CONFIG_PARAMS ConfigParams; } MPR_SERVER_EX;
typedef MPR_SERVER_EX *PMPR_SERVER_EX;
typedef struct _MPR_SERVER_SET_CONFIG_EX { MPRAPI_OBJECT_HEADER Header; DWORD setConfigForProtocols; MPRAPI_TUNNEL_CONFIG_PARAMS ConfigParams; } MPR_SERVER_SET_CONFIG_EX;
typedef MPR_SERVER_SET_CONFIG_EX *PMPR_SERVER_SET_CONFIG_EX;
typedef struct _AUTH_VALIDATION_EX { MPRAPI_OBJECT_HEADER Header; HANDLE hRasConnection; WCHAR wszUserName[UNLEN + 1]; WCHAR wszLogonDomain[DNLEN + 1]; DWORD AuthInfoSize; BYTE AuthInfo[1]; } AUTH_VALIDATION_EX;
typedef struct RAS_UPDATE_CONNECTION_ { MPRAPI_OBJECT_HEADER Header; DWORD dwIfIndex; WCHAR wszLocalEndpointAddress[MAXIPADRESSLEN + 1]; WCHAR wszRemoteEndpointAddress[MAXIPADRESSLEN + 1]; } RAS_UPDATE_CONNECTION;
typedef RAS_UPDATE_CONNECTION *PRAS_UPDATE_CONNECTION;
typedef struct _MPRAPI_ADMIN_DLL_CALLBACKS { UCHAR revision; PMPRADMINGETIPADDRESSFORUSER lpfnMprAdminGetIpAddressForUser; PMPRADMINRELEASEIPADRESS lpfnMprAdminReleaseIpAddress; PMPRADMINGETIPV6ADDRESSFORUSER lpfnMprAdminGetIpv6AddressForUser; PMPRADMINRELEASEIPV6ADDRESSFORUSER lpfnMprAdminReleaseIpv6AddressForUser; PMPRADMINACCEPTNEWLINK lpfnRasAdminAcceptNewLink; PMPRADMINLINKHANGUPNOTIFICATION lpfnRasAdminLinkHangupNotification; PMPRADMINTERMINATEDLL lpfnRasAdminTerminateDll; PMPRADMINACCEPTNEWCONNECTIONEX lpfnRasAdminAcceptNewConnectionEx; PMPRADMINACCEPTTUNNELENDPOINTCHANGEEX lpfnRasAdminAcceptEndpointChangeEx; PMPRADMINACCEPTREAUTHENTICATIONEX lpfnRasAdminAcceptReauthenticationEx; PMPRADMINCONNECTIONHANGUPNOTIFICATIONEX lpfnRasAdminConnectionHangupNotificationEx; PMPRADMINRASVALIDATEPREAUTHENTICATEDCONNECTIONEX lpfnRASValidatePreAuthenticatedConnectionEx; } MPRAPI_ADMIN_DLL_CALLBACKS;
typedef MPRAPI_ADMIN_DLL_CALLBACKS *PMPRAPI_ADMIN_DLL_CALLBACKS;
DWORD APIENTRY MprAdminBufferFree( LPVOID );
DWORD APIENTRY MprAdminConnectionClearStatus( RAS_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminConnectionEnum( RAS_SERVER_HANDLE, DWORD, LPBYTE *, DWORD, LPDWORD, LPDWORD, LPDWORD );
DWORD APIENTRY MprAdminConnectionGetInfo( RAS_SERVER_HANDLE, DWORD, HANDLE, LPBYTE * );
DWORD APIENTRY MprAdminGetErrorString( DWORD, LPWSTR * );
DWORD APIENTRY MprAdminGetPDCServer( const WCHAR *, const WCHAR *, LPWSTR );
DWORD APIENTRY MprAdminInterfaceConnect( MPR_SERVER_HANDLE, HANDLE, HANDLE, BOOL );
DWORD APIENTRY MprAdminInterfaceCreate( MPR_SERVER_HANDLE, DWORD, LPBYTE, HANDLE * );
DWORD APIENTRY MprAdminInterfaceDelete( MPR_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminInterfaceDisconnect( MPR_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminInterfaceGetCredentials( LPWSTR, LPWSTR, LPWSTR, LPWSTR, LPWSTR );
DWORD APIENTRY MprAdminInterfaceGetHandle( MPR_SERVER_HANDLE, LPWSTR, HANDLE *, BOOL );
DWORD APIENTRY MprAdminInterfaceGetInfo( MPR_SERVER_HANDLE, HANDLE, DWORD, LPBYTE * );
DWORD APIENTRY MprAdminInterfaceQueryUpdateResult( MPR_SERVER_HANDLE, HANDLE, DWORD, LPDWORD );
DWORD APIENTRY MprAdminInterfaceSetCredentials( LPWSTR, LPWSTR, LPWSTR, LPWSTR, LPWSTR );
DWORD APIENTRY MprAdminInterfaceSetInfo( MPR_SERVER_HANDLE, HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprAdminInterfaceTransportAdd( MPR_SERVER_HANDLE, HANDLE, DWORD, LPBYTE, DWORD );
DWORD APIENTRY MprAdminInterfaceTransportGetInfo( MPR_SERVER_HANDLE, HANDLE, DWORD, LPBYTE *, LPDWORD );
DWORD APIENTRY MprAdminInterfaceTransportRemove( MPR_SERVER_HANDLE, HANDLE, DWORD );
DWORD APIENTRY MprAdminInterfaceTransportSetInfo( MPR_SERVER_HANDLE, HANDLE, DWORD, LPBYTE, DWORD );
DWORD APIENTRY MprAdminInterfaceUpdatePhonebookInfo( MPR_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminInterfaceUpdateRoutes( MPR_SERVER_HANDLE, HANDLE, DWORD, HANDLE );
BOOL APIENTRY MprAdminIsServiceRunning( LPWSTR );
DWORD APIENTRY MprAdminMIBBufferFree( LPVOID );
DWORD APIENTRY MprAdminMIBEntryCreate( MIB_SERVER_HANDLE, DWORD, DWORD, LPVOID, DWORD );
DWORD APIENTRY MprAdminMIBEntryDelete( MIB_SERVER_HANDLE, DWORD, DWORD, LPVOID, DWORD );
DWORD APIENTRY MprAdminMIBEntryGet( MIB_SERVER_HANDLE, DWORD, DWORD, LPVOID, DWORD, LPVOID *, LPDWORD );
DWORD APIENTRY MprAdminMIBEntryGetFirst( MIB_SERVER_HANDLE, DWORD, DWORD, LPVOID, DWORD, LPVOID *, LPDWORD );
DWORD APIENTRY MprAdminMIBEntryGetNext( MIB_SERVER_HANDLE, DWORD, DWORD, LPVOID, DWORD, LPVOID *, LPDWORD );
DWORD APIENTRY MprAdminMIBEntrySet( MIB_SERVER_HANDLE, DWORD, DWORD, LPVOID, DWORD );
DWORD APIENTRY MprAdminMIBServerConnect( LPWSTR, MIB_SERVER_HANDLE * );
VOID APIENTRY MprAdminMIBServerDisconnect( MIB_SERVER_HANDLE );
DWORD APIENTRY MprAdminPortClearStatus( RAS_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminPortDisconnect( RAS_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminPortEnum( RAS_SERVER_HANDLE, DWORD, HANDLE, LPBYTE *, DWORD, LPDWORD, LPDWORD, LPDWORD );
DWORD APIENTRY MprAdminPortGetInfo( RAS_SERVER_HANDLE, DWORD, HANDLE, LPBYTE * );
DWORD APIENTRY MprAdminPortReset( RAS_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminServerConnect( LPWSTR, MPR_SERVER_HANDLE * );
VOID APIENTRY MprAdminServerDisconnect( MPR_SERVER_HANDLE );
DWORD APIENTRY MprAdminServerGetInfo( MPR_SERVER_HANDLE, DWORD, LPBYTE * );
DWORD APIENTRY MprAdminTransportGetInfo( MPR_SERVER_HANDLE, DWORD, LPBYTE *, LPDWORD, LPBYTE *, LPDWORD );
DWORD APIENTRY MprAdminTransportSetInfo( MPR_SERVER_HANDLE, DWORD, LPBYTE, DWORD, LPBYTE, DWORD );
DWORD APIENTRY MprAdminUserGetInfo( const WCHAR *, const WCHAR *, DWORD, LPBYTE );
DWORD APIENTRY MprAdminUserSetInfo( const WCHAR *, const WCHAR *, DWORD, const LPBYTE );
DWORD APIENTRY MprConfigGetFriendlyName( HANDLE, PWCHAR, PWCHAR, DWORD );
DWORD APIENTRY MprConfigGetGuidName( HANDLE, PWCHAR, PWCHAR, DWORD );
DWORD APIENTRY MprConfigInterfaceCreate( HANDLE, DWORD, LPBYTE, HANDLE * );
DWORD APIENTRY MprConfigInterfaceDelete( HANDLE, HANDLE );
DWORD APIENTRY MprConfigInterfaceEnum( HANDLE, DWORD, LPBYTE *, DWORD, LPDWORD, LPDWORD, LPDWORD );
DWORD APIENTRY MprConfigInterfaceGetHandle( HANDLE, LPWSTR, HANDLE * );
DWORD APIENTRY MprConfigInterfaceGetInfo( HANDLE, HANDLE, DWORD, LPBYTE *, LPDWORD );
DWORD APIENTRY MprConfigInterfaceSetInfo( HANDLE, HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprConfigInterfaceTransportAdd( HANDLE, HANDLE, DWORD, LPWSTR, LPBYTE, DWORD, HANDLE * );
DWORD APIENTRY MprConfigInterfaceTransportEnum( HANDLE, HANDLE, DWORD, LPBYTE *, DWORD, LPDWORD, LPDWORD, LPDWORD );
DWORD APIENTRY MprConfigInterfaceTransportGetHandle( HANDLE, HANDLE, DWORD, HANDLE * );
DWORD APIENTRY MprConfigInterfaceTransportGetInfo( HANDLE, HANDLE, HANDLE, LPBYTE *, LPDWORD );
DWORD APIENTRY MprConfigInterfaceTransportRemove( HANDLE, HANDLE, HANDLE );
DWORD APIENTRY MprConfigInterfaceTransportSetInfo( HANDLE, HANDLE, HANDLE, LPBYTE, DWORD );
DWORD APIENTRY MprConfigServerBackup( HANDLE, LPWSTR );
DWORD APIENTRY MprConfigServerConnect( LPWSTR, HANDLE * );
VOID APIENTRY MprConfigServerDisconnect( HANDLE );
DWORD APIENTRY MprConfigServerFree( LPVOID );
DWORD APIENTRY MprConfigServerGetInfo( HANDLE, DWORD, LPBYTE * );
DWORD APIENTRY MprConfigServerInstall( DWORD, PVOID );
DWORD APIENTRY MprConfigServerRefresh( HANDLE );
DWORD APIENTRY MprConfigServerRestore( HANDLE, LPWSTR );
DWORD APIENTRY MprConfigTransportCreate( HANDLE, DWORD, LPWSTR, LPBYTE, DWORD, LPBYTE, DWORD, LPWSTR, HANDLE * );
DWORD APIENTRY MprConfigTransportDelete( HANDLE, HANDLE );
DWORD APIENTRY MprConfigTransportEnum( HANDLE, DWORD, LPBYTE *, DWORD, LPDWORD, LPDWORD, LPDWORD );
DWORD APIENTRY MprConfigTransportGetHandle( HANDLE, DWORD, HANDLE * );
DWORD APIENTRY MprConfigTransportGetInfo( HANDLE, HANDLE, LPBYTE *, LPDWORD, LPBYTE *, LPDWORD, LPWSTR * );
DWORD APIENTRY MprConfigTransportSetInfo( HANDLE, HANDLE, LPBYTE, DWORD, LPBYTE, DWORD, LPWSTR );
DWORD APIENTRY MprInfoBlockAdd( LPVOID, DWORD, DWORD, DWORD, LPBYTE, LPVOID * );
DWORD APIENTRY MprInfoBlockFind( LPVOID, DWORD, LPDWORD, LPDWORD, LPBYTE * );
DWORD APIENTRY MprInfoBlockQuerySize( LPVOID );
DWORD APIENTRY MprInfoBlockRemove( LPVOID, DWORD, LPVOID * );
DWORD APIENTRY MprInfoBlockSet( LPVOID, DWORD, DWORD, DWORD, LPBYTE, LPVOID * );
DWORD APIENTRY MprInfoCreate( DWORD, LPVOID * );
DWORD APIENTRY MprInfoDelete( LPVOID );
DWORD APIENTRY MprInfoDuplicate( LPVOID, LPVOID * );
DWORD APIENTRY MprInfoRemoveAll( LPVOID, LPVOID * );
DWORD APIENTRY MprSetupIpInIpInterfaceFriendlyNameCreate( PWCHAR, PMPR_IPINIP_INTERFACE_0 );
DWORD APIENTRY MprSetupIpInIpInterfaceFriendlyNameDelete( PWCHAR, GUID * );
DWORD APIENTRY MprSetupIpInIpInterfaceFriendlyNameEnum( PWCHAR, LPBYTE *, LPDWORD );
DWORD APIENTRY MprSetupIpInIpInterfaceFriendlyNameFree( LPVOID );
DWORD APIENTRY MprAdminDeregisterConnectionNotification( MPR_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminDeviceEnum( MPR_SERVER_HANDLE, DWORD, LPBYTE *, LPDWORD );
DWORD APIENTRY MprAdminInterfaceDeviceGetInfo( MPR_SERVER_HANDLE, HANDLE, DWORD, DWORD, LPBYTE * );
DWORD APIENTRY MprAdminInterfaceDeviceSetInfo( MPR_SERVER_HANDLE, HANDLE, DWORD, DWORD, LPBYTE );
DWORD APIENTRY MprAdminInterfaceGetCredentialsEx( MPR_SERVER_HANDLE, HANDLE, DWORD, LPBYTE * );
DWORD APIENTRY MprAdminInterfaceSetCredentialsEx( MPR_SERVER_HANDLE, HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprAdminRegisterConnectionNotification( MPR_SERVER_HANDLE, HANDLE );
DWORD APIENTRY MprAdminSendUserMessage( MPR_SERVER_HANDLE, HANDLE, LPWSTR );
DWORD APIENTRY MprAdminTransportCreate( MPR_SERVER_HANDLE, DWORD, LPWSTR, LPBYTE, DWORD, LPBYTE, DWORD, LPWSTR );
DWORD APIENTRY MprAdminConnectionRemoveQuarantine( HANDLE, HANDLE, BOOL );
DWORD APIENTRY MprAdminEstablishDomainRasServer( PWCHAR, PWCHAR, BOOL );
DWORD APIENTRY MprAdminIsDomainRasServer( PWCHAR, PWCHAR, PBOOL );
DWORD APIENTRY MprAdminServerGetCredentials( MPR_SERVER_HANDLE, DWORD, LPBYTE * );
DWORD APIENTRY MprAdminServerSetCredentials( MPR_SERVER_HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprAdminServerSetInfo( MPR_SERVER_HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprConfigServerSetInfo( MPR_SERVER_HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprConfigFilterGetInfo( HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprConfigFilterSetInfo( HANDLE, DWORD, LPBYTE );
DWORD APIENTRY MprAdminConnectionEnumEx( RAS_SERVER_HANDLE, PMPRAPI_OBJECT_HEADER, DWORD, LPDWORD, LPDWORD, PRAS_CONNECTION_EX *, LPDWORD );
DWORD APIENTRY MprAdminConnectionGetInfoEx( RAS_SERVER_HANDLE, HANDLE, PRAS_CONNECTION_EX );
DWORD APIENTRY MprAdminIsServiceInitialized( LPWSTR, BOOL * );
DWORD APIENTRY MprAdminServerGetInfoEx( MPR_SERVER_HANDLE, MPR_SERVER_EX * );
DWORD APIENTRY MprAdminServerSetInfoEx( MPR_SERVER_HANDLE, MPR_SERVER_SET_CONFIG_EX * );
DWORD APIENTRY MprAdminUpdateConnection( RAS_SERVER_HANDLE, HANDLE, PRAS_UPDATE_CONNECTION );
DWORD APIENTRY MprConfigServerGetInfoEx( HANDLE, MPR_SERVER_EX * );
DWORD APIENTRY MprConfigServerSetInfoEx( HANDLE, MPR_SERVER_SET_CONFIG_EX * );
BOOL APIENTRY MprAdminAcceptNewConnection( RAS_CONNECTION_0 *, RAS_CONNECTION_1 * );
BOOL APIENTRY MprAdminAcceptNewLink( RAS_PORT_0 *, RAS_PORT_1 * );
VOID APIENTRY MprAdminConnectionHangupNotification( RAS_CONNECTION_0 *, RAS_CONNECTION_1 * );
DWORD APIENTRY MprAdminGetIpAddressForUser( WCHAR *, WCHAR *, DWORD *, BOOL * );
VOID APIENTRY MprAdminLinkHangupNotification( RAS_PORT_0 *, RAS_PORT_1 * );
VOID APIENTRY MprAdminReleaseIpAddress( WCHAR *, WCHAR *, DWORD * );
BOOL APIENTRY MprAdminAcceptNewConnection2( RAS_CONNECTION_0 *, RAS_CONNECTION_1 *, RAS_CONNECTION_2 * );
VOID APIENTRY MprAdminConnectionHangupNotification2( RAS_CONNECTION_0 *, RAS_CONNECTION_1 *, RAS_CONNECTION_2 * );
DWORD APIENTRY MprAdminInitializeDll( VOID );
DWORD APIENTRY MprAdminTerminateDll( VOID );
BOOL APIENTRY MprAdminAcceptNewConnection3( RAS_CONNECTION_0 *, RAS_CONNECTION_1 *, RAS_CONNECTION_2 *, RAS_CONNECTION_3 * );
BOOL APIENTRY MprAdminAcceptReauthentication( RAS_CONNECTION_0 *, RAS_CONNECTION_1 *, RAS_CONNECTION_2 *, RAS_CONNECTION_3 * );
VOID APIENTRY MprAdminConnectionHangupNotification3( RAS_CONNECTION_0 *, RAS_CONNECTION_1 *, RAS_CONNECTION_2 *, RAS_CONNECTION_3 * );
DWORD APIENTRY MprAdminGetIpv6AddressForUser( WCHAR *, WCHAR *, IN6_ADDR *, BOOL * );
VOID APIENTRY MprAdminReleaseIpv6AddressForUser( WCHAR *, WCHAR *, IN6_ADDR * );
BOOL APIENTRY MprAdminAcceptNewConnectionEx( RAS_CONNECTION_EX * );
BOOL APIENTRY MprAdminAcceptReauthenticationEx( RAS_CONNECTION_EX * );
void APIENTRY MprAdminConnectionHangupNotificationEx( RAS_CONNECTION_EX * );
DWORD APIENTRY MprAdminInitializeDllEx( PMPRAPI_ADMIN_DLL_CALLBACKS );
