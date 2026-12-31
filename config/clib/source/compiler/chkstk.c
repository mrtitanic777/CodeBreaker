/* _chkstk _alloca_probe: room on the stack, for the compiler */

/* Lowers the stack by eax. Windows makes it larger when the page below the last one is touched, so each is, one after the other. */
#define ROOM                                                    \
    __asm push ecx                                              \
    __asm lea ecx, [esp + 8]                                    \
    __asm more:                                                 \
    __asm cmp eax, 1000h                                        \
    __asm jb last                                               \
    __asm sub ecx, 1000h                                        \
    __asm sub eax, 1000h                                        \
    __asm test dword ptr [ecx], eax                             \
    __asm jmp more                                              \
    __asm last:                                                 \
    __asm sub ecx, eax                                          \
    __asm test dword ptr [ecx], eax                             \
    __asm mov eax, esp                                          \
    __asm mov esp, ecx                                          \
    __asm mov ecx, dword ptr [eax]                              \
    __asm push dword ptr [eax + 4]                              \
    __asm ret

__declspec(naked) void __cdecl _chkstk(void) { ROOM }
__declspec(naked) void __cdecl _alloca_probe(void) { ROOM }
