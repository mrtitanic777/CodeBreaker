/* winber.h: declarations of Open Watcom's header (../LICENSE.txt; made by subsystems/Source/tests/shipped_headers_test.cpp) */
#define LBER_ERROR 0xFFFFFFFFL
#define LBER_DEFAULT 0xFFFFFFFFL
WINBERAPI BerElement * BERAPI ber_alloc_t( INT );
WINBERAPI BERVAL * BERAPI ber_bvdup( BERVAL * );
WINBERAPI VOID BERAPI ber_bvecfree( PBERVAL * );
WINBERAPI VOID BERAPI ber_bvfree( BERVAL * );
WINBERAPI ULONG BERAPI ber_first_element( BerElement *, ULONG *, CHAR ** );
WINBERAPI INT BERAPI ber_flatten( BerElement *, PBERVAL * );
WINBERAPI VOID BERAPI ber_free( BerElement *, INT );
WINBERAPI BerElement * BERAPI ber_init( BERVAL * );
WINBERAPI ULONG BERAPI ber_next_element( BerElement *, ULONG *, CHAR * );
WINBERAPI ULONG BERAPI ber_peek_tag( BerElement *, ULONG * );
WINBERAPI INT BERAPI ber_printf( BerElement *, PCHAR, ... );
WINBERAPI ULONG BERAPI ber_scanf( BerElement *, PCHAR, ... );
WINBERAPI ULONG BERAPI ber_skip_tag( BerElement *, ULONG * );
