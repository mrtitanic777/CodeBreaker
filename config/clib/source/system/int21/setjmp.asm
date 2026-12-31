; _setjmp longjmp: back to a place in a function that called this one
;
; What is kept: bp, di, si, sp behind the return, ip, cs, ds. FAR_CODE and FAR_DATA are defined for memory models that have them.

ifdef FAR_CODE
        THERE   equ     far
        ARGS    equ     6
else
        THERE   equ     near
        ARGS    equ     4
endif
ifdef FAR_DATA
        RESULT  equ     ARGS+4
else
        RESULT  equ     ARGS+2
endif

        public  __setjmp, _longjmp

; es:bx: the place that the first argument leads to
to_place macro
ifdef FAR_DATA
        les     bx, dword ptr [bp+ARGS]
else
        mov     bx, [bp+ARGS]
        push    ds
        pop     es
endif
        endm

ifdef FAR_CODE
JUMP_TEXT segment word public 'CODE'
        assume  cs:JUMP_TEXT
else
_TEXT   segment word public 'CODE'
        assume  cs:_TEXT
endif

__setjmp proc   THERE
        push    bp
        mov     bp, sp
        to_place
        mov     ax, [bp]
        mov     es:[bx], ax
        mov     es:[bx+2], di
        mov     es:[bx+4], si
        lea     ax, [bp+ARGS]
        mov     es:[bx+6], ax
        mov     ax, [bp+2]
        mov     es:[bx+8], ax
ifdef FAR_CODE
        mov     ax, [bp+4]
        mov     es:[bx+10], ax
endif
        mov     es:[bx+12], ds
        xor     ax, ax
        pop     bp
        ret
__setjmp endp

_longjmp proc   THERE
        mov     bp, sp
        sub     bp, 2                   ; (as if bp had been pushed)
        to_place
        mov     ax, [bp+RESULT]
        or      ax, ax
        jnz     some
        inc     ax                      ; (0 would say that nobody jumped)
some:   mov     bp, es:[bx]
        mov     di, es:[bx+2]
        mov     si, es:[bx+4]
        mov     sp, es:[bx+6]
        mov     ds, es:[bx+12]
ifdef FAR_CODE
        push    es:[bx+10]
        push    es:[bx+8]
        retf
else
        jmp     word ptr es:[bx+8]
endif
_longjmp endp

ifdef FAR_CODE
JUMP_TEXT ends
else
_TEXT   ends
endif
        end
