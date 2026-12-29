/* in6addr.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
typedef struct in6_addr { union { UCHAR Byte[16]; USHORT Word[8]; } u; } IN6_ADDR;
typedef IN6_ADDR *PIN6_ADDR;
typedef IN6_ADDR *LPIN6_ADDR;
