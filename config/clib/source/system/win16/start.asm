; _astart _acrtused _psp _win16_program _win16_before _win16_show _win16_line: the first instructions of a program for 16-bit Windows
;
; Windows begins here with DS and SS at DGROUP, its stack made and the variables without a value cleared. A program has to call these
; three functions before any other; what the first one gives comes in registers.

        dosseg                          ; (NULL has to be the first in DGROUP)

        extrn   __win16_start:far
        extrn   INITTASK:far, WAITEVENT:far, INITAPP:far
        public  __astart, __acrtused, __psp, __win16_program, __win16_before, __win16_show, __win16_line

__acrtused equ  9876h                   ; each object with WinMain asks for this name, and so for this module

; What Windows keeps for itself at the beginning of DGROUP: the near heap and the stack.
NULL    segment para public 'BEGDATA'
        dw      0, 0, 5, 0, 0, 0, 0, 0
NULL    ends
_DATA   segment word public 'DATA'
__psp   dw      0
__win16_program dw 0
__win16_before dw 0
__win16_show dw 0
__win16_line dd 0
_DATA   ends
CONST   segment word public 'CONST'
CONST   ends
_BSS    segment word public 'BSS'
_BSS    ends
DGROUP  group   NULL, _DATA, CONST, _BSS

START_TEXT segment word public 'CODE'
        assume  cs:START_TEXT, ds:DGROUP, es:nothing

__astart proc   far
        xor     bp, bp
        push    bp
        call    INITTASK
        or      ax, ax
        jz      over
        mov     __psp, es
        mov     __win16_program, di
        mov     __win16_before, si
        mov     __win16_show, dx
        mov     word ptr __win16_line, bx
        mov     word ptr __win16_line+2, es
        xor     ax, ax                  ; what the start of the program left in the queue
        push    ax
        call    WAITEVENT
        push    di
        call    INITAPP
        or      ax, ax
        jz      over
        call    __win16_start
over:   mov     ax, 4CFFh
        int     21h
__astart endp

START_TEXT ends
        end     __astart
