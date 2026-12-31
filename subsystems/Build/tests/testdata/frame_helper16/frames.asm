; The routines that make a function's frame, near and far. Behind the call of one are two bytes: the words of variables, and of arguments to take off.
        .model  small
        .data
        extrn   _frames:word
        .code
        public  _near_frame, _far_frame

room    macro                           ; the variables, and SI and DI below them; then back to the function
        inc     _frames
        mov     dx, cs:[bx]
        add     bx, 2
        mov     al, dl
        xor     ah, ah
        add     ax, ax
        sub     sp, ax
        push    si
        push    di
        mov     al, dh
        xor     ah, ah
        add     ax, ax
        push    ax                      ; the bytes to take off
        call    bx
        pop     cx
        pop     di
        pop     si
        endm

_near_frame proc near
        pop     bx
        push    bp
        mov     bp, sp
        room
        mov     sp, bp
        pop     bp
        pop     bx
        add     sp, cx
        jmp     bx
_near_frame endp

_far_frame proc near
        mov     ax, ds
        nop
        pop     bx
        inc     bp
        push    bp
        mov     bp, sp
        push    ds
        mov     ds, ax
        room
        lea     sp, [bp-2]
        pop     ds
        pop     bp
        dec     bp
        pop     bx
        pop     es
        add     sp, cx
        push    es
        push    bx
        db      0CBh                    ; retf
_far_frame endp
        end
