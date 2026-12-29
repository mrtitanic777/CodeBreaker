/* mswsock.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define SO_CONNDATA 0x7000
#define SO_CONNOPT 0x7001
#define SO_DISCDATA 0x7002
#define SO_DISCOPT 0x7003
#define SO_CONNDATALEN 0x7004
#define SO_CONNOPTLEN 0x7005
#define SO_DISCDATALEN 0x7006
#define SO_DISCOPTLEN 0x7007
#define SO_OPENTYPE 0x7008
#define SO_MAXDG 0x7009
#define SO_MAXPATHDG 0x700A
#define SO_UPDATE_ACCEPT_CONTEXT 0x700B
#define SO_CONNECT_TIME 0x700C
#define SO_SYNCHRONOUS_ALERT 0x10
#define SO_SYNCHRONOUS_NONALERT 0x20
#define TCP_BSDURGENT 0x7000
typedef struct _TRANSMIT_FILE_BUFFERS { LPVOID Head; DWORD HeadLength; LPVOID Tail; DWORD TailLength; } TRANSMIT_FILE_BUFFERS;
typedef TRANSMIT_FILE_BUFFERS *PTRANSMIT_FILE_BUFFERS;
typedef TRANSMIT_FILE_BUFFERS *LPTRANSMIT_FILE_BUFFERS;
typedef struct _TRANSMIT_PACKETS_ELEMENT { ULONG dwElFlags; ULONG cLength; union { struct { LARGE_INTEGER nFileOffset; HANDLE hFile; }; PVOID pBuffer; }; } TRANSMIT_PACKETS_ELEMENT;
typedef TRANSMIT_PACKETS_ELEMENT *PTRANSMIT_PACKETS_ELEMENT;
typedef TRANSMIT_PACKETS_ELEMENT *LPTRANSMIT_PACKETS_ELEMENT;
typedef struct { int result; ULONG fds; INT timeout; WSAPOLLFD fdArray[1]; } WSAPOLLDATA;
typedef WSAPOLLDATA *LPWSAPOLLDATA;
typedef struct { LPWSAMSG lpMsg; DWORD dwFlags; LPDWORD lpNumberOfBytesSent; LPWSAOVERLAPPED lpOverlapped; LPWSAOVERLAPPED_COMPLETION_ROUTINE lpCompletionRoutine; } WSASENDMSG;
typedef WSASENDMSG *LPWSASENDMSG;
typedef NLA_BLOB_DATA_TYPE *PNLA_BLOB_DATA_TYPE;
typedef NLA_CONNECTIVITY_TYPE *PNLA_CONNECTIVITY_TYPE;
typedef NLA_INTERNET *PNLA_INTERNET;
typedef struct _NLA_BLOB { struct { NLA_BLOB_DATA_TYPE type; DWORD dwSize; DWORD nextOffset; } header; union { CHAR rawData[1]; struct { DWORD dwType; DWORD dwSpeed; CHAR adapterName[1]; } interfaceData; struct { CHAR information[1]; } locationData; struct { NLA_CONNECTIVITY_TYPE type; NLA_INTERNET internet; } connectivity; struct { struct { DWORD speed; DWORD type; DWORD state; WCHAR machineName[256]; WCHAR sharedAdapterName[256]; } remote; } ICS; } data; } NLA_BLOB;
typedef NLA_BLOB *PNLA_BLOB;
typedef NLA_BLOB *LPNLA_BLOB;
BOOL PASCAL AcceptEx( SOCKET, SOCKET, PVOID, DWORD, DWORD, DWORD, LPDWORD, LPOVERLAPPED );
VOID PASCAL GetAcceptExSockaddrs( PVOID, DWORD, DWORD, DWORD, struct sockaddr **, LPINT, struct sockaddr **, LPINT );
BOOL PASCAL TransmitFile( SOCKET, HANDLE, DWORD, DWORD, LPOVERLAPPED, LPTRANSMIT_FILE_BUFFERS, DWORD );
int PASCAL WSARecvEx( SOCKET, CHAR *, INT, INT * );
int PASCAL WSARecvEx( SOCKET, char *, int, int * );
