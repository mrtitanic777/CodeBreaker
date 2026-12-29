/* naptypes.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef struct tagCountedString { UINT16 length; WCHAR *string; } CountedString;
typedef struct tagIsolationInfo { IsolationState isolationState; ProbationTime probEndTime; CountedString failureUrl; } IsolationInfo;
typedef struct tagIsolationInfoEx { IsolationState isolationState; ExtendedIsolationState extendedIsolationState; ProbationTime probEndTime; CountedString failureUrl; } IsolationInfoEx;
typedef struct tagFailureCategoryMapping { BOOL mappingCompliance[failureCategoryCount]; } FailureCategoryMapping;
typedef struct tagCorrelationId { GUID connId; FILETIME timeStamp; } CorrelationId;
typedef struct tagResultCodes { UINT16 count; HRESULT *results; } ResultCodes;
typedef struct tagIpv4Address { BYTE addr[4]; } Ipv4Address;
typedef struct tagIpv6Address { BYTE addr[16]; } Ipv6Address;
typedef struct tagFixupInfo { FixupState state; Percentage percentage; ResultCodes resultCodes; MessageId fixupMsgId; } FixupInfo;
typedef struct tagSystemHealthAgentState { SystemHealthEntityId id; ResultCodes shaResultCodes; FailureCategory failureCategory; FixupInfo fixupInfo; } SystemHealthAgentState;
typedef struct tagSoHAttribute { UINT16 type; UINT16 size; BYTE *value; } SoHAttribute;
typedef struct tagSoH { UINT16 count; SoHAttribute *attributes; } SoH;
typedef struct tagNetworkSoH { UINT16 size; BYTE *data; } NetworkSoH;
typedef struct tagPrivateData { UINT16 size; BYTE *data; } PrivateData;
typedef struct tagNapComponentRegistrationInfo { NapComponentId id; CountedString friendlyName; CountedString description; CountedString version; CountedString vendorName; CLSID infoClsid; CLSID configClsid; FILETIME registrationDate; UINT32 componentType; } NapComponentRegistrationInfo;
