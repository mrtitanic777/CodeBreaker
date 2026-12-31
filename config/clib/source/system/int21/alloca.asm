; _alloca: room on the stack until the function returns; null when there is not so much
;
; void *__cdecl _alloca(size_t size). The caller has kept SI and DI on the stack, and there may be arguments of a call that it is about to make: it
; takes them from where SP is. So the last KEPT bytes come along to the new end of the stack, and the room is above them.

KEPT    equ     32

_TEXT   segment word public 'CODE'
ifdef FAR_CODE
        extrn   __stackavail:far
AT_SIZE equ     <[bp+6]>
else
        extrn   __stackavail:near
AT_SIZE equ     <[bp+4]>
endif
        assume  cs:_TEXT, ds:nothing, es:nothing, ss:nothing
        public  __alloca

ifdef FAR_CODE
__alloca proc   far
else
__alloca proc   near
endif
        push    bp
        mov     bp, sp
        call    __stackavail
        mov     bx, AT_SIZE
        inc     bx
        jz      none
        and     bl, 0FEh
        add     bx, KEPT
        jc      none
        cmp     bx, ax
        ja      none

        mov     dx, [bp+2]              ; where to go on
ifdef FAR_CODE
        mov     es, [bp+4]
endif
        lea     ax, AT_SIZE
        mov     bp, [bp]
        mov     cx, si
        mov     si, ax                  ; the size, and above it what comes along
        sub     ax, bx
        mov     sp, ax                  ; the same, further down
        push    di
        push    cx
        mov     di, ax
        mov     cx, KEPT/2+1
        cld
ifdef FAR_CODE
        push    es
endif
        push    ds
        push    ss
        pop     ds
        push    ss
        pop     es
        rep     movsw
        pop     ds
ifdef FAR_CODE
        pop     es
endif
        lea     ax, [di]
        pop     si
        pop     di
ifdef FAR_CODE
        push    es
endif
        push    dx
ifdef FAR_DATA
        mov     dx, ss
endif
        ret

none:   xor     ax, ax
        cwd
        pop     bp
        ret
__alloca endp

_TEXT   ends
        end
