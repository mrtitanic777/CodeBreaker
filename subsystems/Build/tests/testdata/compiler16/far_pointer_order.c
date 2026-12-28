/* switches: /AM /G2s /Oxs */
extern char _far *g; extern char _far *h; int _near f( void );
int a1( char _far *p, char _far *q ) { return p < q; }
int a2( char _far *p, char _far *q ) { if( p >= q ) return 5; return f(); }
int a3( char _far *p ) { if( p > g ) f(); return 2; }
int a4( int _far *p, int _far *q ) { int n = 0; while( p < q ) n += *p++; return n; }
int a5( void ) { return g <= h ? f() : 3; }
int a6( char _far *p, unsigned n ) { return p + n > g; }
int a7( char _far *p, char _far *q ) { while( p <= q ) { f(); p++; } return 0; }
