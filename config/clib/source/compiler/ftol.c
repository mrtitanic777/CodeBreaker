/* _ftol: a whole number from one with a point, for the compiler */

/* The number is in the processor for numbers and is taken off; what is behind its point is cut. The result: edx:eax. */
__declspec(naked) void __cdecl _ftol(void) {
    __asm {
        push ecx
        sub esp, 12
        fnstcw word ptr [esp]
        mov ax, [esp]
        or ah, 0Ch                      ; cut, do not round
        mov [esp + 2], ax
        fldcw word ptr [esp + 2]
        fistp qword ptr [esp + 4]
        fldcw word ptr [esp]
        mov eax, [esp + 4]
        mov edx, [esp + 8]
        add esp, 12
        pop ecx
        ret
    }
}
