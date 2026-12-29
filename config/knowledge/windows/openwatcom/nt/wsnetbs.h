/* wsnetbs.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define NETBIOS_NAME_LENGTH 16
#define NETBIOS_UNIQUE_NAME 0x0000
#define NETBIOS_GROUP_NAME 0x0001
#define NETBIOS_TYPE_QUICK_UNIQUE 0x0002
#define NETBIOS_TYPE_QUICK_GROUP 0x0003
typedef struct sockaddr_nb { short snb_family; u_short snb_type; char snb_name[NETBIOS_NAME_LENGTH]; } SOCKADDR_NB;
typedef SOCKADDR_NB *PSOCKADDR_NB;
typedef SOCKADDR_NB *LPSOCKADDR_NB;
