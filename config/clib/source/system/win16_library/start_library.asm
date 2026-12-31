; _acrtused _psp _win16_program _win16_is_ready: the first instructions of a library (DLL) for 16-bit Windows
;
; Windows begins here when the first program takes the library, on that program's stack: DI is the library, DS its data segment, CX the size of the
; near heap that its .def file asks for, and ES:SI the command line. What is given back in AX says whether the library may be used.

        dosseg                          ; (NULL has to be the first in DGROUP)

        extrn   __win16_start:far
        extrn   LIBMAIN:far, WEP:far    ; (WEP for the linker alone: the .def file exports it, and nothing here calls it)
        extrn   LOCALINIT:far, GETCURRENTPDB:far
        public  __acrtused, __psp, __win16_program, __win16_is_ready

__acrtused equ  9876h                   ; each object with LibMain asks for this name, and so for this module

; What Windows keeps for itself at the beginning of DGROUP: the near heap.
NULL    segment para public 'BEGDATA'
        dw      0, 0, 5, 0, 0, 0, 0, 0
NULL    ends
_DATA   segment word public 'DATA'
__psp   dw      0
__win16_program dw 0
__win16_is_ready dw 0                   ; WEP may be called for a library whose start was never reached
_DATA   ends
CONST   segment word public 'CONST'
CONST   ends
_BSS    segment word public 'BSS'
_BSS    ends
DGROUP  group   NULL, _DATA, CONST, _BSS

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:DGROUP, es:nothing

start   proc    far
        push    si
        push    di
        mov     __win16_program, di
        push    di                      ; LibMain(library, data segment, size of the heap, command line)
        push    ds
        push    cx
        push    es
        push    si
        jcxz    no_heap
        push    ds
        xor     ax, ax
        push    ax
        push    cx
        call    LOCALINIT
        or      ax, ax
        jz      failed
no_heap:
        call    GETCURRENTPDB           ; the program that takes the library: its environment is read
        mov     __psp, ax
        call    __win16_start
        mov     __win16_is_ready, 1
        call    LIBMAIN
        pop     di
        pop     si
        ret
failed: add     sp, 10
        pop     di
        pop     si
        ret
start   endp

_TEXT   ends
        end     start
