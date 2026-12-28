/* sddl.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define SDDL_REVISION_1 1L
#define SDDL_ALIAS_SIZE 2
WINADVAPI BOOL WINAPI ConvertSecurityDescriptorToStringSecurityDescriptorA( PSECURITY_DESCRIPTOR, DWORD, SECURITY_INFORMATION, LPSTR *, PULONG );
WINADVAPI BOOL WINAPI ConvertSecurityDescriptorToStringSecurityDescriptorW( PSECURITY_DESCRIPTOR, DWORD, SECURITY_INFORMATION, LPWSTR *, PULONG );
WINADVAPI BOOL WINAPI ConvertSidToStringSidA( PSID, LPSTR * );
WINADVAPI BOOL WINAPI ConvertSidToStringSidW( PSID, LPWSTR * );
WINADVAPI BOOL WINAPI ConvertStringSecurityDescriptorToSecurityDescriptorA( LPCSTR, DWORD, PSECURITY_DESCRIPTOR *, PULONG );
WINADVAPI BOOL WINAPI ConvertStringSecurityDescriptorToSecurityDescriptorW( LPCWSTR, DWORD, PSECURITY_DESCRIPTOR *, PULONG );
WINADVAPI BOOL WINAPI ConvertStringSidToSidA( LPCSTR, PSID * );
WINADVAPI BOOL WINAPI ConvertStringSidToSidW( LPCWSTR, PSID * );
