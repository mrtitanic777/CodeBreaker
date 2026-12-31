; _astart _acrtused _psp _dos_stack_top: the first instructions of a DOS program
;
; DOS begins here with DS and ES at the program's prefix (PSP) and SS:SP at the end of the stack. C wants SS and DS at DGROUP, zeros
; in the variables without a value, and the memory behind the stack given back; the rest is C (start_main.c).

        dosseg

        extrn   __dos_start:far
        public  __astart, __acrtused, __psp, __dos_stack_top

__acrtused equ  9876h                   ; each object with main asks for this name, and so for this module

; What a null pointer leads to: nothing of the program stands there.
NULL    segment para public 'BEGDATA'
        dw      8 dup (0)
NULL    ends
_DATA   segment word public 'DATA'
__psp   dw      0
__dos_stack_top dw 0
_DATA   ends
CONST   segment word public 'CONST'
CONST   ends
_BSS    segment word public 'BSS'
_BSS    ends
STACK   segment para stack 'STACK'
        db      2048 dup (?)
STACK   ends
DGROUP  group   NULL, _DATA, CONST, _BSS, STACK

; (the linker's: where the variables without a value begin and end)
_BSS    segment
        extrn   _edata:byte, _end:byte
_BSS    ends

START_TEXT segment word public 'CODE'
        assume  cs:START_TEXT, ds:nothing, es:nothing, ss:nothing

__astart proc   far
        mov     dx, ds
        mov     bx, DGROUP
        mov     ax, ss                  ; the same place on the stack, seen from DGROUP
        sub     ax, bx
        mov     cl, 4
        shl     ax, cl
        cli
        mov     ss, bx
        add     sp, ax
        sti
        and     sp, 0FFFEh
        mov     ds, bx
        assume  ds:DGROUP
        cld
        mov     es, bx
        mov     di, offset DGROUP:_edata
        mov     cx, offset DGROUP:_end
        sub     cx, di
        xor     ax, ax
        rep     stosb
        mov     __psp, dx
        mov     __dos_stack_top, sp
        mov     ax, sp                  ; how much the program needs, in paragraphs from its prefix on
        add     ax, 15
        shr     ax, cl
        add     bx, ax
        sub     bx, dx
        mov     es, dx
        mov     ah, 4Ah
        int     21h
        xor     bp, bp
        call    __dos_start
__astart endp

START_TEXT ends
        end     __astart
