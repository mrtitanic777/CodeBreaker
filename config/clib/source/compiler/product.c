/* _allmul: 64 bits times 64 bits, for the compiler */

/* The numbers are on the stack and are taken off; the result: edx:eax. The upper halves count only in the upper half of it. */
__declspec(naked) void __cdecl _allmul(void) {
    __asm {
        mov eax, [esp + 8]
        imul eax, [esp + 12]
        mov ecx, [esp + 16]
        imul ecx, [esp + 4]
        add ecx, eax
        mov eax, [esp + 4]
        mul dword ptr [esp + 12]
        add edx, ecx
        ret 16
    }
}
