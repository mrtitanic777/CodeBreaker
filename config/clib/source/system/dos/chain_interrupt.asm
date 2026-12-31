; _chain_intr: a handler of an interrupt goes on as another one
;
; void __cdecl _chain_intr(void (__interrupt __far *handler)()): only an __interrupt function may call it. That one has put on the stack what the processor's
; registers were, from ax to es, and has bp there. The other handler finds everything as if the interrupt had called it.

ifdef FAR_CODE
THERE   equ     <far>
FIRST   equ     4
else
THERE   equ     <near>
FIRST   equ     2
endif

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:nothing, es:nothing, ss:nothing
        public  __chain_intr

__chain_intr proc THERE
        mov     bx, sp
        mov     cx, ss:[bx+FIRST]
        mov     ax, ss:[bx+FIRST+2]
        mov     sp, bp
        xchg    cx, [bp+10h]            ; the handler's address stands where cx and ax were, right before the interrupt's own way back
        xchg    ax, [bp+12h]
        pop     es
        pop     ds
        pop     di
        pop     si
        pop     bp
        pop     bx                      ; (sp)
        pop     bx
        pop     dx
        cli
        retf
__chain_intr endp

_TEXT   ends
        end
