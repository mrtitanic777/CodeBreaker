; _stackavail: so many bytes of the stack are free, but for the 256 that stay for DOS and the interrupts
;
; size_t __cdecl _stackavail(void)

ifdef FAR_CODE
THERE   equ     <far>
else
THERE   equ     <near>
endif
SPARE   equ     256

DGROUP  group   _BSS
_BSS    segment word public 'BSS'
        extrn   _end:byte               ; (the linker's: the stack comes behind it)
_BSS    ends

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:nothing, es:nothing, ss:nothing
        public  __stackavail

__stackavail proc THERE
        mov     ax, sp
        sub     ax, offset DGROUP:_end+SPARE
        jnb     some
        xor     ax, ax
some:   ret
__stackavail endp

_TEXT   ends
        end
