; _dos_replace: another program in the place of this one
;
; void __far __cdecl _dos_replace(unsigned prefix, unsigned environment, const char __far *path): it does not come back. What starts the other program has to
; lie where this one begins, behind its prefix, so that all the rest is free; but there may stand these very instructions. So they go to the stack first, and
; from there to that place.

BEGIN   equ     100h                    ; behind the prefix
PATH    equ     130                     ; room for each: the other program's path
STACK   equ     256
AFTER   equ     <offset over-offset part>
SIZE_   equ     <AFTER+PATH+STACK>

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:nothing, es:nothing, ss:nothing
        public  __dos_replace

__dos_replace proc far
        push    bp
        mov     bp, sp
        cld
        sub     sp, SIZE_
        mov     di, sp
        mov     bx, sp                  ; what goes behind the prefix
        push    ss
        pop     es
        push    cs
        pop     ds
        mov     si, offset part
        mov     cx, AFTER
        rep     movsb
        lds     si, [bp+10]
        mov     cx, PATH-1
copy:   lodsb
        stosb
        or      al, al
        loopnz  copy
        xor     al, al
        stosb
        mov     ax, [bp+8]
        mov     es:[bx+given-part], ax
        mov     es, [bp+6]              ; the prefix
        push    ss
        push    bx                      ; on the stack from here on
        retf

; ---- from here on it stands elsewhere
part:   push    ss
        pop     ds
        mov     si, bx
        mov     di, BEGIN
        mov     cx, SIZE_
        rep     movsb
        push    es
        mov     ax, BEGIN+there-part
        push    ax
        retf
there:  mov     ax, cs
        cli
        mov     ss, ax
        mov     sp, BEGIN+SIZE_
        sti
        mov     ds, ax
        mov     es, ax
        mov     ds:[BEGIN+tail-part], ax
        mov     ds:[BEGIN+name1-part], ax
        mov     ds:[BEGIN+name2-part], ax
        mov     bx, (BEGIN+SIZE_+15) shr 4
        mov     ah, 4Ah
        int     21h
        mov     si, 81h                 ; the first two words, as old programs have the names of files
        mov     di, 5Ch
        mov     ax, 2901h
        int     21h
        mov     di, 6Ch
        mov     ax, 2901h
        int     21h
        mov     dx, BEGIN+over-part
        mov     bx, BEGIN+given-part
        mov     ax, 4B00h
        int     21h
        mov     ax, 4CFFh
        jc      ended
        mov     ah, 4Dh
        int     21h
        mov     ah, 4Ch
ended:  int     21h
given   dw      0                       ; the variables
        dw      80h                     ; the command line
tail    dw      0
        dw      5Ch
name1   dw      0
        dw      6Ch
name2   dw      0
over    label   byte                    ; the path

__dos_replace endp
_TEXT   ends
        end
