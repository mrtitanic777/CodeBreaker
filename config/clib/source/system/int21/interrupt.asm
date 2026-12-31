; _int21_interrupt: any interrupt, by its number
;
; int __cdecl _int21_interrupt(int number, struct registers __far *registers): the carry flag as it is afterwards. The processor has no instruction for an
; interrupt whose number is not written in it, and a protected system lets no program write its own code: so all of them stand here.

ifdef FAR_CODE
THERE   equ     <far>
FIRST   equ     6
else
THERE   equ     <near>
FIRST   equ     4
endif
NUMBER  equ     <word ptr [bp+FIRST]>
GIVEN   equ     <dword ptr [bp+FIRST+2]>

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:nothing, es:nothing, ss:nothing
        public  __int21_interrupt

; Four bytes each.
table   label   byte
which   =       0
        rept    256
        db      0CDh, which
        retf
        nop
which   =       which+1
        endm
; These two, which read and write a disk, leave the flags on the stack. (inc changes no carry flag.)
read_disk:
        int     25h
        inc     sp
        inc     sp
        retf
write_disk:
        int     26h
        inc     sp
        inc     sp
        retf

__int21_interrupt proc THERE
        push    bp
        mov     bp, sp
        push    si
        push    di
        push    ds
        push    bp                      ; (some interrupts lose it)
        push    cs
        mov     ax, offset behind
        push    ax
        mov     bx, NUMBER
        xor     bh, bh
        mov     ax, offset read_disk
        cmp     bl, 25h
        je      found
        mov     ax, offset write_disk
        cmp     bl, 26h
        je      found
        shl     bx, 1
        shl     bx, 1
        lea     ax, table[bx]
found:
        push    cs
        push    ax
        lds     si, GIVEN
        mov     ax, [si]
        mov     bx, [si+2]
        mov     cx, [si+4]
        mov     dx, [si+6]
        mov     di, [si+10]
        mov     es, [si+14]
        push    [si+8]
        mov     ds, [si+12]
        pop     si
        retf                            ; to the table, and from there to here
behind: pop     bp
        pushf
        push    di
        push    es
        les     di, GIVEN
        mov     es:[di], ax
        mov     es:[di+2], bx
        mov     es:[di+4], cx
        mov     es:[di+6], dx
        mov     es:[di+8], si
        mov     es:[di+12], ds
        pop     es:[di+14]
        pop     es:[di+10]
        pop     ax
        and     ax, 1
        cld
        pop     ds
        pop     di
        pop     si
        pop     bp
        ret
__int21_interrupt endp

_TEXT   ends
        end
