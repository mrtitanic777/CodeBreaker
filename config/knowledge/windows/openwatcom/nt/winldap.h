/* winldap.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define LDAP_PORT 389
#define LDAP_SSL_PORT 636
#define LDAP_GC_PORT 3268
#define LDAP_SSL_GC_PORT 3269
#define LDAP_VERSION1 1
#define LDAP_VERSION2 2
#define LDAP_VERSION3 3
#define LDAP_MAJOR_VER1 1
#define LDAP_MINOR_VER1 1
#define LDAP_API_INFO_VERSION 1
#define LDAP_API_VERSION 2004
#define LDAP_VERSION_MIN 2
#define LDAP_VERSION_MAX 3
#define LDAP_VENDOR_VERSION 510
#define LDAP_FEATURE_INFO_VERSION 1
#define LDAP_VLVINFO_VERSION 1
#define LDAP_BIND_CMD 0x60L
#define LDAP_UNBIND_CMD 0x42L
#define LDAP_SEARCH_CMD 0x63L
#define LDAP_MODIFY_CMD 0x66L
#define LDAP_ADD_CMD 0x68L
#define LDAP_DELETE_CMD 0x4AL
#define LDAP_MODRDN_CMD 0x6CL
#define LDAP_COMPARE_CMD 0x6EL
#define LDAP_ABANDON_CMD 0x50L
#define LDAP_SESSION_CMD 0x71L
#define LDAP_EXTENDED_CMD 0x77L
#define LDAP_INVALID_CMD 0xFFL
#define LDAP_RES_BIND 0x61L
#define LDAP_RES_SEARCH_ENTRY 0x64L
#define LDAP_RES_SEARCH_RESULT 0x65L
#define LDAP_RES_MODIFY 0x67L
#define LDAP_RES_ADD 0x69L
#define LDAP_RES_DELETE 0x6BL
#define LDAP_RES_MODRDN 0x6DL
#define LDAP_RES_COMPARE 0x6FL
#define LDAP_RES_SESSION 0x72L
#define LDAP_RES_REFERRAL 0x73L
#define LDAP_RES_EXTENDED 0x78L
#define LDAP_RES_ANY (-1L)
#define LDAP_INVALID_RES 0xFFL
#define LDAP_AUTH_SIMPLE 0x80L
#define LDAP_AUTH_SASL 0x83L
#define LDAP_AUTH_OTHERKIND 0x86L
#define LDAP_FILTER_AND 0xA0
#define LDAP_FILTER_OR 0xA1
#define LDAP_FILTER_NOT 0xA2
#define LDAP_FILTER_EQUALITY 0xA3
#define LDAP_FILTER_SUBSTRINGS 0xA4
#define LDAP_FILTER_GE 0xA5
#define LDAP_FILTER_LE 0xA6
#define LDAP_FILTER_PRESENT 0x87
#define LDAP_FILTER_APPROX 0xA8
#define LDAP_FILTER_EXTENSIBLE 0xA9
#define LDAP_SUBSTRING_INITIAL 0x80L
#define LDAP_SUBSTRING_ANY 0x81L
#define LDAP_SUBSTRING_FINAL 0x82L
#define LDAP_DEREF_NEVER 0
#define LDAP_DEREF_SEARCHING 1
#define LDAP_DEREF_FINDING 2
#define LDAP_DEREF_ALWAYS 3
#define LDAP_NO_LIMIT 0
#define LDAP_OPT_DNS 0x00000001L
#define LDAP_OPT_CHASE_REFERRALS 0x00000002L
#define LDAP_OPT_RETURN_REFS 0x00000004L
#define LDAP_MOD_ADD 0x00L
#define LDAP_MOD_DELETE 0x01L
#define LDAP_MOD_REPLACE 0x02L
#define LDAP_MOD_BVALUES 0x80L
#define LDAP_OPT_API_INFO 0x00
#define LDAP_OPT_DESC 0x01
#define LDAP_OPT_DEREF 0x02
#define LDAP_OPT_SIZELIMIT 0x03
#define LDAP_OPT_TIMELIMIT 0x04
#define LDAP_OPT_THREAD_FN_PTRS 0x05
#define LDAP_OPT_REBIND_FN 0x06
#define LDAP_OPT_REBIND_ARG 0x07
#define LDAP_OPT_REFERRALS 0x08
#define LDAP_OPT_RESTART 0x09
#define LDAP_OPT_SSL 0x0A
#define LDAP_OPT_IO_FN_PTRS 0x0B
#define LDAP_OPT_CACHE_FN_PTRS 0x0D
#define LDAP_OPT_CACHE_STRATEGY 0x0E
#define LDAP_OPT_CACHE_ENABLE 0x0F
#define LDAP_OPT_REFERRAL_HOP_LIMIT 0x10
#define LDAP_OPT_PROTOCOL_VERSION 0x11
#define LDAP_OPT_VERSION 0x11
#define LDAP_OPT_API_FEATURE_INFO 0x15
#define LDAP_OPT_HOST_NAME 0x30
#define LDAP_OPT_ERROR_NUMBER 0x31
#define LDAP_OPT_ERROR_STRING 0x32
#define LDAP_OPT_SERVER_ERROR 0x33
#define LDAP_OPT_SERVER_EXT_ERROR 0x34
#define LDAP_OPT_PING_KEEP_ALIVE 0x36
#define LDAP_OPT_PING_WAIT_TIME 0x37
#define LDAP_OPT_PING_LIMIT 0x38
#define LDAP_OPT_DNSDOMAIN_NAME 0x3B
#define LDAP_OPT_GETDSNAME_FLAGS 0x3D
#define LDAP_OPT_HOST_REACHABLE 0x3E
#define LDAP_OPT_PROMPT_CREDENTIALS 0x3F
#define LDAP_OPT_TCP_KEEPALIVE 0x40
#define LDAP_OPT_FAST_CONCURRENT_BIND 0x41
#define LDAP_OPT_SEND_TIMEOUT 0x42
#define LDAP_OPT_SCH_FLAGS 0x43
#define LDAP_OPT_SOCKET_BIND_ADDRESSES 0x44
#define LDAP_OPT_REFERRAL_CALLBACK 0x70
#define LDAP_OPT_CLIENT_CERTIFICATE 0x80
#define LDAP_OPT_SERVER_CERTIFICATE 0x81
#define LDAP_OPT_AUTO_RECONNECT 0x91
#define LDAP_OPT_SSPI_FLAGS 0x92
#define LDAP_OPT_SSL_INFO 0x93
#define LDAP_OPT_REF_DEREF_CONN_PER_MSG 0x94
#define LDAP_OPT_SIGN 0x95
#define LDAP_OPT_ENCRYPT 0x96
#define LDAP_OPT_SASL_METHOD 0x97
#define LDAP_OPT_AREC_EXCLUSIVE 0x98
#define LDAP_OPT_SECURITY_CONTEXT 0x99
#define LDAP_OPT_ROOTDSE_CACHE 0x9A
#define LDAP_CHASE_SUBORDINATE_REFERRALS 0x00000020
#define LDAP_CHASE_EXTERNAL_REFERRALS 0x00000040
#define LDAP_SCOPE_BASE 0x00
#define LDAP_SCOPE_ONELEVEL 0x01
#define LDAP_SCOPE_SUBTREE 0x02
#define LDAP_MSG_ONE 0L
#define LDAP_MSG_ALL 1L
#define LDAP_MSG_RECEIVED 2L
#define LBER_USE_DER 0x01
#define LBER_USE_INDEFINITE_LEN 0x02
#define LBER_TRANSLATE_STRINGS 0x04
#define LDAP_API_FEATURE_VIRTUAL_LIST_VIEW 1001
typedef struct ldap { struct { UINT_PTR sb_sd; UCHAR Reserved1[(10 * sizeof( ULONG )) + 1]; ULONG_PTR sb_naddr; UCHAR Reserved2[6 * sizeof( ULONG )]; } ld_sb; PCHAR ld_host; ULONG ld_version; UCHAR ld_lberoptions; ULONG ld_deref; ULONG ld_timelimit; ULONG ld_sizelimit; ULONG ld_errno; PCHAR ld_matched; PCHAR ld_error; ULONG ld_msgid; UCHAR Reserved3[(6 * sizeof( ULONG )) + 1]; ULONG ld_cldaptries; ULONG ld_cldaptimeout; ULONG ld_refhoplimit; ULONG ld_options; } LDAP;
typedef LDAP *PLDAP;
typedef struct l_timeval { LONG tv_sec; LONG tv_usec; } LDAP_TIMEVAL;
typedef LDAP_TIMEVAL *PLDAP_TIMEVAL;
typedef struct berval { ULONG bv_len; PCHAR bv_val; } LDAP_BERVAL;
typedef LDAP_BERVAL *PLDAP_BERVAL;
typedef LDAP_BERVAL *PBERVAL;
typedef struct ldapmsg { ULONG lm_msgid; ULONG lm_msgtype; PVOID lm_ber; struct ldapmsg *lm_chain; struct ldapmsg *lm_next; ULONG lm_time; PLDAP Connection; PVOID Request; ULONG lm_returncode; USHORT lm_referral; BOOLEAN lm_chased; BOOLEAN lm_eom; BOOLEAN ConnectionReferenced; } LDAPMessage;
typedef LDAPMessage *PLDAPMessage;
typedef struct ldapcontrolA { PCHAR ldctl_oid; struct berval ldctl_value; BOOLEAN ldctl_iscritical; } LDAPControlA;
typedef LDAPControlA *PLDAPControlA;
typedef struct ldapcontrolW { PWCHAR ldctl_oid; struct berval ldctl_value; BOOLEAN ldctl_iscritical; } LDAPControlW;
typedef LDAPControlW *PLDAPControlW;
typedef struct ldapmodA { ULONG mod_op; PCHAR mod_type; union { PCHAR *modv_strvals; struct berval **modv_bvals; } mod_vals; } LDAPModA;
typedef LDAPModA *PLDAPModA;
typedef struct ldapmodW { ULONG mod_op; PWCHAR mod_type; union { PWCHAR *modv_strvals; struct berval **modv_bvals; } mod_vals; } LDAPModW;
typedef LDAPModW *PLDAPModW;
typedef struct berelement { PCHAR opaque; } BerElement;
typedef struct ldap_version_info { ULONG lv_size; ULONG lv_major; ULONG lv_minor; } LDAP_VERSION_INFO;
typedef LDAP_VERSION_INFO *PLDAP_VERSION_INFO;
typedef struct ldapapiinfoA { int ldapai_info_version; int ldapai_api_version; int ldapai_protocol_version; char **ldapai_extensions; char *ldapai_vendor_name; int ldapai_vendor_version; } LDAPAPIInfoA;
typedef struct ldapapiinfoW { int ldapai_info_version; int ldapai_api_version; int ldapai_protocol_version; PWCHAR *ldapai_extensions; PWCHAR ldapai_vendor_name; int ldapai_vendor_version; } LDAPAPIInfoW;
typedef struct ldap_apifeature_infoA { int ldapaif_info_version; char *ldapaif_name; int ldapaif_version; } LDAPAPIFeatureInfoA;
typedef struct ldap_apifeature_infoW { int ldapaif_info_version; PWCHAR ldapaif_name; int ldapaif_version; } LDAPAPIFeatureInfoW;
typedef struct ldapsearch *PLDAPSearch;
typedef struct ldapsortkeyA { PCHAR sk_attrtype; PCHAR sk_matchruleoid; BOOLEAN sk_reverseorder; } LDAPSortKeyA;
typedef LDAPSortKeyA *PLDAPSortKeyA;
typedef struct ldapsortkeyW { PWCHAR sk_attrtype; PWCHAR sk_matchruleoid; BOOLEAN sk_reverseorder; } LDAPSortKeyW;
typedef LDAPSortKeyW *PLDAPSortKeyW;
typedef struct ldapvlvinfo { int ldvlv_version; ULONG ldvlv_before_count; ULONG ldvlv_after_count; ULONG ldvlv_offset; ULONG ldvlv_count; PBERVAL ldvlv_attrvalue; PBERVAL ldvlv_context; VOID *ldvlv_extradata; } LDAPVLVInfo;
typedef LDAPVLVInfo *PLDAPVLVInfo;
typedef struct LdapReferralCallback { ULONG SizeOfCallbacks; QUERYFORCONNECTION *QueryForConnection; NOTIFYOFNEWCONNECTION *NotifyRoutine; DEREFERENCECONNECTION *DereferenceRoutine; } LDAP_REFERRAL_CALLBACK;
typedef LDAP_REFERRAL_CALLBACK *PLDAP_REFERRAL_CALLBACK;
WINLDAPAPI ULONG LDAPAPI LdapGetLastError( VOID );
WINLDAPAPI ULONG LDAPAPI LdapMapErrorToWin32( ULONG );
WINLDAPAPI int LDAPAPI LdapUTF8ToUnicode( LPCSTR, int, LPWSTR, int );
WINLDAPAPI int LDAPAPI LdapUnicodeToUTF8( LPCWSTR, int, LPSTR, int );
WINLDAPAPI VOID LDAPAPI ber_bvfree( struct berval * );
WINLDAPAPI LDAP * LDAPAPI cldap_open( PCHAR, ULONG );
WINLDAPAPI LDAP * LDAPAPI cldap_openA( PCHAR, ULONG );
WINLDAPAPI LDAP * LDAPAPI cldap_openW( PWCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_abandon( LDAP *, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_add( LDAP *, PCHAR, LDAPMod * [] );
WINLDAPAPI ULONG LDAPAPI ldap_addA( LDAP *, PCHAR, LDAPModA * [] );
WINLDAPAPI ULONG LDAPAPI ldap_addW( LDAP *, PWCHAR, LDAPModW * [] );
WINLDAPAPI ULONG LDAPAPI ldap_add_ext( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_add_extA( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_add_extW( LDAP *, const PWCHAR, LDAPModW * [], PLDAPControlW *, PLDAPControlW *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_add_ext_s( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_add_ext_sA( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_add_ext_sW( LDAP *, const PWCHAR, LDAPModW * [], PLDAPControlW *, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_add_s( LDAP *, PCHAR, LDAPMod * [] );
WINLDAPAPI ULONG LDAPAPI ldap_add_sA( LDAP *, PCHAR, LDAPModA * [] );
WINLDAPAPI ULONG LDAPAPI ldap_add_sW( LDAP *, PWCHAR, LDAPModW * [] );
WINLDAPAPI ULONG LDAPAPI ldap_bind( LDAP *, const PCHAR, const PCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_bindA( LDAP *, PCHAR, PCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_bindW( LDAP *, PWCHAR, PWCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_bind_s( LDAP *, const PCHAR, const PCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_bind_sA( LDAP *, PCHAR, PCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_bind_sW( LDAP *, PWCHAR, PWCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_check_filterA( LDAP *, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_check_filterW( LDAP *, PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_cleanup( HANDLE );
WINLDAPAPI ULONG LDAPAPI ldap_close_extended_op( LDAP *, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_compare( LDAP *, const PCHAR, const PCHAR, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_compareA( LDAP *, const PCHAR, const PCHAR, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_compareW( LDAP *, const PWCHAR, const PWCHAR, PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_compare_ext( LDAP *, const PCHAR, const PCHAR, const PCHAR, struct berval *, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_compare_extA( LDAP *, const PCHAR, const PCHAR, const PCHAR, struct berval *, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_compare_extW( LDAP *, const PWCHAR, const PWCHAR, const PWCHAR, struct berval *, PLDAPControlW *, PLDAPControlW *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_compare_ext_s( LDAP *, const PCHAR, const PCHAR, const PCHAR, struct berval *, PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_compare_ext_sA( LDAP *, const PCHAR, const PCHAR, const PCHAR, struct berval *, PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_compare_ext_sW( LDAP *, const PWCHAR, const PWCHAR, const PWCHAR, struct berval *, PLDAPControlW *, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_compare_s( LDAP *, const PCHAR, const PCHAR, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_compare_sA( LDAP *, const PCHAR, const PCHAR, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_compare_sW( LDAP *, const PWCHAR, const PWCHAR, PWCHAR );
WINLDAPAPI LDAP * LDAPAPI ldap_conn_from_msg( LDAP *, LDAPMessage * );
WINLDAPAPI ULONG LDAPAPI ldap_connect( LDAP *, struct l_timeval * );
WINLDAPAPI ULONG LDAPAPI ldap_control_free( LDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_control_freeA( LDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_control_freeW( LDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_controls_free( LDAPControlA ** );
WINLDAPAPI ULONG LDAPAPI ldap_controls_freeA( LDAPControlA ** );
WINLDAPAPI ULONG LDAPAPI ldap_controls_freeW( LDAPControlW ** );
WINLDAPAPI ULONG LDAPAPI ldap_count_entries( LDAP *, LDAPMessage * );
WINLDAPAPI ULONG LDAPAPI ldap_count_references( LDAP *, LDAPMessage * );
WINLDAPAPI ULONG LDAPAPI ldap_count_values( PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_count_valuesA( PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_count_valuesW( PWCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_count_values_len( struct berval ** );
WINLDAPAPI ULONG LDAPAPI ldap_create_page_control( PLDAP, ULONG, struct berval *, UCHAR, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_create_page_controlA( PLDAP, ULONG, struct berval *, UCHAR, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_create_page_controlW( PLDAP, ULONG, struct berval *, UCHAR, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_create_sort_control( PLDAP, PLDAPSortKeyA *, UCHAR, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_create_sort_controlA( PLDAP, PLDAPSortKeyA *, UCHAR, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_create_sort_controlW( PLDAP, PLDAPSortKeyW *, UCHAR, PLDAPControlW * );
WINLDAPAPI INT LDAPAPI ldap_create_vlv_controlA( PLDAP, PLDAPVLVInfo, UCHAR, PLDAPControlA * );
WINLDAPAPI INT LDAPAPI ldap_create_vlv_controlW( PLDAP, PLDAPVLVInfo, UCHAR, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_delete( LDAP *, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_deleteA( LDAP *, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_deleteW( LDAP *, const PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_delete_ext( LDAP *, const PCHAR, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_delete_extA( LDAP *, const PCHAR, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_delete_extW( LDAP *, const PWCHAR, PLDAPControlW *, PLDAPControlW *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_delete_ext_s( LDAP *, const PCHAR, PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_delete_ext_sA( LDAP *, const PCHAR, PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_delete_ext_sW( LDAP *, const PWCHAR, PLDAPControlW *, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_delete_s( LDAP *, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_delete_sA( LDAP *, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_delete_sW( LDAP *, const PWCHAR );
WINLDAPAPI PCHAR LDAPAPI ldap_dn2ufn( const PCHAR );
WINLDAPAPI PCHAR LDAPAPI ldap_dn2ufnA( const PCHAR );
WINLDAPAPI PWCHAR LDAPAPI ldap_dn2ufnW( const PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_encode_sort_controlA( PLDAP, PLDAPSortKeyA *, PLDAPControlA, BOOLEAN );
WINLDAPAPI ULONG LDAPAPI ldap_encode_sort_controlW( PLDAP, PLDAPSortKeyW *, PLDAPControlW, BOOLEAN );
WINLDAPAPI PCHAR LDAPAPI ldap_err2string( ULONG );
WINLDAPAPI PCHAR LDAPAPI ldap_err2stringA( ULONG );
WINLDAPAPI PWCHAR LDAPAPI ldap_err2stringW( ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_escape_filter_element( PCHAR, ULONG, PCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_escape_filter_elementA( PCHAR, ULONG, PCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_escape_filter_elementW( PCHAR, ULONG, PWCHAR, ULONG );
WINLDAPAPI PCHAR * LDAPAPI ldap_explode_dn( const PCHAR, ULONG );
WINLDAPAPI PCHAR * LDAPAPI ldap_explode_dnA( const PCHAR, ULONG );
WINLDAPAPI PWCHAR * LDAPAPI ldap_explode_dnW( const PWCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_extended_operation( LDAP *, const PCHAR, struct berval *, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_extended_operationA( LDAP *, const PCHAR, struct berval *, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_extended_operationW( LDAP *, const PWCHAR, struct berval *, PLDAPControlW *, PLDAPControlW *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_extended_operation_sA( LDAP *, PCHAR, struct berval *, PLDAPControlA *, PLDAPControlA *, PCHAR *, struct berval ** );
WINLDAPAPI ULONG LDAPAPI ldap_extended_operation_sW( LDAP *, PWCHAR, struct berval *, PLDAPControlW *, PLDAPControlW *, PWCHAR *, struct berval ** );
WINLDAPAPI PCHAR LDAPAPI ldap_first_attribute( LDAP *, LDAPMessage *, BerElement ** );
WINLDAPAPI PCHAR LDAPAPI ldap_first_attributeA( LDAP *, LDAPMessage *, BerElement ** );
WINLDAPAPI PWCHAR LDAPAPI ldap_first_attributeW( LDAP *, LDAPMessage *, BerElement ** );
WINLDAPAPI LDAPMessage * LDAPAPI ldap_first_entry( LDAP *, LDAPMessage * );
WINLDAPAPI LDAPMessage * LDAPAPI ldap_first_reference( LDAP *, LDAPMessage * );
WINLDAPAPI ULONG LDAPAPI ldap_free_controls( LDAPControlA ** );
WINLDAPAPI ULONG LDAPAPI ldap_free_controlsA( LDAPControlA ** );
WINLDAPAPI ULONG LDAPAPI ldap_free_controlsW( LDAPControlW ** );
WINLDAPAPI PCHAR LDAPAPI ldap_get_dn( LDAP *, LDAPMessage * );
WINLDAPAPI PCHAR LDAPAPI ldap_get_dnA( LDAP *, LDAPMessage * );
WINLDAPAPI PWCHAR LDAPAPI ldap_get_dnW( LDAP *, LDAPMessage * );
WINLDAPAPI ULONG LDAPAPI ldap_get_next_page( PLDAP, PLDAPSearch, ULONG, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_get_next_page_s( PLDAP, PLDAPSearch, struct l_timeval *, ULONG, ULONG *, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_get_option( LDAP *, int, void * );
WINLDAPAPI ULONG LDAPAPI ldap_get_optionW( LDAP *, int, void * );
WINLDAPAPI ULONG LDAPAPI ldap_get_paged_count( PLDAP, PLDAPSearch, ULONG *, PLDAPMessage );
WINLDAPAPI PCHAR * LDAPAPI ldap_get_values( LDAP *, LDAPMessage *, const PCHAR );
WINLDAPAPI PCHAR * LDAPAPI ldap_get_valuesA( LDAP *, LDAPMessage *, const PCHAR );
WINLDAPAPI PWCHAR * LDAPAPI ldap_get_valuesW( LDAP *, LDAPMessage *, const PWCHAR );
WINLDAPAPI struct berval ** LDAPAPI ldap_get_values_len( LDAP *, LDAPMessage *, const PCHAR );
WINLDAPAPI struct berval ** LDAPAPI ldap_get_values_lenA( LDAP *, LDAPMessage *, const PCHAR );
WINLDAPAPI struct berval ** LDAPAPI ldap_get_values_lenW( LDAP *, LDAPMessage *, const PWCHAR );
WINLDAPAPI LDAP * LDAPAPI ldap_init( PCHAR, ULONG );
WINLDAPAPI LDAP * LDAPAPI ldap_initA( const PCHAR, ULONG );
WINLDAPAPI LDAP * LDAPAPI ldap_initW( const PWCHAR, ULONG );
WINLDAPAPI VOID LDAPAPI ldap_memfree( PCHAR );
WINLDAPAPI VOID LDAPAPI ldap_memfreeA( PCHAR );
WINLDAPAPI VOID LDAPAPI ldap_memfreeW( PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_modify( LDAP *, PCHAR, LDAPModA * [] );
WINLDAPAPI ULONG LDAPAPI ldap_modifyA( LDAP *, PCHAR, LDAPModA * [] );
WINLDAPAPI ULONG LDAPAPI ldap_modifyW( LDAP *, PWCHAR, LDAPModW * [] );
WINLDAPAPI ULONG LDAPAPI ldap_modify_ext( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_modify_extA( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_modify_extW( LDAP *, const PWCHAR, LDAPModW * [], PLDAPControlW *, PLDAPControlW *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_modify_ext_s( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_modify_ext_sA( LDAP *, const PCHAR, LDAPModA * [], PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_modify_ext_sW( LDAP *, const PWCHAR, LDAPModW * [], PLDAPControlW *, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_modify_s( LDAP *, PCHAR, LDAPModA * [] );
WINLDAPAPI ULONG LDAPAPI ldap_modify_sA( LDAP *, PCHAR, LDAPModA * [] );
WINLDAPAPI ULONG LDAPAPI ldap_modify_sW( LDAP *, PWCHAR, LDAPModW * [] );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn( LDAP *, const PCHAR, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn2( LDAP *, const PCHAR, const PCHAR, INT );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn2A( LDAP *, const PCHAR, const PCHAR, INT );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn2W( LDAP *, const PWCHAR, const PWCHAR, INT );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn2_s( LDAP *, const PCHAR, const PCHAR, INT );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn2_sA( LDAP *, const PCHAR, const PCHAR, INT );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn2_sW( LDAP *, const PWCHAR, const PWCHAR, INT );
WINLDAPAPI ULONG LDAPAPI ldap_modrdnA( LDAP *, const PCHAR, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_modrdnW( LDAP *, const PWCHAR, const PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn_s( LDAP *, const PCHAR, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn_sA( LDAP *, const PCHAR, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_modrdn_sW( LDAP *, const PWCHAR, const PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_msgfree( LDAPMessage * );
WINLDAPAPI PCHAR LDAPAPI ldap_next_attribute( LDAP *, LDAPMessage *, BerElement * );
WINLDAPAPI PCHAR LDAPAPI ldap_next_attributeA( LDAP *, LDAPMessage *, BerElement * );
WINLDAPAPI PWCHAR LDAPAPI ldap_next_attributeW( LDAP *, LDAPMessage *, BerElement * );
WINLDAPAPI LDAPMessage * LDAPAPI ldap_next_entry( LDAP *, LDAPMessage * );
WINLDAPAPI LDAPMessage * LDAPAPI ldap_next_reference( LDAP *, LDAPMessage * );
WINLDAPAPI LDAP * LDAPAPI ldap_open( PCHAR, ULONG );
WINLDAPAPI LDAP * LDAPAPI ldap_openA( const PCHAR, ULONG );
WINLDAPAPI LDAP * LDAPAPI ldap_openW( const PWCHAR, ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_parse_extended_resultA( LDAP *, LDAPMessage *, PCHAR *, struct berval **, BOOLEAN );
WINLDAPAPI ULONG LDAPAPI ldap_parse_extended_resultW( LDAP *, LDAPMessage *, PWCHAR *, struct berval **, BOOLEAN );
WINLDAPAPI ULONG LDAPAPI ldap_parse_page_control( PLDAP, PLDAPControlA *, ULONG *, struct berval ** );
WINLDAPAPI ULONG LDAPAPI ldap_parse_page_controlA( PLDAP, PLDAPControlA *, ULONG *, struct berval ** );
WINLDAPAPI ULONG LDAPAPI ldap_parse_page_controlW( PLDAP, PLDAPControlW *, ULONG *, struct berval ** );
WINLDAPAPI ULONG LDAPAPI ldap_parse_reference( LDAP *, LDAPMessage *, PCHAR ** );
WINLDAPAPI ULONG LDAPAPI ldap_parse_referenceA( LDAP *, LDAPMessage *, PCHAR ** );
WINLDAPAPI ULONG LDAPAPI ldap_parse_referenceW( LDAP *, LDAPMessage *, PWCHAR ** );
WINLDAPAPI ULONG LDAPAPI ldap_parse_result( LDAP *, LDAPMessage *, ULONG *, PCHAR *, PCHAR *, PCHAR **, PLDAPControlA **, BOOLEAN );
WINLDAPAPI ULONG LDAPAPI ldap_parse_resultA( LDAP *, LDAPMessage *, ULONG *, PCHAR *, PCHAR *, PCHAR **, PLDAPControlA **, BOOLEAN );
WINLDAPAPI ULONG LDAPAPI ldap_parse_resultW( LDAP *, LDAPMessage *, ULONG *, PWCHAR *, PWCHAR *, PWCHAR **, PLDAPControlW **, BOOLEAN );
WINLDAPAPI ULONG LDAPAPI ldap_parse_sort_control( PLDAP, PLDAPControlA *, ULONG *, PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_parse_sort_controlA( PLDAP, PLDAPControlA *, ULONG *, PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_parse_sort_controlW( PLDAP, PLDAPControlW *, ULONG *, PWCHAR * );
WINLDAPAPI INT LDAPAPI ldap_parse_vlv_controlA( PLDAP, PLDAPControlA *, PULONG, PULONG, PBERVAL *, PINT );
WINLDAPAPI INT LDAPAPI ldap_parse_vlv_controlW( PLDAP, PLDAPControlW *, PULONG, PULONG, PBERVAL *, PINT );
WINLDAPAPI void LDAPAPI ldap_perror( LDAP *, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_rename_ext( LDAP *, const PCHAR, const PCHAR, const PCHAR, INT, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_rename_extA( LDAP *, const PCHAR, const PCHAR, const PCHAR, INT, PLDAPControlA *, PLDAPControlA *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_rename_extW( LDAP *, const PWCHAR, const PWCHAR, const PWCHAR, INT, PLDAPControlW *, PLDAPControlW *, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_rename_ext_s( LDAP *, const PCHAR, const PCHAR, const PCHAR, INT, PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_rename_ext_sA( LDAP *, const PCHAR, const PCHAR, const PCHAR, INT, PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_rename_ext_sW( LDAP *, const PWCHAR, const PWCHAR, const PWCHAR, INT, PLDAPControlW *, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_result( LDAP *, ULONG, ULONG, struct l_timeval *, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_result2error( LDAP *, LDAPMessage *, ULONG );
WINLDAPAPI INT LDAPAPI ldap_sasl_bindA( LDAP *, const PCHAR, const PCHAR, const BERVAL *, PLDAPControlA *, PLDAPControlA *, int * );
WINLDAPAPI INT LDAPAPI ldap_sasl_bindW( LDAP *, const PWCHAR, const PWCHAR, const BERVAL *, PLDAPControlW *, PLDAPControlW *, int * );
WINLDAPAPI INT LDAPAPI ldap_sasl_bind_sA( LDAP *, const PCHAR, const PCHAR, const BERVAL *, PLDAPControlA *, PLDAPControlA *, PBERVAL * );
WINLDAPAPI INT LDAPAPI ldap_sasl_bind_sW( LDAP *, const PWCHAR, const PWCHAR, const BERVAL *, PLDAPControlW *, PLDAPControlW *, PBERVAL * );
WINLDAPAPI ULONG LDAPAPI ldap_search( LDAP *, PCHAR, ULONG, PCHAR, PCHAR [], ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_searchA( LDAP *, const PCHAR, ULONG, const PCHAR, PCHAR [], ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_searchW( LDAP *, const PWCHAR, ULONG, const PWCHAR, PWCHAR [], ULONG );
WINLDAPAPI ULONG LDAPAPI ldap_search_abandon_page( PLDAP, PLDAPSearch );
WINLDAPAPI ULONG LDAPAPI ldap_search_ext( LDAP *, PCHAR, ULONG, PCHAR, PCHAR [], ULONG, PLDAPControlA *, PLDAPControlA *, ULONG, ULONG, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_search_extA( LDAP *, const PCHAR, ULONG, const PCHAR, PCHAR [], ULONG, PLDAPControlA *, PLDAPControlA *, ULONG, ULONG, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_search_extW( LDAP *, const PWCHAR, ULONG, const PWCHAR, PWCHAR [], ULONG, PLDAPControlW *, PLDAPControlW *, ULONG, ULONG, ULONG * );
WINLDAPAPI ULONG LDAPAPI ldap_search_ext_s( LDAP *, PCHAR, ULONG, PCHAR, PCHAR [], ULONG, PLDAPControlA *, PLDAPControlA *, struct l_timeval *, ULONG, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_search_ext_sA( LDAP *, const PCHAR, ULONG, const PCHAR, PCHAR [], ULONG, PLDAPControlA *, PLDAPControlA *, struct l_timeval *, ULONG, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_search_ext_sW( LDAP *, const PWCHAR, ULONG, const PWCHAR, PWCHAR [], ULONG, PLDAPControlW *, PLDAPControlW *, struct l_timeval *, ULONG, LDAPMessage ** );
WINLDAPAPI PLDAPSearch LDAPAPI ldap_search_init_page( PLDAP, const PCHAR, ULONG, const PCHAR, PCHAR [], ULONG, PLDAPControlA *, PLDAPControlA *, ULONG, ULONG, PLDAPSortKey * );
WINLDAPAPI PLDAPSearch LDAPAPI ldap_search_init_pageA( PLDAP, const PCHAR, ULONG, const PCHAR, PCHAR [], ULONG, PLDAPControlA *, PLDAPControlA *, ULONG, ULONG, PLDAPSortKeyA * );
WINLDAPAPI PLDAPSearch LDAPAPI ldap_search_init_pageW( PLDAP, const PWCHAR, ULONG, const PWCHAR, PWCHAR [], ULONG, PLDAPControlW *, PLDAPControlW *, ULONG, ULONG, PLDAPSortKeyW * );
WINLDAPAPI ULONG LDAPAPI ldap_search_s( LDAP *, PCHAR, ULONG, PCHAR, PCHAR [], ULONG, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_search_sA( LDAP *, const PCHAR, ULONG, const PCHAR, PCHAR [], ULONG, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_search_sW( LDAP *, const PWCHAR, ULONG, const PWCHAR, PWCHAR [], ULONG, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_search_st( LDAP *, PCHAR, ULONG, PCHAR, PCHAR [], ULONG, struct l_timeval *, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_search_stA( LDAP *, const PCHAR, ULONG, const PCHAR, PCHAR [], ULONG, struct l_timeval *, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_search_stW( LDAP *, const PWCHAR, ULONG, const PWCHAR, PWCHAR [], ULONG, struct l_timeval *, LDAPMessage ** );
WINLDAPAPI ULONG LDAPAPI ldap_set_dbg_flags( ULONG );
WINLDAPAPI VOID LDAPAPI ldap_set_dbg_routine( DBGPRINT );
WINLDAPAPI ULONG LDAPAPI ldap_set_option( LDAP *, int, const void * );
WINLDAPAPI ULONG LDAPAPI ldap_set_optionW( LDAP *, int, const void * );
WINLDAPAPI ULONG LDAPAPI ldap_simple_bind( LDAP *, const PCHAR, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_simple_bindA( LDAP *, PCHAR, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_simple_bindW( LDAP *, PWCHAR, PWCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_simple_bind_s( LDAP *, const PCHAR, const PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_simple_bind_sA( LDAP *, PCHAR, PCHAR );
WINLDAPAPI ULONG LDAPAPI ldap_simple_bind_sW( LDAP *, PWCHAR, PWCHAR );
WINLDAPAPI LDAP * LDAPAPI ldap_sslinit( PCHAR, ULONG, int );
WINLDAPAPI LDAP * LDAPAPI ldap_sslinitA( PCHAR, ULONG, int );
WINLDAPAPI LDAP * LDAPAPI ldap_sslinitW( PWCHAR, ULONG, int );
WINLDAPAPI ULONG LDAPAPI ldap_start_tls_sA( PLDAP, PULONG, LDAPMessage **, PLDAPControlA *, PLDAPControlA * );
WINLDAPAPI ULONG LDAPAPI ldap_start_tls_sW( PLDAP, PULONG, LDAPMessage **, PLDAPControlW *, PLDAPControlW * );
WINLDAPAPI ULONG LDAPAPI ldap_startup( PLDAP_VERSION_INFO, HANDLE * );
WINLDAPAPI BOOLEAN LDAPAPI ldap_stop_tls_s( PLDAP );
WINLDAPAPI ULONG LDAPAPI ldap_ufn2dn( const PCHAR, PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_ufn2dnA( const PCHAR, PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_ufn2dnW( const PWCHAR, PWCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_unbind( LDAP * );
WINLDAPAPI ULONG LDAPAPI ldap_unbind_s( LDAP * );
WINLDAPAPI ULONG LDAPAPI ldap_value_free( PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_value_freeA( PCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_value_freeW( PWCHAR * );
WINLDAPAPI ULONG LDAPAPI ldap_value_free_len( struct berval ** );
