/* switches: /AM /G2s /Oxs */
extern char _based(_segname("OTHER")) seg[]; extern int _based(_segname("OTHER")) n; extern long _based(_segname("OTHER")) l;
extern int _near f( void _far * );
#define W (*(int _far *)(seg + 0))
#define P (*(char * _far *)(seg + 4))
int a1( void ) { return W; }
void a2( int v ) { W = v; }
int a3( void ) { if( W == 0 && P == 0 ) return 2; return 3; }
int a4( int i ) { return seg[i]; }
int a5( void ) { return n; }
void a6( int v ) { n = v; n++; }
long a7( void ) { return l; }
int a8( void ) { return f( &n ); }
void a9( void ) { P = P + 1; }
int b1( void ) { W = f( 0 ); if( W == 0 ) P = 0; return W; }
