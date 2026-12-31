; _stackavail: so many bytes of the stack are free
;
; size_t __cdecl _stackavail(void). Each task's stack segment says at its beginning how far the stack may go; so this serves a DLL, too.

LEAST   equ     <ss:[0Ah]>
ifdef FAR_CODE
THERE   equ     <far>
else
THERE   equ     <near>
endif

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:nothing, es:nothing, ss:nothing
        public  __stackavail

__stackavail proc THERE
        mov     ax, sp
        sub     ax, LEAST
        jnb     some
        xor     ax, ax
some:   ret
__stackavail endp

_TEXT   ends
        end
