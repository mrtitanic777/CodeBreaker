; _aNchkstk _aFchkstk _aNrchkstk _aFrchkstk: room on the stack for a function's variables, or the end of the program
;
; A function that is compiled without /Gs calls it first: the size of its variables is in AX, and SP is that much lower afterwards. For a _fastcall
; function, which has its arguments in the other registers, the size is in CX and all others stay. 256 bytes are left for DOS and the interrupts, as
; the C library of Visual C++ 1.52c does.

SPARE   equ     256

DGROUP  group   _BSS
_BSS    segment word public 'BSS'
        extrn   _end:byte               ; (the linker's: the stack comes behind it)
_BSS    ends
        extrn   __dos_stack_top:word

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
        extrn   __amsg_exit:kind
        assume  ds:nothing, es:nothing, ss:nothing
        public  plain, fast

plain   proc    kind
        mov     bx, sp
        sub     bx, ax
        jb      full
        cmp     bx, offset DGROUP:_end+SPARE
        jb      full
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
full:   push    ss
        pop     ds
        mov     sp, ss:__dos_stack_top
        xor     ax, ax
        push    ax
        call    __amsg_exit

fast    proc    kind
        push    si
        push    bp
        mov     bp, sp
        mov     si, bp
        sub     si, cx
        jb      full
        cmp     si, offset DGROUP:_end+SPARE
        jb      full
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
