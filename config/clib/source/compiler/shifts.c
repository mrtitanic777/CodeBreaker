/* _allshl _allshr _aullshr: 64 bits shifted, for the compiler */

/* edx:eax by cl. */
__declspec(naked) void __cdecl _allshl(void) {
    __asm {
        test cl, 0C0h
        jnz nothing
        test cl, 20h
        jnz upper
        shld edx, eax, cl
        shl eax, cl
        ret
    upper:
        mov edx, eax
        shl edx, cl                     ; (it counts by 32)
        xor eax, eax
        ret
    nothing:
        xor eax, eax
        xor edx, edx
        ret
    }
}

__declspec(naked) void __cdecl _aullshr(void) {
    __asm {
        test cl, 0C0h
        jnz nothing
        test cl, 20h
        jnz lower
        shrd eax, edx, cl
        shr edx, cl
        ret
    lower:
        mov eax, edx
        shr eax, cl
        xor edx, edx
        ret
    nothing:
        xor eax, eax
        xor edx, edx
        ret
    }
}

__declspec(naked) void __cdecl _allshr(void) {
    __asm {
        test cl, 0C0h
        jnz signs
        test cl, 20h
        jnz lower
        shrd eax, edx, cl
        sar edx, cl
        ret
    lower:
        mov eax, edx
        sar eax, cl
        sar edx, 31
        ret
    signs:
        sar edx, 31
        mov eax, edx
        ret
    }
}
