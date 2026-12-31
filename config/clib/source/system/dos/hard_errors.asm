; _harderr _hardresume _hardretn: what the program does when a disk or a printer does not answer
;
; void __cdecl _harderr(void (__far __cdecl *handler)(unsigned device, unsigned error, unsigned __far *driver));
; void __cdecl _hardresume(int answer);          the handler tells DOS to go on so: _HARDERR_RETRY and its kin
; void __cdecl _hardretn(int error);             the handler goes back to the program, whose call of DOS gives this error
;
; DOS calls interrupt 24h with the error in DI, more about it in AX, and the driver at BP:SI. On the stack are then its own way back, the registers that the
; program had when it called DOS (AX BX CX DX SI DI BP DS ES), and the way back to there. DOS itself may be called with functions up to 0Ch alone.

ifdef FAR_CODE
THERE   equ     <far>
FIRST   equ     4
else
THERE   equ     <near>
FIRST   equ     2
endif

DGROUP  group   _DATA
_DATA   segment word public 'DATA'
handler dd      0
_DATA   ends

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:nothing, es:nothing, ss:nothing
        public  __harderr, __hardresume, __hardretn

; (here, for the handler has another data segment in DS)
its_sp  dw      0
; the functions below 38h that give 0FFh in AL for an error, a bit for each
says_ff dw      8000h, 10CFh, 2A08h, 0048h

called  proc    far
        push    bx
        push    cx
        push    dx
        push    si
        push    di
        push    bp
        push    ds
        push    es
        mov     cs:its_sp, sp
        mov     bx, DGROUP
        mov     ds, bx
        cld
        push    bp
        push    si
        push    di
        push    ax
        call    ds:handler
        xor     ax, ax                  ; it came back: _HARDERR_IGNORE
answer:: mov    sp, cs:its_sp
        pop     es
        pop     ds
        pop     bp
        pop     di
        pop     si
        pop     dx
        pop     cx
        pop     bx
        iret
called  endp

__harderr proc  THERE
        mov     bx, sp
        mov     ax, ss:[bx+FIRST]
        mov     dx, ss:[bx+FIRST+2]
        push    ds
        mov     bx, DGROUP
        mov     ds, bx
        mov     word ptr ds:handler, ax
        mov     word ptr ds:handler+2, dx
        push    cs
        pop     ds
        mov     dx, offset called
        mov     ax, 2524h
        int     21h
        pop     ds
        ret
__harderr endp

__hardresume proc THERE
        mov     bx, sp
        mov     ax, ss:[bx+FIRST]
        jmp     answer
__hardresume endp

__hardretn proc THERE
        mov     bx, sp
        mov     ax, ss:[bx+FIRST]
        mov     sp, cs:its_sp
        add     sp, 8*2+6               ; what is saved above, and the way back to DOS
        mov     bp, sp
        mov     bl, [bp+1]              ; the function that the program called
        cmp     bl, 38h
        jb      older
        mov     [bp], ax
        or      byte ptr [bp+22], 1     ; the carry flag
        jmp     short told
older:  mov     cl, bl
        and     cl, 15
        shr     bl, 1                   ; (a word for 16 functions)
        shr     bl, 1
        shr     bl, 1
        and     bx, 6
        mov     dx, cs:says_ff[bx]
        shr     dx, cl
        shr     dx, 1
        jnc     told                    ; (it has no way to tell an error)
        mov     byte ptr [bp], 0FFh
told:   mov     ah, 54h                 ; (with a call of a later function DOS is as before)
        int     21h
        pop     ax
        pop     bx
        pop     cx
        pop     dx
        pop     si
        pop     di
        pop     bp
        pop     ds
        pop     es
        iret
__hardretn endp

_TEXT   ends
        end
