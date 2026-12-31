; The program that stands behind packed code: my own. In: DS = ES = PSP, CS:0 the head, SS:SP far enough above.
        .8086
_TEXT   segment byte public 'CODE'
        assume  cs:_TEXT
start_ip dw 0
start_cs dw 0
kept_ax dw 0
block   dw 0
its_sp  dw 0
its_ss  dw 0
dest    dw 0
mark    dw 4252h
begin:  mov     cs:kept_ax, ax
        mov     bp, es
        add     bp, 10h                 ; BP: where the program was loaded
        push    es
        mov     bx, cs                  ; BX: the end of the packed bytes
        mov     cx, cs:block
        mov     dx, cx
        shr     dx, 1
        shr     dx, 1
        shr     dx, 1
        shr     dx, 1
        add     dx, bx                  ; behind this block (its size is of whole paragraphs)
        mov     ax, cs:dest
        add     ax, bp                  ; the end of the unpacked bytes
        cmp     ax, dx
        jae     far_enough
        mov     ax, dx
far_enough:
        push    cs
        pop     ds
        mov     es, ax
        xor     si, si
        xor     di, di
        cld
        rep     movsb                   ; out of the way of what is unpacked
        push    ax
        mov     ax, offset moved
        push    ax
        retf
moved:  mov     ax, cs:dest
        add     ax, bp
        xor     di, di
        call    one_back                ; AX:DI, the last byte
        mov     es, ax
        mov     ax, bx
        xor     si, si
        xchg    si, di
        call    one_back
        mov     ds, ax
        xchg    si, di
        std
skip:   lodsb                           ; FFh fills the last paragraph
        cmp     al, 0FFh
        je      skip
        inc     si
next:   mov     ax, ds                  ; both offsets as high as they go: a part has less than 64 KB
        xchg    si, di
        call    high_offset
        xchg    si, di
        mov     ds, ax
        mov     ax, es
        call    high_offset
        mov     es, ax
        lodsb
        mov     dl, al
        dec     si
        lodsw
        inc     si
        mov     cx, ax
        mov     al, dl
        and     al, 0FEh
        cmp     al, 0B0h
        jne     copy
        lodsb
        rep     stosb
        jmp     short done
copy:   cmp     al, 0B2h
        jne     damaged
        rep     movsb
done:   test    dl, 1
        jz      next
        cld
        push    cs
        pop     ds
        mov     si, offset lists
        mov     dx, bp                  ; DX: the 64 KB of a list
        mov     bx, 16
list:   lodsw
        mov     cx, ax
        jcxz    no_more
fix:    lodsw
        mov     di, ax
        and     di, 15
        shr     ax, 1
        shr     ax, 1
        shr     ax, 1
        shr     ax, 1
        add     ax, dx
        mov     es, ax
        add     es:[di], bp
        loop    fix
no_more:
        add     dh, 10h
        dec     bx
        jnz     list
        pop     es
        mov     ax, its_ss
        add     ax, bp
        mov     di, its_sp
        add     start_cs, bp
        mov     cx, kept_ax
        push    es
        pop     ds
        mov     ss, ax
        mov     sp, di
        mov     ax, cx
        jmp     dword ptr cs:start_ip
; AX:DI, DI = 0 -> the byte before it
one_back:
        dec     ax
        mov     di, 15
        ret
; AX:DI -> the same place with the lowest segment that reaches it
high_offset:
        push    cx
        push    di
        mov     cl, 4
        shr     di, cl
        add     ax, di
        pop     di
        and     di, 15
        mov     cx, 0FFFh
        cmp     ax, cx
        jae     above
        mov     cx, ax
above:  sub     ax, cx
        shl     cx, 1
        shl     cx, 1
        shl     cx, 1
        shl     cx, 1
        or      di, cx
        pop     cx
        ret
damaged:
        push    cs
        pop     ds
        mov     dx, offset said
        mov     cx, said_end - said
        mov     bx, 2
        mov     ah, 40h
        int     21h
        mov     ax, 4CFFh
        int     21h
said    db      'This program is damaged and cannot be unpacked', 13, 10
said_end label byte
lists   label   word
_TEXT   ends
        end
