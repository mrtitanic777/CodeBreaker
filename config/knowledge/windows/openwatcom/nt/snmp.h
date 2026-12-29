/* snmp.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define SNMP_ERRORSTATUS_NOERROR 0
#define SNMP_ERRORSTATUS_TOOBIG 1
#define SNMP_ERRORSTATUS_NOSUCHNAME 2
#define SNMP_ERRORSTATUS_BADVALUE 3
#define SNMP_ERRORSTATUS_READONLY 4
#define SNMP_ERRORSTATUS_GENERR 5
#define SNMP_ERRORSTATUS_NOACCESS 6
#define SNMP_ERRORSTATUS_WRONGTYPE 7
#define SNMP_ERRORSTATUS_WRONGLENGTH 8
#define SNMP_ERRORSTATUS_WRONGENCODING 9
#define SNMP_ERRORSTATUS_WRONGVALUE 10
#define SNMP_ERRORSTATUS_NOCREATION 11
#define SNMP_ERRORSTATUS_INCONSISTENTVALUE 12
#define SNMP_ERRORSTATUS_RESOURCEUNAVAILABLE 13
#define SNMP_ERRORSTATUS_COMMITFAILED 14
#define SNMP_ERRORSTATUS_UNDOFAILED 15
#define SNMP_ERRORSTATUS_AUTHORIZATIONERROR 16
#define SNMP_ERRORSTATUS_NOTWRITABLE 17
#define SNMP_ERRORSTATUS_INCONSISTENTNAME 18
#define SNMP_GENERICTRAP_COLDSTART 0
#define SNMP_GENERICTRAP_WARMSTART 1
#define SNMP_GENERICTRAP_LINKDOWN 2
#define SNMP_GENERICTRAP_LINKUP 3
#define SNMP_GENERICTRAP_AUTHFAILURE 4
#define SNMP_GENERICTRAP_EGPNEIGHLOSS 5
#define SNMP_GENERICTRAP_ENTERSPECIFIC 6
#define SNMP_ACCESS_NONE 0
#define SNMP_ACCESS_NOTIFY 1
#define SNMP_ACCESS_READ_ONLY 2
#define SNMP_ACCESS_READ_WRITE 3
#define SNMP_ACCESS_READ_CREATE 4
#define SNMP_LOG_SILENT 0x00000000
#define SNMP_LOG_FATAL 0x00000001
#define SNMP_LOG_ERROR 0x00000002
#define SNMP_LOG_WARNING 0x00000003
#define SNMP_LOG_TRACE 0x00000004
#define SNMP_LOG_VERBOSE 0x00000005
#define SNMP_OUTPUT_TO_CONSOLE 0x00000001
#define SNMP_OUTPUT_TO_LOGFILE 0x00000002
#define SNMP_OUTPUT_TO_EVENTLOG 0x00000004
#define SNMP_OUTPUT_TO_DEBUGGER 0x00000008
#define DEFAULT_SNMP_PORT_UDP 161
#define DEFAULT_SNMP_PORT_IPX 36879
#define DEFAULT_SNMPTRAP_PORT_UDP 162
#define DEFAULT_SNMPTRAP_PORT_IPX 36880
#define SNMP_MAX_OID_LEN 128
#define SNMP_MEM_ALLOC_ERROR 1
#define SNMP_BERAPI_INVALID_LENGTH 10
#define SNMP_BERAPI_INVALID_TAG 11
#define SNMP_BERAPI_OVERFLOW 12
#define SNMP_BERAPI_SHORT_BUFFER 13
#define SNMP_BERAPI_INVALID_OBJELEM 14
#define SNMP_PDUAPI_UNRECOGNIZED_PDU 20
#define SNMP_PDUAPI_INVALID_ES 21
#define SNMP_PDUAPI_INVALID_GT 22
#define SNMP_AUTHAPI_INVALID_VERSION 30
#define SNMP_AUTHAPI_INVALID_MSG_TYPE 31
#define SNMP_AUTHAPI_TRIV_AUTH_FAILED 32
#pragma pack( __push, 4 )
typedef struct { BYTE *stream; UINT length; BOOL dynamic; } AsnOctetString;
typedef struct { UINT idLength; UINT *ids; } AsnObjectIdentifier;
typedef struct { BYTE asnType; union { AsnInteger32 number; AsnUnsigned32 unsigned32; AsnCounter64 counter64; AsnOctetString string; AsnBits bits; AsnObjectIdentifier object; AsnSequence sequence; AsnIPAddress address; AsnCounter32 counter; AsnGauge32 gauge; AsnTimeticks ticks; AsnOpaque arbitrary; } asnValue; } AsnAny;
typedef struct { AsnObjectName name; AsnObjectSyntax value; } SnmpVarBind;
typedef struct { SnmpVarBind *list; UINT len; } SnmpVarBindList;
#pragma pack( __pop )
VOID SNMP_FUNC_TYPE SnmpExtensionClose();
BOOL SNMP_FUNC_TYPE SnmpExtensionInit( DWORD, HANDLE *, AsnObjectIdentifier * );
BOOL SNMP_FUNC_TYPE SnmpExtensionInitEx( AsnObjectIdentifier * );
BOOL SNMP_FUNC_TYPE SnmpExtensionMonitor( LPVOID );
BOOL SNMP_FUNC_TYPE SnmpExtensionQuery( BYTE, SnmpVarBindList *, AsnInteger32 *, AsnInteger32 * );
BOOL SNMP_FUNC_TYPE SnmpExtensionQueryEx( UINT, UINT, SnmpVarBindList *, AsnOctetString *, AsnInteger32 *, AsnInteger32 * );
BOOL SNMP_FUNC_TYPE SnmpExtensionTrap( AsnObjectIdentifier *, AsnInteger32 *, AsnInteger32 *, AsnTimeticks *, SnmpVarBindList * );
DWORD SNMP_FUNC_TYPE SnmpSvcGetUptime();
VOID SNMP_FUNC_TYPE SnmpSvcSetLogLevel( INT );
VOID SNMP_FUNC_TYPE SnmpSvcSetLogType( INT );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilAsnAnyCpy( AsnAny *, AsnAny * );
VOID SNMP_FUNC_TYPE SnmpUtilAsnAnyFree( AsnAny * );
VOID SNMP_FUNC_TYPE SnmpUtilDbgPrint( INT, LPSTR, ... );
LPSTR SNMP_FUNC_TYPE SnmpUtilIdsToA( UINT *, UINT );
LPVOID SNMP_FUNC_TYPE SnmpUtilMemAlloc( UINT );
VOID SNMP_FUNC_TYPE SnmpUtilMemFree( LPVOID );
LPVOID SNMP_FUNC_TYPE SnmpUtilMemReAlloc( LPVOID, UINT );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilOctetsCmp( AsnOctetString *, AsnOctetString * );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilOctetsNCmp( AsnOctetString *, AsnOctetString *, UINT );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilOctetsCpy( AsnOctetString *, AsnOctetString * );
VOID SNMP_FUNC_TYPE SnmpUtilOctetsFree( AsnOctetString * );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilOidAppend( AsnObjectIdentifier *, AsnObjectIdentifier * );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilOidCmp( AsnObjectIdentifier *, AsnObjectIdentifier * );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilOidCpy( AsnObjectIdentifier *, AsnObjectIdentifier * );
VOID SNMP_FUNC_TYPE SnmpUtilOidFree( AsnObjectIdentifier * );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilOidNCmp( AsnObjectIdentifier *, AsnObjectIdentifier *, UINT );
LPSTR SNMP_FUNC_TYPE SnmpUtilOidToA( AsnObjectIdentifier * );
VOID SNMP_FUNC_TYPE SnmpUtilPrintAsnAny( AsnAny * );
VOID SNMP_FUNC_TYPE SnmpUtilPrintOid( AsnObjectIdentifier * );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilVarBindCpy( SnmpVarBind *, SnmpVarBind * );
VOID SNMP_FUNC_TYPE SnmpUtilVarBindFree( SnmpVarBind * );
SNMPAPI SNMP_FUNC_TYPE SnmpUtilVarBindListCpy( SnmpVarBindList *, SnmpVarBindList * );
VOID SNMP_FUNC_TYPE SnmpUtilVarBindListFree( SnmpVarBindList * );
