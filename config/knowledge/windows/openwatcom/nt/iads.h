/* iads.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef LPWSTR *PADS_DN_STRING;
typedef LPWSTR *PADS_CASE_EXACT_STRING;
typedef LPWSTR *PADS_CASE_IGNORE_STRING;
typedef LPWSTR *PADS_PRINTABLE_STRING;
typedef LPWSTR *PADS_NUMERIC_STRING;
typedef LPWSTR *PADS_OBJECT_CLASS;
typedef DWORD *LPNDS_BOOLEAN;
typedef DWORD *PADS_INTEGER;
typedef SYSTEMTIME *PADS_UTC_TIME;
typedef LARGE_INTEGER *PADS_LARGE_INTEGER;
typedef HANDLE *PADS_SEARCH_HANDLE;
#define ADS_ATTR_CLEAR 1L
#define ADS_ATTR_UPDATE 2L
#define ADS_ATTR_APPEND 3L
#define ADS_ATTR_DELETE 4L
#define ADS_EXT_MINEXTDISPID 1
#define ADS_EXT_MAXEXTDISPID 16777215
#define ADS_EXT_INITCREDENTIALS 1
#define ADS_EXT_INITIALIZE_COMPLETE 2
typedef struct { DWORD dwLength; LPBYTE lpValue; } ADS_OCTET_STRING;
typedef ADS_OCTET_STRING *PADS_OCTET_STRING;
typedef struct { DWORD dwLength; LPBYTE lpValue; } ADS_NT_SECURITY_DESCRIPTOR;
typedef ADS_NT_SECURITY_DESCRIPTOR *PADS_NT_SECURITY_DESCRIPTOR;
typedef struct { DWORD dwLength; LPBYTE lpValue; } ADS_PROV_SPECIFIC;
typedef ADS_PROV_SPECIFIC *PADS_PROV_SPECIFIC;
typedef struct _ADS_CASEIGNORE_LIST{ struct _ADS_CASEIGNORE_LIST *Next; LPWSTR String; } ADS_CASEIGNORE_LIST;
typedef ADS_CASEIGNORE_LIST *PADS_CASEIGNORE_LIST;
typedef struct _ADS_OCTET_LIST { struct _ADS_OCTET_LIST *Next; DWORD Length; BYTE *Data; } ADS_OCTET_LIST;
typedef ADS_OCTET_LIST *PADS_OCTET_LIST;
typedef struct { DWORD Type; LPWSTR VolumeName; LPWSTR Path; } ADS_PATH;
typedef ADS_PATH *PADS_PATH;
typedef struct { LPWSTR PostalAddress[6]; } ADS_POSTALADDRESS;
typedef ADS_POSTALADDRESS *PADS_POSTALADDRESS;
typedef struct { DWORD WholeSeconds; DWORD EventID; } ADS_TIMESTAMP;
typedef ADS_TIMESTAMP *PADS_TIMESTAMP;
typedef struct { DWORD RemoteID; LPWSTR ObjectName; } ADS_BACKLINK;
typedef ADS_BACKLINK *PADS_BACKLINK;
typedef struct { LPWSTR ObjectName; DWORD Level; DWORD Interval; } ADS_TYPEDNAME;
typedef ADS_TYPEDNAME *PADS_TYPEDNAME;
typedef struct { LPWSTR ObjectName; DWORD Amount; } ADS_HOLD;
typedef ADS_HOLD *PADS_HOLD;
typedef struct { DWORD AddressType; DWORD AddressLength; BYTE *Address; } ADS_NETADDRESS;
typedef ADS_NETADDRESS *PADS_NETADDRESS;
typedef struct { LPWSTR ServerName; DWORD ReplicaType; DWORD ReplicaNumber; DWORD Count; PADS_NETADDRESS ReplicaAddressHints; } ADS_REPLICAPOINTER;
typedef ADS_REPLICAPOINTER *PADS_REPLICAPOINTER;
typedef struct { LPWSTR TelephoneNumber; DWORD NumberOfBits; LPBYTE Parameters; } ADS_FAXNUMBER;
typedef ADS_FAXNUMBER *PADS_FAXNUMBER;
typedef struct { LPWSTR Address; DWORD Type; } ADS_EMAIL;
typedef ADS_EMAIL *PADS_EMAIL;
typedef struct { DWORD dwLength; LPBYTE lpBinaryValue; LPWSTR pszDNString; } ADS_DN_WITH_BINARY;
typedef ADS_DN_WITH_BINARY *PADS_DN_WITH_BINARY;
typedef struct { LPWSTR pszStringValue; LPWSTR pszDNString; } ADS_DN_WITH_STRING;
typedef ADS_DN_WITH_STRING *PADS_DN_WITH_STRING;
typedef struct _adsvalue { ADSTYPE dwType; union { ADS_DN_STRING DNString; ADS_CASE_EXACT_STRING CaseExactString; ADS_CASE_IGNORE_STRING CaseIgnoreString; ADS_PRINTABLE_STRING PrintableString; ADS_NUMERIC_STRING NumericString; ADS_BOOLEAN Boolean; ADS_INTEGER Integer; ADS_OCTET_STRING OctetString; ADS_UTC_TIME UTCTime; ADS_LARGE_INTEGER LargeInteger; ADS_OBJECT_CLASS ClassName; ADS_PROV_SPECIFIC ProviderSpecific; PADS_CASEIGNORE_LIST pCaseIgnoreList; PADS_OCTET_LIST pOctetList; PADS_PATH pPath; PADS_POSTALADDRESS pPostalAddress; ADS_TIMESTAMP Timestamp; ADS_BACKLINK BackLink; PADS_TYPEDNAME pTypedName; ADS_HOLD Hold; PADS_NETADDRESS pNetAddress; PADS_REPLICAPOINTER pReplicaPointer; PADS_FAXNUMBER pFaxNumber; ADS_EMAIL Email; ADS_NT_SECURITY_DESCRIPTOR SecurityDescriptor; PADS_DN_WITH_BINARY pDNWithBinary; PADS_DN_WITH_STRING pDNWithString; }; } ADSVALUE;
typedef ADSVALUE *PADSVALUE;
typedef ADSVALUE *LPADSVALUE;
typedef struct _ads_attr_info { LPWSTR pszAttrName; DWORD dwControlCode; ADSTYPE dwADsType; PADSVALUE pADsValues; DWORD dwNumValues; } ADS_ATTR_INFO;
typedef ADS_ATTR_INFO *PADS_ATTR_INFO;
typedef struct _ads_object_info { LPWSTR pszRDN; LPWSTR pszObjectDN; LPWSTR pszParentDN; LPWSTR pszSchemaDN; LPWSTR pszClassName; } ADS_OBJECT_INFO;
typedef ADS_OBJECT_INFO *PADS_OBJECT_INFO;
typedef ADS_STATUSENUM *PADS_STATUS;
typedef struct ads_searchpref_info { ADS_SEARCHPREF dwSearchPref; ADSVALUE vValue; ADS_STATUS dwStatus; } ADS_SEARCHPREF_INFO;
typedef ADS_SEARCHPREF_INFO *PADS_SEARCHPREF_INFO;
typedef ADS_SEARCHPREF_INFO *LPADS_SEARCHPREF_INFO;
typedef struct ads_search_column { LPWSTR pszAttrName; ADSTYPE dwADsType; PADSVALUE pADsValues; DWORD dwNumValues; HANDLE hReserved; } ADS_SEARCH_COLUMN;
typedef ADS_SEARCH_COLUMN *PADS_SEARCH_COLUMN;
typedef struct _ads_attr_def { LPWSTR pszAttrName; ADSTYPE dwADsType; DWORD dwMinRange; DWORD dwMaxRange; BOOL fMultiValued; } ADS_ATTR_DEF;
typedef ADS_ATTR_DEF *PADS_ATTR_DEF;
typedef struct _ads_class_def { LPWSTR pszClassName; DWORD dwMandatoryAttrs; LPWSTR *ppszMandatoryAttrs; DWORD optionalAttrs; LPWSTR **ppszOptionalAttrs; DWORD dwNamingAttrs; LPWSTR **ppszNamingAttrs; DWORD dwSuperClasses; LPWSTR **ppszSuperClasses; BOOL fIsContainer; } ADS_CLASS_DEF;
typedef ADS_CLASS_DEF *PADS_CLASS_DEF;
typedef struct _ads_sortkey { LPWSTR pszAttrType; LPWSTR pszReserved; BOOLEAN fReverseorder; } ADS_SORTKEY;
typedef ADS_SORTKEY *PADS_SORTKEY;
typedef struct _ads_vlv { DWORD dwBeforeCount; DWORD dwAfterCount; DWORD dwOffset; DWORD dwContentCount; LPWSTR pszTarget; DWORD dwContextIDLength; LPBYTE lpContextID; } ADS_VLV;
typedef ADS_VLV *PADS_VLV;
