/* switches: /O1 /Gz; /O2 /Gz */
typedef void *HANDLE; typedef unsigned long DWORD; typedef int BOOL;
__declspec(dllimport) HANDLE __stdcall OpenThing(const char *, DWORD); __declspec(dllimport) BOOL __stdcall CloseThing(HANDLE); __declspec(dllimport) DWORD __stdcall LastFault(void);
__declspec(dllimport) long __stdcall SendThing(HANDLE, unsigned, unsigned, long);
HANDLE instance; static int counted; struct state { HANDLE h; DWORD flags; int busy; }; struct state now;
BOOL entry(HANDLE h, DWORD reason, void *reserved) { if (reason == 1) instance = h; return 1; }
BOOL open_and_close(const char *name) { HANDLE h = OpenThing(name, 0); if (h == 0) return 0; CloseThing(h); return 1; }
DWORD open_or_fault(const char *name, HANDLE *out) { HANDLE h = OpenThing(name, 2); if (!h) return LastFault(); *out = h; return 0; }
void close_state(struct state *s) { if (s->h) { CloseThing(s->h); s->h = 0; } s->busy = 0; }
long send_two(HANDLE h, int a) { SendThing(h, 0x400, a, 0); return SendThing(h, 0x401, 0, a); }
int next_number(void) { return ++counted; }
long procedure(HANDLE h, unsigned m, unsigned w, long l) { switch (m) { case 1: now.h = h; return 0; case 2: now.h = 0; return 0; case 0x111: if ((w & 0xFFFF) == 7) SendThing(h, 0x10, 0, 0); return 1; } return SendThing(h, m, w, l); }
int with_flags(struct state *s, DWORD f) { if ((s->flags & f) == f) return 1; s->flags |= f; return 0; }
