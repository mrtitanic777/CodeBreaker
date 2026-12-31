; @WEP: the end of a library for 16-bit Windows, which exports it by this name
;
; Windows calls it when the last program has left the library, on a stack of its own and perhaps with the data segment gone already. It is in a segment
; by itself: a library whose .def file says so has it in memory when nothing else can be loaded any more.

        .286p                           ; (Windows 3.1 runs on nothing less)

        extrn   _WEP:far, __win16_library_end:far
        extrn   __win16_is_ready:word
        public  WEP

WEP_TEXT segment word public 'CODE'
        assume  cs:WEP_TEXT, ds:nothing, es:nothing, ss:nothing

WEP     proc    far                     ; int far pascal WEP(int why)
        mov     ax, ds                  ; (Windows puts the library's data segment in here, as these are the first bytes of an exported function)
        nop
        inc     bp
        push    bp
        mov     bp, sp
        push    ds
        mov     ds, ax
        mov     cx, ax
        lar     ax, cx
        jnz     gone
        test    ax, 8000h               ; is the segment in memory?
        jz      gone
        cmp     __win16_is_ready, 0
        je      gone
        mov     __win16_is_ready, 0
        push    word ptr [bp+6]
        call    _WEP
        push    ax
        call    __win16_library_end
        pop     ax
        jmp     short done
gone:   mov     ax, 1
done:   pop     ds
        pop     bp
        dec     bp
        ret     2
WEP     endp

WEP_TEXT ends
        end
