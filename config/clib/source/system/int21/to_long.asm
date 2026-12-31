; _aNftol _aFftol: a floating number becomes a whole one of 4 bytes, near and far code
;
; The compiler calls it with the number on the coprocessor's stack and takes DX:AX. What is behind the point is cut off. Each instruction of the
; coprocessor waits, so that it may be computed without one.

ifdef FAR_CODE
CODE    segment word public 'CODE'
to_long equ     <__aFftol>
kind    equ     <far>
else
_TEXT   segment word public 'CODE'
to_long equ     <__aNftol>
kind    equ     <near>
endif
        assume  ds:nothing, es:nothing, ss:nothing
        public  to_long

to_long proc    kind
        push    bp
        mov     bp, sp
        sub     sp, 12
        fstcw   word ptr [bp-2]
        fwait
        mov     ax, [bp-2]
        or      ah, 0Ch                 ; cut off
        mov     [bp-4], ax
        fldcw   word ptr [bp-4]
        fistp   qword ptr [bp-12]
        fldcw   word ptr [bp-2]
        fwait
        mov     ax, [bp-12]
        mov     dx, [bp-10]
        mov     sp, bp
        pop     bp
        ret
to_long endp

ifdef FAR_CODE
CODE    ends
else
_TEXT   ends
endif
        end
