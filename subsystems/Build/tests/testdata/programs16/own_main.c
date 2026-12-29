/* switches: /AM /G2s /Oxs; /AS /G2s /Od; /AL /G0s /Ox; /AM /G2s /Ox /Gc; /AM /G2s /Ox /Gr; /AMw /G3s /Oxs */
/* A program with its own main, which is _cdecl whatever /Gc and /Gr say, and WinMain. */
unsigned _cdecl results[40]; int n; void _far put(unsigned v) { results[n++] = v; }
int main(int argc, char **argv) { static int times; times += argc; put(times); if (argv) put(argv[0][0]); return times > 6 ? argc * 10 : main(argc + 1, argv); }
int _far _pascal WinMain(unsigned instance, unsigned previous, char _far *line, int show) { return instance - previous + line[1] + show; }
int after(int a, int b) { return a * 3 - b; }
void _far _cdecl start(void) { static char *words[2] = { "word", 0 }; put(main(1, 0)); put(main(2, words)); put(WinMain(50, 7, "abc", 2)); put(after(9, 4)); }
