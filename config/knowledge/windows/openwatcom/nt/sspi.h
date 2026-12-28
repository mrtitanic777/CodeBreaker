/* sspi.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef SEC_WCHAR *SECURITY_PSTR;
typedef CONST SEC_WCHAR *SECURITY_PCSTR;
typedef SEC_CHAR *SECURITY_PSTR;
typedef CONST SEC_CHAR *SECURITY_PCSTR;
typedef LARGE_INTEGER *PSECURITY_INTEGER;
typedef SECURITY_INTEGER *PTimeStamp;
#define SEC_WINNT_AUTH_IDENTITY_ANSI 0x00000001L
#define SEC_WINNT_AUTH_IDENTITY_UNICODE 0x00000002L
typedef struct _SEC_WINNT_AUTH_IDENTITY_A { unsigned char *User; unsigned long UserLength; unsigned char *Domain; unsigned long DomainLength; unsigned char *Password; unsigned long PasswordLength; unsigned long Flags; } SEC_WINNT_AUTH_IDENTITY_A;
typedef SEC_WINNT_AUTH_IDENTITY_A *PSEC_WINNT_AUTH_IDENTITY_A;
typedef struct _SEC_WINNT_AUTH_IDENTITY_W { unsigned short *User; unsigned long UserLength; unsigned short *Domain; unsigned long DomainLength; unsigned short *Password; unsigned long PasswordLength; unsigned long Flags; } SEC_WINNT_AUTH_IDENTITY_W;
typedef SEC_WINNT_AUTH_IDENTITY_W *PSEC_WINNT_AUTH_IDENTITY_W;
#define SEC_DELETED_HANDLE ((ULONG_PTR)-2)
#define SECPKG_FLAG_INTEGRITY 0x00000001L
#define SECPKG_FLAG_PRIVACY 0x00000002L
#define SECPKG_FLAG_TOKEN_ONLY 0x00000004L
#define SECPKG_FLAG_DATAGRAM 0x00000008L
#define SECPKG_FLAG_CONNECTION 0x00000010L
#define SECPKG_FLAG_MULTI_REQUIRED 0x00000020L
#define SECPKG_FLAG_CLIENT_ONLY 0x00000040L
#define SECPKG_FLAG_EXTENDED_ERROR 0x00000080L
#define SECPKG_FLAG_IMPERSONATION 0x00000100L
#define SECPKG_FLAG_ACCEPT_WIN32_NAME 0x00000200L
#define SECPKG_FLAG_STREAM 0x00000400L
#define SECPKG_FLAG_NEGOTIABLE 0x00000800L
#define SECPKG_FLAG_GSS_COMPATIBLE 0x00001000L
#define SECPKG_FLAG_LOGON 0x00002000L
#define SECPKG_FLAG_ASCII_BUFFERS 0x00004000L
#define SECPKG_FLAG_FRAGMENT 0x00008000L
#define SECPKG_FLAG_MUTUAL_AUTH 0x00010000L
#define SECPKG_FLAG_DELEGATION 0x00020000L
#define SECPKG_FLAG_READONLY_WITH_CHECKSUM 0x00040000L
#define SECPKG_FLAG_RESTRICTED_TOKENS 0x00080000L
#define SECPKG_FLAG_NEGO_EXTENDER 0x00100000L
#define SECPKG_FLAG_NEGOTIABLE2 0x00200000L
#define SECPKG_ID_NONE 0xFFFF
#define SECBUFFER_VERSION 0L
#define SECBUFFER_EMPTY 0L
#define SECBUFFER_DATA 1L
#define SECBUFFER_TOKEN 2L
#define SECBUFFER_PKG_PARAMS 3L
#define SECBUFFER_MISSING 4L
#define SECBUFFER_EXTRA 5L
#define SECBUFFER_STREAM_TRAILER 6L
#define SECBUFFER_STREAM_HEADER 7L
#define SECBUFFER_NEGOTIATION_INFO 8L
#define SECBUFFER_PADDING 9L
#define SECBUFFER_STREAM 10L
#define SECBUFFER_MECHLIST 11L
#define SECBUFFER_MECHLIST_SIGNATURE 12L
#define SECBUFFER_TARGET 13L
#define SECBUFFER_CHANNEL_BINDINGS 14L
#define SECBUFFER_CHANGE_PASS_RESPONSE 15L
#define SECBUFFER_TARGET_HOST 16L
#define SECBUFFER_ALERT 17L
#define SECBUFFER_ATTRMASK 0xF0000000L
#define SECBUFFER_READONLY 0x80000000L
#define SECBUFFER_READONLY_WITH_CHECKSUM 0x10000000L
#define SECURITY_NATIVE_DREP 0x00000010L
#define SECURITY_NETWORK_DREP 0x00000000L
#define SECPKG_CRED_INBOUND 0x00000001L
#define SECPKG_CRED_OUTBOUND 0x00000002L
#define SECPKG_CRED_BOTH 0x00000003L
#define SECPKG_CRED_DEFAULT 0x00000004L
#define SECPKG_CRED_RESERVED 0xF0000000L
#define SECPKG_CRED_AUTOLOGON_RESTRICTED 0x00000010L
#define SECPKG_CRED_PROCESS_POLICY_ONLY 0x00000020L
#define ISC_REQ_DELEGATE 0x00000001L
#define ISC_REQ_MUTUAL_AUTH 0x00000002L
#define ISC_REQ_REPLAY_DETECT 0x00000004L
#define ISC_REQ_SEQUENCE_DETECT 0x00000008L
#define ISC_REQ_CONFIDENTIALITY 0x00000010L
#define ISC_REQ_USE_SESSION_KEY 0x00000020L
#define ISC_REQ_PROMPT_FOR_CREDS 0x00000040L
#define ISC_REQ_USE_SUPPLIED_CREDS 0x00000080L
#define ISC_REQ_ALLOCATE_MEMORY 0x00000100L
#define ISC_REQ_USE_DCE_STYLE 0x00000200L
#define ISC_REQ_DATAGRAM 0x00000400L
#define ISC_REQ_CONNECTION 0x00000800L
#define ISC_REQ_CALL_LEVEL 0x00001000L
#define ISC_REQ_FRAGMENT_SUPPLIED 0x00002000L
#define ISC_REQ_EXTENDED_ERROR 0x00004000L
#define ISC_REQ_STREAM 0x00008000L
#define ISC_REQ_INTEGRITY 0x00010000L
#define ISC_REQ_IDENTIFY 0x00020000L
#define ISC_REQ_NULL_SESSION 0x00040000L
#define ISC_REQ_MANUAL_CRED_VALIDATION 0x00080000L
#define ISC_REQ_FRAGMENT_TO_FIT 0x00200000L
#define ISC_REQ_FORWARD_CREDENTIALS 0x00400000L
#define ISC_REQ_NO_INTEGRITY 0x00800000L
#define ISC_REQ_USE_HTTP_STYLE 0x01000000L
#define ISC_RET_DELEGATE 0x00000001L
#define ISC_RET_MUTUAL_AUTH 0x00000002L
#define ISC_RET_REPLAY_DETECT 0x00000004L
#define ISC_RET_SEQUENCE_DETECT 0x00000008L
#define ISC_RET_CONFIDENTIALITY 0x00000010L
#define ISC_RET_USE_SESSION_KEY 0x00000020L
#define ISC_RET_USED_COLLECTED_CREDS 0x00000040L
#define ISC_RET_USED_SUPPLIED_CREDS 0x00000080L
#define ISC_RET_ALLOCATED_MEMORY 0x00000100L
#define ISC_RET_USED_DCE_STYLE 0x00000200L
#define ISC_RET_DATAGRAM 0x00000400L
#define ISC_RET_CONNECTION 0x00000800L
#define ISC_RET_IMMEDIATE_RETURN 0x00001000L
#define ISC_RET_CALL_LEVEL 0x00002000L
#define ISC_RET_EXTENDED_ERROR 0x00004000L
#define ISC_RET_STREAM 0x00008000L
#define ISC_RET_INTEGRITY 0x00010000L
#define ISC_RET_IDENTIFY 0x00020000L
#define ISC_RET_NULL_SESSION 0x00040000L
#define ISC_RET_MANUAL_CRED_VALIDATION 0x00080000L
#define ISC_RET_FRAGMENT_ONLY 0x00200000L
#define ISC_RET_FORWARD_CREDENTIALS 0x00400000L
#define ISC_RET_USED_HTTP_STYLE 0x01000000L
#define ISC_RET_NO_ADDITIONAL_TOKEN 0x02000000L
#define ISC_RET_REAUTHENTICATION 0x08000000L
#define ASC_REQ_DELEGATE 0x00000001L
#define ASC_REQ_MUTUAL_AUTH 0x00000002L
#define ASC_REQ_REPLAY_DETECT 0x00000004L
#define ASC_REQ_SEQUENCE_DETECT 0x00000008L
#define ASC_REQ_CONFIDENTIALITY 0x00000010L
#define ASC_REQ_USE_SESSION_KEY 0x00000020L
#define ASC_REQ_ALLOCATE_MEMORY 0x00000100L
#define ASC_REQ_USE_DCE_STYLE 0x00000200L
#define ASC_REQ_DATAGRAM 0x00000400L
#define ASC_REQ_CONNECTION 0x00000800L
#define ASC_REQ_CALL_LEVEL 0x00001000L
#define ASC_REQ_FRAGMENT_SUPPLIED 0x00002000L
#define ASC_REQ_EXTENDED_ERROR 0x00008000L
#define ASC_REQ_STREAM 0x00010000L
#define ASC_REQ_INTEGRITY 0x00020000L
#define ASC_REQ_LICENSING 0x00040000L
#define ASC_REQ_IDENTIFY 0x00080000L
#define ASC_REQ_ALLOW_NULL_SESSION 0x00100000L
#define ASC_REQ_ALLOW_NON_USER_LOGONS 0x00200000L
#define ASC_REQ_ALLOW_CONTEXT_REPLAY 0x00400000L
#define ASC_REQ_FRAGMENT_TO_FIT 0x00800000L
#define ASC_REQ_NO_TOKEN 0x01000000L
#define ASC_REQ_PROXY_BINDINGS 0x04000000L
#define ASC_REQ_ALLOW_MISSING_BINDINGS 0x10000000L
#define ASC_RET_DELEGATE 0x00000001L
#define ASC_RET_MUTUAL_AUTH 0x00000002L
#define ASC_RET_REPLAY_DETECT 0x00000004L
#define ASC_RET_SEQUENCE_DETECT 0x00000008L
#define ASC_RET_CONFIDENTIALITY 0x00000010L
#define ASC_RET_USE_SESSION_KEY 0x00000020L
#define ASC_RET_ALLOCATED_MEMORY 0x00000100L
#define ASC_RET_USED_DCE_STYLE 0x00000200L
#define ASC_RET_DATAGRAM 0x00000400L
#define ASC_RET_CONNECTION 0x00000800L
#define ASC_RET_CALL_LEVEL 0x00002000L
#define ASC_RET_THIRD_LEG_FAILED 0x00004000L
#define ASC_RET_EXTENDED_ERROR 0x00008000L
#define ASC_RET_STREAM 0x00010000L
#define ASC_RET_INTEGRITY 0x00020000L
#define ASC_RET_LICENSING 0x00040000L
#define ASC_RET_IDENTIFY 0x00080000L
#define ASC_RET_NULL_SESSION 0x00100000L
#define ASC_RET_ALLOW_NON_USER_LOGONS 0x00200000L
#define ASC_RET_ALLOW_CONTEXT_REPLAY 0x00400000L
#define ASC_RET_FRAGMENT_ONLY 0x00800000L
#define ASC_RET_NO_TOKEN 0x01000000L
#define ASC_RET_NO_ADDITIONAL_TOKEN 0x02000000L
#define ASC_RET_NO_PROXY_BINDINGS 0x04000000L
#define ASC_RET_MISSING_BINDINGS 0x10000000L
#define SECPKG_CRED_ATTR_NAMES 1L
#define SECPKG_CRED_ATTR_SSI_PROVIDER 2L
#define SECPKG_ATTR_SIZES 0L
#define SECPKG_ATTR_NAMES 1L
#define SECPKG_ATTR_LIFESPAN 2L
#define SECPKG_ATTR_DCE_INFO 3L
#define SECPKG_ATTR_STREAM_SIZES 4L
#define SECPKG_ATTR_KEY_INFO 5L
#define SECPKG_ATTR_AUTHORITY 6L
#define SECPKG_ATTR_PROTO_INFO 7L
#define SECPKG_ATTR_PASSWORD_EXPIRY 8L
#define SECPKG_ATTR_SESSION_KEY 9L
#define SECPKG_ATTR_PACKAGE_INFO 10L
#define SECPKG_ATTR_USER_FLAGS 11L
#define SECPKG_ATTR_NEGOTIATION_INFO 12L
#define SECPKG_ATTR_NATIVE_NAMES 13L
#define SECPKG_ATTR_FLAGS 14L
#define SECPKG_ATTR_USE_VALIDATED 15L
#define SECPKG_ATTR_CREDENTIAL_NAME 16L
#define SECPKG_ATTR_TARGET_INFORMATION 17L
#define SECPKG_ATTR_ACCESS_TOKEN 18L
#define SECPKG_ATTR_TARGET 19L
#define SECPKG_ATTR_AUTHENTICATION_ID 20L
#define SECPKG_ATTR_LOGOFF_TIME 21L
#define SECPKG_ATTR_NEGO_KEYS 22L
#define SECPKG_ATTR_PROMPTING_NEEDED 24L
#define SECPKG_ATTR_UNIQUE_BINDINGS 25L
#define SECPKG_ATTR_ENDPOINT_BINDINGS 26L
#define SECPKG_ATTR_CLIENT_SPECIFIED_TARGET 27L
#define SECPKG_ATTR_LAST_CLIENT_TOKEN_STATUS 30L
#define SECPKG_ATTR_NEGO_PKG_INFO 31L
#define SECPKG_ATTR_NEGO_STATUS 32L
#define SECPKG_ATTR_CONTEXT_DELETED 33L
#define SECPKG_ATTR_SUBJECT_SECURITY_ATTRIBUTES 128L
#define SECPKG_ATTR_NEGO_INFO_FLAG_NO_KERBEROS 0x00000001L
#define SECPKG_ATTR_NEGO_INFO_FLAG_NO_NTLM 0x00000002L
#define SECPKG_NEGOTIATION_COMPLETE 0L
#define SECPKG_NEGOTIATION_OPTIMISTIC 1L
#define SECPKG_NEGOTIATION_IN_PROGRESS 2L
#define SECPKG_NEGOTIATION_DIRECT 3L
#define SECPKG_NEGOTIATION_TRY_MULTICRED 4L
#define SECPKG_CONTEXT_EXPORT_RESET_NEW 0x00000001L
#define SECPKG_CONTEXT_EXPORT_DELETE_OID 0x00000002L
#define SECPKG_CONTEXT_EXPORT_TO_KERNEL 0x00000004L
#define SECURITY_SUPPORT_PROVIDER_INTERFACE_VERSION 1L
#define SECURITY_SUPPORT_PROVIDER_INTERFACE_VERSION_2 2L
#define SECURITY_SUPPORT_PROVIDER_INTERFACE_VERSION_3 3L
#define SECURITY_SUPPORT_PROVIDER_INTERFACE_VERSION_4 4L
#define SASL_OPTION_SEND_SIZE 1L
#define SASL_OPTION_RECV_SIZE 2L
#define SASL_OPTION_AUTHZ_STRING 3L
#define SASL_OPTION_AUTHZ_PROCESSING 4L
#define SEC_WINNT_AUTH_IDENTITY_VERSION 0x00000200L
#define SEC_WINNT_AUTH_IDENTITY_VERSION_2 0x00000201L
#define SEC_WINNT_AUTH_IDENTITY_MARSHALLED 0x00000004L
#define SEC_WINNT_AUTH_IDENTITY_ONLY 0x00000008L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_PROCESS_ENCRYPTED 0x00000010L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_SYSTEM_PROTECTED 0x00000020L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_NULL_USER 0x00020000L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_NULL_DOMAIN 0x00040000L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_SSPIPFC_USE_MASK 0xFF000000L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_SSPIPFC_SAVE_CRED_BY_CALLER 0x80000000L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_SSPIPFC_SAVE_CRED_CHECKED 0x40000000L
#define SEC_WINNT_AUTH_IDENTITY_FLAGS_VALID_SSPIPFC_FLAGS (SEC_WINNT_AUTH_IDENTITY_FLAGS_SSPIPFC_SAVE_CRED_BY_CALLER | SEC_WINNT_AUTH_IDENTITY_FLAGS_SPPIPFC_SAVE_CRED_CHECKED)
#define SSPIPFC_SAVE_CRED_BY_CALLER 0x00000001L
#define SECPKG_OPTIONS_TYPE_UNKNOWN 0L
#define SECPKG_OPTIONS_TYPE_LSA 1L
#define SECPKG_OPTIONS_TYPE_SSPI 2L
#define SECPKG_OPTIONS_PERMANENT 0x00000001L
typedef struct _SecHandle { ULONG_PTR dwLower; ULONG_PTR dwUpper; } SecHandle;
typedef SecHandle *PSecHandle;
typedef struct _SECURITY_STRING { unsigned short Length; unsigned short MaximumLength; unsigned short *Buffer; } SECURITY_STRING;
typedef SECURITY_STRING *PSECURITY_STRING;
typedef struct _SecPkgInfoA { unsigned long fCapabilities; unsigned short wVersion; unsigned short wRPCID; unsigned long cbMaxToken; SEC_CHAR *Name; SEC_CHAR *Comment; } SecPkgInfoA;
typedef SecPkgInfoA *PSecPkgInfoA;
typedef struct _SecPkgInfoW { unsigned long fCapabilities; unsigned short wVersion; unsigned short wRPCID; unsigned long cbMaxToken; SEC_WCHAR *Name; SEC_WCHAR *Comment; } SecPkgInfoW;
typedef SecPkgInfoW *PSecPkgInfoW;
typedef struct _SecBuffer { unsigned long cbBuffer; unsigned long BufferType; void *pvBuffer; } SecBuffer;
typedef SecBuffer *PSecBuffer;
typedef struct _SecBufferDesc { unsigned long ulVersion; unsigned long cBuffers; PSecBuffer pBuffers; } SecBufferDesc;
typedef SecBufferDesc *PSecBufferDesc;
typedef struct _SEC_NEGOTIATION_INFO { unsigned long Size; unsigned long NameLength; SEC_WCHAR *Name; void *Reserved; } SEC_NEGOTIATION_INFO;
typedef SEC_NEGOTIATION_INFO *PSEC_NEGOTIATION_INFO;
typedef struct _SEC_CHANNEL_BINDINGS { unsigned long dwInitiatorAddrType; unsigned long cbInitiatorLength; unsigned long dwInitiatorOffset; unsigned long dwAcceptorAddrType; unsigned long cbAcceptorLength; unsigned long dwAcceptorOffset; unsigned long cbApplicationDataLength; unsigned long dwApplicationDataOffset; } SEC_CHANNEL_BINDINGS;
typedef SEC_CHANNEL_BINDINGS *PSEC_CHANNEL_BINDINGS;
typedef struct _SecPkgCredentials_NamesA { SEC_CHAR *sUserName; } SecPkgCredentials_NamesA;
typedef SecPkgCredentials_NamesA *PSecPkgCredentials_NamesA;
typedef struct _SecPkgCredentials_NamesW { SEC_WCHAR *sUserName; } SecPkgCredentials_NamesW;
typedef SecPkgCredentials_NamesW *PSecPkgCredentials_NamesW;
typedef struct _SecPkgCredentials_SSIProviderA { SEC_CHAR *sProviderName; unsigned long ProviderInfoLength; char *ProviderInfo; } SecPkgCredentials_SSIProviderA;
typedef SecPkgCredentials_SSIProviderA *PSecPkgCredentials_SSIProviderA;
typedef struct _SecPkgCredentials_SSIProviderW { SEC_WCHAR *sProviderName; unsigned long ProviderInfoLength; char *ProviderInfo; } SecPkgCredentials_SSIProviderW;
typedef SecPkgCredentials_SSIProviderW *PSecPkgCredentials_SSIProviderW;
typedef struct _SecPkgContext_SubjectAttributes { void *AttributeInfo; } SecPkgContext_SubjectAttributes;
typedef SecPkgContext_SubjectAttributes *PSecPkgContext_SubjectAttributes;
typedef SECPKG_CRED_CLASS *PSECPKG_CRED_CLASS;
typedef struct _SecPkgContext_CredInfo { SECPKG_CRED_CLASS CredClass; unsigned long IsPromptingNeeded; } SecPkgContext_CredInfo;
typedef SecPkgContext_CredInfo *PSecPkgContext_CredInfo;
typedef struct _SecPkgContext_NegoPackageInfo { unsigned long PackageMask; } SecPkgContext_NegoPackageInfo;
typedef SecPkgContext_NegoPackageInfo *PSecPkgContext_NegoPackageInfo;
typedef struct _SecPkgContext_NegoStatus { unsigned long LastStatus; } SecPkgContext_NegoStatus;
typedef SecPkgContext_NegoStatus *PSecPkgContext_NegoStatus;
typedef struct _SecPkgContext_Sizes { unsigned long cbMaxToken; unsigned long cbMaxSignature; unsigned long cbBlockSize; unsigned long cbSecurityTrailer; } SecPkgContext_Sizes;
typedef SecPkgContext_Sizes *PSecPkgContext_Sizes;
typedef struct _SecPkgContext_StreamSizes { unsigned long cbHeader; unsigned long cbTrailer; unsigned long cbMaximumMessage; unsigned long cBuffers; unsigned long cbBlockSize; } SecPkgContext_StreamSizes;
typedef SecPkgContext_StreamSizes *PSecPkgContext_StreamSizes;
typedef struct _SecPkgContext_NamesA { SEC_CHAR *sUserName; } SecPkgContext_NamesA;
typedef SecPkgContext_NamesA *PSecPkgContext_NamesA;
typedef struct _SecPkgContext_NamesW { SEC_WCHAR *sUserName; } SecPkgContext_NamesW;
typedef SecPkgContext_NamesW *PSecPkgContext_NamesW;
typedef SECPKG_ATTR_LCT_STATUS *PSECPKG_ATTR_LCT_STATUS;
typedef struct _SecPkgContext_LastClientTokenStatus { SECPKG_ATTR_LCT_STATUS LastClientTokenStatus; } SecPkgContext_LastClientTokenStatus;
typedef SecPkgContext_LastClientTokenStatus *PSecPkgContext_LastClientTokenStatus;
typedef struct _SecPkgContext_Lifespan { TimeStamp tsStart; TimeStamp tsExpiry; } SecPkgContext_Lifespan;
typedef SecPkgContext_Lifespan *PSecPkgContext_Lifespan;
typedef struct _SecPkgContext_DceInfo { unsigned long AuthzSvc; void *pPac; } SecPkgContext_DceInfo;
typedef SecPkgContext_DceInfo *PSecPkgContext_DceInfo;
typedef struct _SecPkgContext_KeyInfoA { SEC_CHAR *sSignatureAlgorithmName; SEC_CHAR *sEncryptAlgorithmName; unsigned long KeySize; unsigned long SignatureAlgorithm; unsigned long EncryptAlgorithm; } SecPkgContext_KeyInfoA;
typedef SecPkgContext_KeyInfoA *PSecPkgContext_KeyInfoA;
typedef struct _SecPkgContext_KeyInfoW { SEC_WCHAR *sSignatureAlgorithmName; SEC_WCHAR *sEncryptAlgorithmName; unsigned long KeySize; unsigned long SignatureAlgorithm; unsigned long EncryptAlgorithm; } SecPkgContext_KeyInfoW;
typedef SecPkgContext_KeyInfoW *PSecPkgContext_KeyInfoW;
typedef struct _SecPkgContext_AuthorityA { SEC_CHAR *sAuthorityName; } SecPkgContext_AuthorityA;
typedef SecPkgContext_AuthorityA *PSecPkgContext_AuthorityA;
typedef struct _SecPkgContext_AuthorityW { SEC_WCHAR *sAuthorityName; } SecPkgContext_AuthorityW;
typedef SecPkgContext_AuthorityW *PSecPkgContext_AuthorityW;
typedef struct _SecPkgContext_ProtoInfoA { SEC_CHAR *sProtocolName; unsigned long majorVersion; unsigned long minorVersion; } SecPkgContext_ProtoInfoA;
typedef SecPkgContext_ProtoInfoA *PSecPkgContext_ProtoInfoA;
typedef struct _SecPkgContext_ProtoInfoW { SEC_WCHAR *sProtocolName; unsigned long majorVersion; unsigned long minorVersion; } SecPkgContext_ProtoInfoW;
typedef SecPkgContext_ProtoInfoW *PSecPkgContext_ProtoInfoW;
typedef struct _SecPkgContext_PasswordExpiry { TimeStamp tsPasswordExpires; } SecPkgContext_PasswordExpiry;
typedef SecPkgContext_PasswordExpiry *PSecPkgContext_PasswordExpiry;
typedef struct _SecPkgContext_LogoffTime { TimeStamp tsLogoffTime; } SecPkgContext_LogoffTime;
typedef SecPkgContext_LogoffTime *PSecPkgContext_LogoffTime;
typedef struct _SecPkgContext_SessionKey { unsigned long SessionKeyLength; unsigned char *SessionKey; } SecPkgContext_SessionKey;
typedef SecPkgContext_SessionKey *PSecPkgContext_SessionKey;
typedef struct _SecPkgContext_NegoKeys { unsigned long KeyType; unsigned short KeyLength; unsigned char *KeyValue; unsigned long VerifyKeyType; unsigned short VerifyKeyLength; unsigned char *VerifyKeyValue; } SecPkgContext_NegoKeys;
typedef SecPkgContext_NegoKeys *PSecPkgContext_NegoKeys;
typedef struct _SecPkgContext_PackageInfoA { PSecPkgInfoA PackageInfo; } SecPkgContext_PackageInfoA;
typedef SecPkgContext_PackageInfoA *PSecPkgContext_PackageInfoA;
typedef struct _SecPkgContext_PackageInfoW { PSecPkgInfoW PackageInfo; } SecPkgContext_PackageInfoW;
typedef SecPkgContext_PackageInfoW *PSecPkgContext_PackageInfoW;
typedef struct _SecPkgContext_UserFlags { unsigned long UserFlags; } SecPkgContext_UserFlags;
typedef SecPkgContext_UserFlags *PSecPkgContext_UserFlags;
typedef struct _SecPkgContext_Flags { unsigned long Flags; } SecPkgContext_Flags;
typedef SecPkgContext_Flags *PSecPkgContext_Flags;
typedef struct _SecPkgContext_NegotiationInfoA { PSecPkgInfoA PackageInfo; unsigned long NegotiationState; } SecPkgContext_NegotiationInfoA;
typedef SecPkgContext_NegotiationInfoA *PSecPkgContext_NegotiationInfoA;
typedef struct _SecPkgContext_NegotiationInfoW { PSecPkgInfoW PackageInfo; unsigned long NegotiationState; } SecPkgContext_NegotiationInfoW;
typedef SecPkgContext_NegotiationInfoW *PSecPkgContext_NegotiationInfoW;
typedef struct _SecPkgContext_NativeNamesA { SEC_CHAR *sClientName; SEC_CHAR *sServerName; } SecPkgContext_NativeNamesA;
typedef SecPkgContext_NativeNamesA *PSecPkgContext_NativeNamesA;
typedef struct _SecPkgContext_NativeNamesW { SEC_WCHAR *sClientName; SEC_WCHAR *sServerName; } SecPkgContext_NativeNamesW;
typedef SecPkgContext_NativeNamesW *PSecPkgContext_NativeNamesW;
typedef struct _SecPkgContext_CredentialNameA { unsigned long CredentialType; SEC_CHAR *sCredentialName; } SecPkgContext_CredentialNameA;
typedef SecPkgContext_CredentialNameA *PSecPkgContext_CredentialNameA;
typedef struct _SecPkgContext_CredentialNameW { unsigned long CredentialType; SEC_WCHAR *sCredentialName; } SecPkgContext_CredentialNameW;
typedef SecPkgContext_CredentialNameW *PSecPkgContext_CredentialNameW;
typedef struct _SecPkgContext_AccessToken { void *AccessToken; } SecPkgContext_AccessToken;
typedef SecPkgContext_AccessToken *PSecPkgContext_AccessToken;
typedef struct _SecPkgContext_TargetInformation { unsigned long MarshalledTargetInfoLength; unsigned char *MarshalledTargetInfo; } SecPkgContext_TargetInformation;
typedef SecPkgContext_TargetInformation *PSecPkgContext_TargetInformation;
typedef struct _SecPkgContext_AuthzID { unsigned long AuthzIDLength; char *AuthzID; } SecPkgContext_AuthzID;
typedef SecPkgContext_AuthzID *PSecPkgContext_AuthzID;
typedef struct _SecPkgContext_Target { unsigned long TargetLength; char *Target; } SecPkgContext_Target;
typedef SecPkgContext_Target *PSecPkgContext_Target;
typedef struct _SecPkgContext_ClientSpecifiedTarget { SEC_WCHAR *sTargetName; } SecPkgContext_ClientSpecifiedTarget;
typedef SecPkgContext_ClientSpecifiedTarget *PSecPkgContext_ClientSpecifiedTarget;
typedef struct _SecPkgContext_Bindings { unsigned long BindingsLength; SEC_CHANNEL_BINDINGS *Bindings; } SecPkgContext_Bindings;
typedef SecPkgContext_Bindings *PSecPkgContext_Bindings;
typedef SecDelegationType *PSecDelegationType;
typedef struct _SECURITY_FUNCTION_TABLE_A { unsigned long dwVersion; ENUMERATE_SECURITY_PACKAGES_FN_A EnumerateSecurityPackagesA; QUERY_CREDENTIALS_ATTRIBUTES_FN_A QueryCredentialsAttributesA; ACQUIRE_CREDENTIALS_HANDLE_FN_A AcquireCredentialsHandleA; FREE_CREDENTIALS_HANDLE_FN FreeCredentialsHandle; void *Reserved2; INITIALIZE_SECURITY_CONTEXT_FN_A InitializeSecurityContextA; ACCEPT_SECURITY_CONTEXT_FN AcceptSecurityContext; COMPLETE_AUTH_TOKEN_FN CompleteAuthToken; DELETE_SECURITY_CONTEXT_FN DeleteSecurityContext; APPLY_CONTROL_TOKEN_FN ApplyControlToken; QUERY_CONTEXT_ATTRIBUTES_FN_A QueryContextAttributesA; IMPERSONATE_SECURITY_CONTEXT_FN ImpersonateSecurityContext; REVERT_SECURITY_CONTEXT_FN RevertSecurityContext; MAKE_SIGNATURE_FN MakeSignature; VERIFY_SIGNATURE_FN VerifySignature; FREE_CONTEXT_BUFFER_FN FreeContextBuffer; QUERY_SECURITY_PACKAGE_INFO_FN_A QuerySecurityPackageInfoA; void *Reserved3; void *Reserved4; EXPORT_SECURITY_CONTEXT_FN ExportSecurityContext; IMPORT_SECURITY_CONTEXT_FN_A ImportSecurityContextA; ADD_CREDENTIALS_FN_A AddCredentialsA; void *Reserved8; QUERY_SECURITY_CONTEXT_TOKEN_FN QuerySecurityContextToken; ENCRYPT_MESSAGE_FN EncryptMessage; DECRYPT_MESSAGE_FN DecryptMessage; SET_CONTEXT_ATTRIBUTES_FN_A SetContextAttributesA; SET_CREDENTIALS_ATTRIBUTES_FN_A SetCredentialsAttributesA; #ifdef SECURITY_KERNEL void *Reserved9; #else CHANGE_PASSWORD_FN_A ChangeAccountPasswordA; #endif } SecurityFunctionTableA;
typedef SecurityFunctionTableA *PSecurityFunctionTableA;
typedef struct _SECURITY_FUNCTION_TABLE_W { unsigned long dwVersion; ENUMERATE_SECURITY_PACKAGES_FN_W EnumerateSecurityPackagesW; QUERY_CREDENTIALS_ATTRIBUTES_FN_W QueryCredentialsAttributesW; ACQUIRE_CREDENTIALS_HANDLE_FN_W AcquireCredentialsHandleW; FREE_CREDENTIALS_HANDLE_FN FreeCredentialsHandle; void *Reserved2; INITIALIZE_SECURITY_CONTEXT_FN_W InitializeSecurityContextW; ACCEPT_SECURITY_CONTEXT_FN AcceptSecurityContext; COMPLETE_AUTH_TOKEN_FN CompleteAuthToken; DELETE_SECURITY_CONTEXT_FN DeleteSecurityContext; APPLY_CONTROL_TOKEN_FN ApplyControlToken; QUERY_CONTEXT_ATTRIBUTES_FN_W QueryContextAttributesW; IMPERSONATE_SECURITY_CONTEXT_FN ImpersonateSecurityContext; REVERT_SECURITY_CONTEXT_FN RevertSecurityContext; MAKE_SIGNATURE_FN MakeSignature; VERIFY_SIGNATURE_FN VerifySignature; FREE_CONTEXT_BUFFER_FN FreeContextBuffer; QUERY_SECURITY_PACKAGE_INFO_FN_W QuerySecurityPackageInfoW; void *Reserved3; void *Reserved4; EXPORT_SECURITY_CONTEXT_FN ExportSecurityContext; IMPORT_SECURITY_CONTEXT_FN_W ImportSecurityContextW; ADD_CREDENTIALS_FN_W AddCredentialsW; void *Reserved8; QUERY_SECURITY_CONTEXT_TOKEN_FN QuerySecurityContextToken; ENCRYPT_MESSAGE_FN EncryptMessage; DECRYPT_MESSAGE_FN DecryptMessage; SET_CONTEXT_ATTRIBUTES_FN_W SetContextAttributesW; SET_CREDENTIALS_ATTRIBUTES_FN_W SetCredentialsAttributesW; #ifdef SECURITY_KERNEL void *Reserved9; #else CHANGE_PASSWORD_FN_W ChangeAccountPasswordW; #endif } SecurityFunctionTableW;
typedef SecurityFunctionTableW *PSecurityFunctionTableW;
typedef struct _SEC_WINNT_AUTH_IDENTITY_EX2 { unsigned long Version; unsigned short cbHeaderLength; unsigned long cbStructureLength; unsigned long UserOffset; unsigned short UserLength; unsigned long DomainOffset; unsigned short DomainLength; unsigned long PackedCredentialsOffset; unsigned short PackedCredentialsLength; unsigned long Flags; unsigned long PackageListOffset; unsigned short PackageListLength; } SEC_WINNT_AUTH_IDENTITY_EX2;
typedef SEC_WINNT_AUTH_IDENTITY_EX2 *PSEC_WINNT_AUTH_IDENTITY_EX2;
typedef struct _SEC_WINNT_AUTH_IDENTITY_EXA { unsigned long Version; unsigned long Length; unsigned char *User; unsigned long UserLength; unsigned char *Domain; unsigned long DomainLength; unsigned char *Password; unsigned long PasswordLength; unsigned long Flags; unsigned char *PackageList; unsigned long PackageListLength; } SEC_WINNT_AUTH_IDENTITY_EXA;
typedef SEC_WINNT_AUTH_IDENTITY_EXA *PSEC_WINNT_AUTH_IDENTITY_EXA;
typedef struct _SEC_WINNT_AUTH_IDENTITY_EXW { unsigned long Version; unsigned long Length; unsigned short *User; unsigned long UserLength; unsigned short *Domain; unsigned long DomainLength; unsigned short *Password; unsigned long PasswordLength; unsigned long Flags; unsigned short *PackageList; unsigned long PackageListLength; } SEC_WINNT_AUTH_IDENTITY_EXW;
typedef SEC_WINNT_AUTH_IDENTITY_EXW *PSEC_WINNT_AUTH_IDENTITY_EXW;
typedef struct _SEC_WINNT_AUTH_IDENTITY_INFO { SEC_WINNT_AUTH_IDENTITY_EXW AuthIdExw; SEC_WINNT_AUTH_IDENTITY_EXA AuthIdExa; SEC_WINNT_AUTH_IDENTITY_A AuthId_a; SEC_WINNT_AUTH_IDENTITY_W AuthId_w; SEC_WINNT_AUTH_IDENTITY_EX2 AuthIdEx2; } SEC_WINNT_AUTH_IDENTITY_INFO;
typedef SEC_WINNT_AUTH_IDENTITY_INFO *PSEC_WINNT_AUTH_IDENTITY_INFO;
typedef struct _SEC_WINNT_AUTH_BYTE_VECTOR { unsigned long ByteArrayOffset; unsigned short ByteArrayLength; } SEC_WINNT_AUTH_BYTE_VECTOR;
typedef SEC_WINNT_AUTH_BYTE_VECTOR *PSEC_WINNT_AUTH_BYTE_VECTOR;
typedef struct _SEC_WINNT_AUTH_DATA { GUID CredType; SEC_WINNT_AUTH_BYTE_VECTOR CredData; } SEC_WINNT_AUTH_DATA;
typedef SEC_WINNT_AUTH_DATA *PSEC_WINNT_AUTH_DATA;
typedef struct _SEC_WINNT_AUTH_PACKED_CREDENTIALS { unsigned short cbHeaderLength; unsigned short cbStructureLength; SEC_WINNT_AUTH_DATA AuthData; } SEC_WINNT_AUTH_PACKED_CREDENTIALS;
typedef SEC_WINNT_AUTH_PACKED_CREDENTIALS *PSEC_WINNT_AUTH_PACKED_CREDENTIALS;
typedef struct _SEC_WINNT_AUTH_DATA_PASSWORD { SEC_WINNT_AUTH_BYTE_VECTOR UnicodePassword; } SEC_WINNT_AUTH_DATA_PASSWORD;
typedef SEC_WINNT_AUTH_DATA_PASSWORD *PSEC_WINNT_AUTH_DATA_PASSWORD;
typedef struct _SEC_WINNT_AUTH_CERTIFICATE_DATA { unsigned short cbHeaderLength; unsigned short cbStructureLength; SEC_WINNT_AUTH_BYTE_VECTOR Certificate; } SEC_WINNT_AUTH_CERTIFICATE_DATA;
typedef SEC_WINNT_AUTH_CERTIFICATE_DATA *PSEC_WINNT_AUTH_CERTIFICATE_DATA;
typedef struct _SEC_WINNT_CREDUI_CONTEXT_VECTOR { ULONG CredUIContextArrayOffset; USHORT CredUIContextCount; } SEC_WINNT_CREDUI_CONTEXT_VECTOR;
typedef SEC_WINNT_CREDUI_CONTEXT_VECTOR *PSEC_WINNT_CREDUI_CONTEXT_VECTOR;
typedef struct _SEC_WINNT_AUTH_SHORT_VECTOR { ULONG ShortArrayOffset; USHORT ShortArrayCount; } SEC_WINNT_AUTH_SHORT_VECTOR;
typedef SEC_WINNT_AUTH_SHORT_VECTOR *PSEC_WINNT_AUTH_SHORT_VECTOR;
typedef struct _CREDUIWIN_MARSHALED_CONTEXT { GUID StructureType; USHORT cbHeaderLength; LUID LogonId; GUID MarshaledDataType; ULONG MarshaledDataOffset; USHORT MarshaledDataLength; } CREDUIWIN_MARSHALED_CONTEXT;
typedef CREDUIWIN_MARSHALED_CONTEXT *PCREDUIWIN_MARSHALED_CONTEXT;
typedef struct _SEC_WINNT_CREDUI_CONTEXT { USHORT cbHeaderLength; HANDLE CredUIContextHandle; PVOID UIInfo; ULONG dwAuthError; PSEC_WINNT_AUTH_IDENTITY_OPAQUE pInputAuthIdentity; PUNICODE_STRING TargetName; } SEC_WINNT_CREDUI_CONTEXT;
typedef SEC_WINNT_CREDUI_CONTEXT *PSEC_WINNT_CREDUI_CONTEXT;
typedef struct _SEC_WINNT_AUTH_PACKED_CREDENTIALS_EX { unsigned short cbHeaderLength; unsigned long Flags; SEC_WINNT_AUTH_BYTE_VECTOR PackedCredentials; SEC_WINNT_AUTH_SHORT_VECTOR PackageList; } SEC_WINNT_AUTH_PACKED_CREDENTIALS_EX;
typedef SEC_WINNT_AUTH_PACKED_CREDENTIALS_EX *PSEC_WINNT_AUTH_PACKED_CREDENTIALS_EX;
typedef struct _SECURITY_PACKAGE_OPTIONS { unsigned long Size; unsigned long Type; unsigned long Flags; unsigned long SignatureSize; void *Signature; } SECURITY_PACKAGE_OPTIONS;
typedef SECURITY_PACKAGE_OPTIONS *PSECURITY_PACKAGE_OPTIONS;
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AcceptSecurityContext( PCredHandle, PCtxtHandle, PSecBufferDesc, unsigned long, unsigned long, PCtxtHandle, PSecBufferDesc, unsigned long *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AcquireCredentialsHandleA( LPSTR, LPSTR, unsigned long, void *, void *, SEC_GET_KEY_FN, void *, PCredHandle, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AddCredentialsA( PCredHandle, LPSTR, LPSTR, unsigned long, void *, SEC_GET_KEY_FN, void *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AddSecurityPackageA( LPSTR, PSECURITY_PACKAGE_OPTIONS );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AddSecurityPackageW( LPWSTR, PSECURITY_PACKAGE_OPTIONS );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ApplyControlToken( PCtxtHandle, PSecBufferDesc );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ChangeAccountPasswordA( SEC_CHAR *, SEC_CHAR *, SEC_CHAR *, SEC_CHAR *, SEC_CHAR *, BOOLEAN, unsigned long, PSecBufferDesc );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ChangeAccountPasswordW( SEC_WCHAR *, SEC_WCHAR *, SEC_WCHAR *, SEC_WCHAR *, SEC_WCHAR *, BOOLEAN, unsigned long, PSecBufferDesc );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY CompleteAuthToken( PCtxtHandle, PSecBufferDesc );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY DecryptMessage( PCtxtHandle, PSecBufferDesc, unsigned long, unsigned long * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY DeleteSecurityContext( PCtxtHandle );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY DeleteSecurityPackageA( LPSTR );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY DeleteSecurityPackageW( LPWSTR );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY EncryptMessage( PCtxtHandle, unsigned long, PSecBufferDesc, unsigned long );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY EnumerateSecurityPackagesA( unsigned long *, PSecPkgInfoA * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY EnumerateSecurityPackagesW( unsigned long *, PSecPkgInfoW * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ExportSecurityContext( PCtxtHandle, ULONG, PSecBuffer, void ** );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY FreeContextBuffer( PVOID );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY FreeCredentialsHandle( PCredHandle );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ImpersonateSecurityContext( PCtxtHandle );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ImportSecurityContextA( LPSTR, PSecBuffer, VOID *, PCtxtHandle );
KSECDDDECLSPEC PSecurityFunctionTableA SEC_ENTRY InitSecurityInterfaceA( void );
KSECDDDECLSPEC PSecurityFunctionTableW SEC_ENTRY InitSecurityInterfaceW( void );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY InitializeSecurityContextA( PCredHandle, PCtxtHandle, SEC_CHAR *, unsigned long, unsigned long, unsigned long, PSecBufferDesc, unsigned long, PCtxtHandle, PSecBufferDesc, unsigned long *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY MakeSignature( PCtxtHandle, unsigned long, PSecBufferDesc, unsigned long );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QueryContextAttributesA( PCtxtHandle, unsigned long, void * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QueryContextAttributesW( PCtxtHandle, unsigned long, void * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QueryCredentialsAttributesA( PCredHandle, unsigned long, void * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QueryCredentialsAttributesW( PCredHandle, unsigned long, void * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QuerySecurityContextToken( PCtxtHandle, void ** );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QuerySecurityPackageInfoA( LPSTR, PSecPkgInfoA * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY RevertSecurityContext( PCtxtHandle );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslAcceptSecurityContext( PCredHandle, PCtxtHandle, PSecBufferDesc, unsigned long, unsigned long, PCtxtHandle, PSecBufferDesc, unsigned long *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslEnumerateProfilesA( LPSTR *, ULONG * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslEnumerateProfilesW( LPWSTR *, ULONG * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslGetContextOption( PCtxtHandle, ULONG, PVOID, ULONG, PULONG );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslGetProfilePackageA( LPSTR, PSecPkgInfoA * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslGetProfilePackageW( LPWSTR, PSecPkgInfoW * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslIdentifyPackageA( PSecBufferDesc, PSecPkgInfoA * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslIdentifyPackageW( PSecBufferDesc, PSecPkgInfoW * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslInitializeSecurityContextA( PCredHandle, PCtxtHandle, LPSTR, unsigned long, unsigned long, unsigned long, PSecBufferDesc, unsigned long, PCtxtHandle, PSecBufferDesc, unsigned long *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslInitializeSecurityContextW( PCredHandle, PCtxtHandle, LPWSTR, unsigned long, unsigned long, unsigned long, PSecBufferDesc, unsigned long, PCtxtHandle, PSecBufferDesc, unsigned long *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SaslSetContextOption( PCtxtHandle, ULONG, PVOID, ULONG );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SetContextAttributesA( PCtxtHandle, unsigned long, void *, unsigned long );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SetContextAttributesW( PCtxtHandle, unsigned long, void *, unsigned long );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SetCredentialsAttributesA( PCredHandle, unsigned long, void *, unsigned long );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SetCredentialsAttributesW( PCredHandle, unsigned long, void *, unsigned long );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY VerifySignature( PCtxtHandle, PSecBufferDesc, unsigned long, unsigned long * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AcquireCredentialsHandleW( PSECURITY_STRING, PSECURITY_STRING, unsigned long, void *, void *, SEC_GET_KEY_FN, void *, PCredHandle, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AddCredentialsW( PCredHandle, PSECURITY_STRING, PSECURITY_STRING, unsigned long, void *, SEC_GET_KEY_FN, void *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ImportSecurityContextW( PSECURITY_STRING, PSecBuffer, VOID *, PCtxtHandle );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY InitializeSecurityContextW( PCredHandle, PCtxtHandle, PSECURITY_STRING, unsigned long, unsigned long, unsigned long, PSecBufferDesc, unsigned long, PCtxtHandle, PSecBufferDesc, unsigned long *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QuerySecurityPackageInfoW( PSECURITY_STRING, PSecPkgInfoW * );
KSECDDDECLSPEC NTSTATUS SEC_ENTRY SecLookupAccountName( PUNICODE_STRING, PULONG, PSID, PSID_NAME_USE, PULONG, PUNICODE_STRING );
KSECDDDECLSPEC NTSTATUS SEC_ENTRY SecLookupAccountSid( PSID, PULONG, PUNICODE_STRING, PULONG, PUNICODE_STRING, PSID_NAME_USE );
KSECDDDECLSPEC NTSTATUS SEC_ENTRY SecLookupWellKnownSid( WELL_KNOWN_SID_TYPE, PSID, ULONG, PULONG );
KSECDDDECLSPEC NTSTATUS SEC_ENTRY SecMakeSPN( PUNICODE_STRING, PUNICODE_STRING, PUNICODE_STRING, USHORT, PUNICODE_STRING, PUNICODE_STRING, PULONG, BOOLEAN );
KSECDDDECLSPEC NTSTATUS SEC_ENTRY SecMakeSPNEx( PUNICODE_STRING, PUNICODE_STRING, PUNICODE_STRING, USHORT, PUNICODE_STRING, PUNICODE_STRING, PUNICODE_STRING, PULONG, BOOLEAN );
KSECDDDECLSPEC NTSTATUS SEC_ENTRY SecMakeSPNEx2( PUNICODE_STRING, PUNICODE_STRING, PUNICODE_STRING, USHORT, PUNICODE_STRING, PUNICODE_STRING, PUNICODE_STRING, PULONG, BOOLEAN, BOOLEAN );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AcquireCredentialsHandleW( LPWSTR, LPWSTR, unsigned long, void *, void *, SEC_GET_KEY_FN, void *, PCredHandle, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY AddCredentialsW( PCredHandle, LPWSTR, LPWSTR, unsigned long, void *, SEC_GET_KEY_FN, void *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY ImportSecurityContextW( LPWSTR, PSecBuffer, VOID *, PCtxtHandle );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY InitializeSecurityContextW( PCredHandle, PCtxtHandle, SEC_WCHAR *, unsigned long, unsigned long, unsigned long, PSecBufferDesc, unsigned long, PCtxtHandle, PSecBufferDesc, unsigned long *, PTimeStamp );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY QuerySecurityPackageInfoW( LPWSTR, PSecPkgInfoW * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SspiCompareAuthIdentities( PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PBOOLEAN, PBOOLEAN );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SspiCopyAuthIdentity( PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PSEC_WINNT_AUTH_IDENTITY_OPAQUE * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SspiEncodeAuthIdentityAsStrings( PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PCWSTR *, PCWSTR *, PCWSTR * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SspiEncodeStringsAsAuthIdentity( PCWSTR, PCWSTR, PCWSTR, PSEC_WINNT_AUTH_IDENTITY_OPAQUE * );
KSECDDDECLSPEC VOID SEC_ENTRY SspiFreeAuthIdentity( PSEC_WINNT_AUTH_IDENTITY_OPAQUE );
KSECDDDECLSPEC VOID SEC_ENTRY SspiLocalFree( PVOID );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SspiMarshalAuthIdentity( PSEC_WINNT_AUTH_IDENTITY_OPAQUE, unsigned long *, char ** );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SspiUnmarshalAuthIdentity( unsigned long, char *, PSEC_WINNT_AUTH_IDENTITY_OPAQUE * );
KSECDDDECLSPEC SECURITY_STATUS SEC_ENTRY SspiValidateAuthIdentity( PSEC_WINNT_AUTH_IDENTITY_OPAQUE );
KSECDDDECLSPEC VOID SEC_ENTRY SspiZeroAuthIdentity( PSEC_WINNT_AUTH_IDENTITY_OPAQUE );
SECURITY_STATUS SEC_ENTRY SspiDecryptAuthIdentity( PSEC_WINNT_AUTH_IDENTITY_OPAQUE );
SECURITY_STATUS SEC_ENTRY SspiEncryptAuthIdentity( PSEC_WINNT_AUTH_IDENTITY_OPAQUE );
BOOLEAN SEC_ENTRY SspiIsAuthIdentityEncrypted( PSEC_WINNT_AUTH_IDENTITY_OPAQUE );
SECURITY_STATUS SEC_ENTRY SspiPrepareForCredRead( PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PCWSTR, PULONG, PCWSTR * );
SECURITY_STATUS SEC_ENTRY SspiPrepareForCredWrite( PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PCWSTR, PULONG, PCWSTR *, PCWSTR *, PUCHAR *, PULONG );
SECURITY_STATUS SEC_ENTRY SspiExcludePackage( PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PCWSTR, PSEC_WINNT_AUTH_IDENTITY_OPAQUE * );
SECURITY_STATUS SEC_ENTRY SspiGetTargetHostName( PCWSTR, PWSTR * );
unsigned long SEC_ENTRY SspiPromptForCredentialsA( PCSTR, PVOID, unsigned long, PCSTR, PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *, int *, unsigned long );
unsigned long SEC_ENTRY SspiPromptForCredentialsW( PCWSTR, PVOID, unsigned long, PCWSTR, PSEC_WINNT_AUTH_IDENTITY_OPAQUE, PSEC_WINNT_AUTH_IDENTITY_OPAQUE *, int *, unsigned long );
SECURITY_STATUS SEC_ENTRY SspiGetCredUIContext( HANDLE, GUID *, LUID *, PSEC_WINNT_CREDUI_CONTEXT_VECTOR *, HANDLE * );
SECURITY_STATUS SEC_ENTRY SspiUnmarshalCredUIContext( PUCHAR, ULONG, PSEC_WINNT_CREDUI_CONTEXT * );
SECURITY_STATUS SEC_ENTRY SspiUpdateCredentials( HANDLE, GUID *, ULONG, PUCHAR );
BOOLEAN SEC_ENTRY SspiIsPromptingNeeded( unsigned long );
