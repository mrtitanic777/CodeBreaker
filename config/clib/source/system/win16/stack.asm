; _aNchkstk _aFchkstk _aNrchkstk _aFrchkstk: room on the stack for a function's variables, or the end of the program
;
; A function that is compiled without /Gs calls it first: the size of its variables is in AX, and SP is that much lower afterwards. For a _fastcall
; function, which has its arguments in the other registers, the size is in CX and all others stay. Each task's stack segment says at its beginning how
; far the stack may go, how far it went and where it began; so this serves a DLL, too, which has the stack of the program that calls it.

LEAST   equ     <ss:[0Ah]>
REACHED equ     <ss:[0Ch]>
TOP     equ     <ss:[0Eh]>

        extrn   FATALAPPEXIT:far

ifdef FAR_CODE
CODE    segment word public 'CODE'
plain   equ     <__aFchkstk>
fast    equ     <__aFrchkstk>
kind    equ     <far>
else
_TEXT   segment word public 'CODE'
plain   equ     <__aNchkstk>
fast    equ     <__aNrchkstk>
kind    equ     <near>
endif
        assume  ds:nothing, es:nothing, ss:nothing
        public  plain, fast

plain   proc    kind
        mov     bx, sp
        sub     bx, ax
        jb      full
        cmp     bx, LEAST
        jb      full
        cmp     bx, REACHED
        jae     room
        mov     REACHED, bx
room:
        pop     cx                      ; where to go on
ifdef FAR_CODE
        pop     dx
        sub     sp, ax
        push    dx
        push    cx
        ret
else
        sub     sp, ax
        jmp     cx
endif
plain   endp

; It is over: the stack is taken from its beginning again.
text    db      'stack overflow', 0
full:   mov     sp, TOP
        xor     ax, ax
        push    ax
        push    cs
        mov     ax, offset text
        push    ax
        call    FATALAPPEXIT

fast    proc    kind
        push    si
        push    bp
        mov     bp, sp
        mov     si, bp
        sub     si, cx
        jb      full
        cmp     si, LEAST
        jb      full
        cmp     si, REACHED
        jae     space
        mov     REACHED, si
space:
        mov     sp, si                  ; what is on the stack goes down with it: SI, BP and where to go on
        mov     cx, [bp]
        mov     ss:[si], cx
        mov     cx, [bp+2]
        mov     ss:[si+2], cx
        mov     cx, [bp+4]
        mov     ss:[si+4], cx
ifdef FAR_CODE
        mov     cx, [bp+6]
        mov     ss:[si+6], cx
endif
        pop     bp
        pop     si
        ret
fast    endp

ifdef FAR_CODE
CODE    ends
else
_TEXT   ends
endif
        end
