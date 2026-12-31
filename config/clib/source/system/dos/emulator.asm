; _emulator_begin _emulator_end @FIDRQQ @FIARQQ @FICRQQ @FIERQQ @FISRQQ @FIWRQQ @FJARQQ @FJCRQQ @FJSRQQ: the 80287 in instructions of the 8086
;
; void __cdecl _emulator_begin(int is_there);    a program that computes calls it first: is there a coprocessor?
; void __cdecl _emulator_end(void);
;
; The compiler marks each floating instruction, and the linker adds the number of the mark to it. WAIT and ESC (9B D8..DF) become an interrupt of 34h to 3Bh,
; with a segment prefix between them 3Ch, and a WAIT alone 3Dh. Where there is a coprocessor, the interrupt puts the instruction back, which costs time once.
; Where there is none, it does what the 80287's manual says of the instruction.
;
; Not as an 80287: an error that is not masked is noted in the status word and stops nothing. An instruction that a handler of interrupts executes while one
; of the program is at work disturbs that one.

ifdef FAR_CODE
THERE   equ     <far>
FIRST   equ     6
else
THERE   equ     <near>
FIRST   equ     4
endif

        public  FIDRQQ, FIARQQ, FICRQQ, FIERQQ, FISRQQ, FIWRQQ, FJARQQ, FJCRQQ, FJSRQQ
FIDRQQ  equ     5C32h                   ; 9B D8 + 5C32h = CD 34
FIARQQ  equ     0FE32h                  ; 9B 3E: DS
FICRQQ  equ     0E32h                   ; 9B 2E: CS
FIERQQ  equ     1632h                   ; 9B 26: ES
FISRQQ  equ     632h                    ; 9B 36: SS
FIWRQQ  equ     0A23Dh                  ; 90 9B
FJARQQ  equ     4000h                   ; the prefix, in the two upper bits of the ESC behind it: 0 DS, 1 SS, 2 CS, 3 ES
FJCRQQ  equ     0C000h
FJSRQQ  equ     8000h

; A number that is computed with: G is what lies below its last bit (bit 0 of it: there is more), M the 64 bits, the first of which is 1, E the power of two
; of that one, S the sign (0 or 80h), K the kind.
G       equ     0
M       equ     2
TOP_M   equ     8                       ; the highest word of M
E       equ     10
S       equ     12
K       equ     13
NUMBER  equ     14
NORMAL  equ     0
ZERO    equ     1
INFINITE equ    2
NO_NUMBER equ   3

; the status word
IS_INVALID equ  1
IS_TINY equ     2                       ; an operand is too small to be normal
IS_DIVIDED equ  4                       ; by zero
IS_ABOVE equ    8                       ; too large
IS_BELOW equ    10h                     ; too small
IS_ROUNDED equ  20h
C0      equ     100h
C1      equ     200h
C2      equ     400h
C3      equ     4000h

        extrn   __fltused:near          ; (it begins with this module, also in a program that computes only in _asm)

DGROUP  group   CONST, _DATA, _BSS
_DATA   segment word public 'DATA'
_DATA   ends
CONST   segment word public 'CONST'
one     dw      0, 0, 0, 8000h, 3FFFh
log2_10 dw      8AFEh, 0CD1Bh, 784Bh, 0D49Ah, 4000h
log2_e  dw      0F0BCh, 5C17h, 3B29h, 0B8AAh, 3FFFh
pi      dw      0C235h, 2168h, 0DAA2h, 0C90Fh, 4000h
log10_2 dw      0F799h, 0FBCFh, 9A84h, 9A20h, 3FFDh
ln_2    dw      79ACh, 0D1CFh, 17F7h, 0B172h, 3FFEh
nothing dw      0, 0, 0, 0, 0
pi_6    dw      2C23h, 6B9Bh, 91C1h, 860Ah, 3FFEh
root_3  dw      539Eh, 0C265h, 0D742h, 0DDB3h, 3FFFh
two_by_ln_2 dw  0F0BCh, 5C17h, 3B29h, 0B8AAh, 4000h
CONST   ends

_BSS    segment word public 'BSS'
regs    db      80 dup (?)              ; the eight registers, 10 bytes each
used    db      8 dup (?)               ; whether a register holds something
top     dw      ?                       ; which of them is ST
control dw      ?
status  dw      ?                       ; (without the number of ST)
last_at dd      ?                       ; the last instruction, and where its operand is
operand dd      ?
a       db      NUMBER dup (?)
b       db      NUMBER dup (?)
x       db      NUMBER dup (?)          ; for the functions
y       db      NUMBER dup (?)
z       db      NUMBER dup (?)
wide    dw      10 dup (?)              ; a product, a quotient, a root
rest    dw      7 dup (?)
trial   dw      6 dup (?)
least   dw      ?                       ; the powers of two that a result may have
most    dw      ?
digit   dw      ?
is_less_one db  ?                       ; whether a series takes from 1
from_term dw    ?                       ; (three numbers: `fraction_times`)
low_end dw      ?
        even
before  dd      10 dup (?)              ; the interrupts as they were
_BSS    ends

; Five words at `to` shifted by a bit, from the lowest up or from the highest down.
left5   macro   to
        shl     word ptr to, 1
        rcl     word ptr to+2, 1
        rcl     word ptr to+4, 1
        rcl     word ptr to+6, 1
        rcl     word ptr to+8, 1
        endm
right5  macro   to
        shr     word ptr to+8, 1
        rcr     word ptr to+6, 1
        rcr     word ptr to+4, 1
        rcr     word ptr to+2, 1
        rcr     word ptr to, 1
        endm
; five words at `from` added to those at `to`, or taken from them, by way of AX
each5   macro   first, next, to, from
        mov     ax, word ptr from
        first   word ptr to, ax
        mov     ax, word ptr from+2
        next    word ptr to+2, ax
        mov     ax, word ptr from+4
        next    word ptr to+4, ax
        mov     ax, word ptr from+6
        next    word ptr to+6, ax
        mov     ax, word ptr from+8
        next    word ptr to+8, ax
        endm
copy    macro   to, from
        mov     si, offset DGROUP:from
        mov     di, offset DGROUP:to
        call    copy_it
        endm
load    macro   to, constant
        mov     si, offset DGROUP:constant
        mov     di, offset DGROUP:to
        call    unpack
        endm

EMULATOR_TEXT segment word public 'CODE'
        assume  cs:EMULATOR_TEXT, ds:DGROUP, es:nothing, ss:nothing

; ---- Where there is a coprocessor -----------------------------------------------------------------------------------------------------------------------------

put_back proc   far
        push    bp
        mov     bp, sp
        push    ax
        push    si
        push    ds
        lds     si, [bp+2]
        sub     si, 2
        mov     al, [si+1]
        cmp     al, 3Ch
        je      with_prefix
        ja      only_wait
        add     al, 0D8h-34h
        mov     [si+1], al
        jmp     short is_back
with_prefix:
        mov     al, [si+2]
        rol     al, 1
        rol     al, 1
        and     al, 3
        shl     al, 1
        shl     al, 1
        shl     al, 1
        neg     al
        add     al, 3Eh                 ; DS 3Eh, SS 36h, CS 2Eh, ES 26h
        mov     [si+1], al
        or      byte ptr [si+2], 0C0h
is_back:
        mov     byte ptr [si], 9Bh
back:   mov     [bp+2], si
        pop     ds
        pop     si
        pop     ax
        pop     bp
        iret
only_wait:
        mov     word ptr [si], 9B90h
        jmp     back
put_back endp

; ---- The interrupts -------------------------------------------------------------------------------------------------------------------------------------------

; the registers of the program, as they lie on the stack
ITS_DS  equ     0
ITS_ES  equ     2
ITS_BP  equ     4
ITS_DI  equ     6
ITS_SI  equ     8
ITS_BX  equ     10
ITS_AX  equ     16
ITS_IP  equ     18
ITS_CS  equ     20

wait_only proc  far
        iret
wait_only endp

compute proc    far
        push    ax
        push    cx
        push    dx
        push    bx
        push    si
        push    di
        push    bp
        push    es
        push    ds
        mov     bp, sp
        sti
        cld
        mov     ax, DGROUP
        mov     ds, ax
        les     si, [bp+ITS_IP]
        mov     ax, si
        sub     ax, 2
        mov     al, es:[si-1]
        sub     al, 34h
        mov     dl, 4                   ; no prefix
        cmp     al, 8
        jne     plain
        mov     al, es:[si]             ; the ESC, with the prefix in its upper bits
        inc     si
        mov     dl, al
        rol     dl, 1
        rol     dl, 1
        and     dl, 3
        and     al, 7
plain:  mov     ah, al                  ; which of the eight
        mov     al, es:[si]
        inc     si
        mov     cx, ax
        and     ax, 0C0h
        cmp     al, 0C0h
        jne     in_memory

        ; between registers: 64 kinds, and CL says more
        mov     [bp+ITS_IP], si
        push    ds
        pop     es
        mov     bx, cx
        and     bx, 738h
        call    kind_of
        mov     al, cl
        and     ax, 7
        call    cs:of_registers[bx]
        jmp     leave_it

in_memory:
        mov     bx, cx
        and     bx, 7
        shl     bx, 1
        shl     bx, 1
        push    dx
        mov     di, cs:ways[bx]         ; the two registers that are added
        mov     dx, [bp+di]
        cmp     di, cs:ways[bx+2]
        je      one_alone
        mov     di, cs:ways[bx+2]
        add     dx, [bp+di]
one_alone:
        mov     bx, dx
        pop     dx
        or      al, al
        jz      no_distance
        cmp     al, 40h
        jne     long_distance
        mov     al, es:[si]
        inc     si
        cbw
        jmp     short add_it
no_distance:
        mov     al, cl
        and     al, 7
        cmp     al, 6
        jne     found
        xor     bx, bx                  ; (not BP, but a place alone)
long_distance:
        mov     ax, es:[si]
        add     si, 2
add_it: add     bx, ax
found:  mov     [bp+ITS_IP], si
        mov     al, cl                  ; the segment: that of the prefix, or SS for what BP is in, or DS
        and     al, 7
        cmp     dl, 4
        jne     prefixed
        xor     dl, dl
        cmp     al, 2
        je      in_stack
        cmp     al, 3
        je      in_stack
        cmp     al, 6
        jne     prefixed
        test    cl, 0C0h
        jz      prefixed
in_stack:
        inc     dl
prefixed:
        mov     ax, [bp+ITS_DS]
        dec     dl
        js      has_segment
        mov     ax, ss
        jz      has_segment
        mov     ax, [bp+ITS_CS]
        dec     dl
        jz      has_segment
        mov     ax, [bp+ITS_ES]
has_segment:
        mov     word ptr operand, bx
        mov     word ptr operand+2, ax
        push    ds
        pop     es
        mov     bx, cx
        and     bx, 738h
        call    kind_of
        call    cs:of_memory[bx]

leave_it:
        mov     sp, bp
        pop     ds
        pop     es
        pop     bp
        pop     di
        pop     si
        pop     bx
        pop     dx
        pop     cx
        pop     ax
        iret
compute endp

; From the ESC in BH and the bits 3 to 5 of BL: the place in a table of 64.
kind_of proc    near
        mov     al, bh
        mov     ah, 0
        shl     ax, 1
        shl     ax, 1
        shl     ax, 1
        shl     ax, 1
        mov     bh, 0
        shr     bl, 1
        shr     bl, 1
        add     bx, ax
        ret
kind_of endp

; a register that is alone stands twice: BX SI, BX DI, BP SI, BP DI, SI, DI, BP, BX
ways    dw      ITS_BX, ITS_SI, ITS_BX, ITS_DI, ITS_BP, ITS_SI, ITS_BP, ITS_DI, ITS_SI, ITS_SI, ITS_DI, ITS_DI, ITS_BP, ITS_BP, ITS_BX, ITS_BX

of_memory label word
        dw      8 dup (with_float)
        dw      load_float, unknown, store_float, store_float_pop, load_environment, load_control, store_environment, store_control
        dw      8 dup (with_long)
        dw      load_long, unknown, store_long, store_long_pop, unknown, load_extended, unknown, store_extended_pop
        dw      8 dup (with_double)
        dw      load_double, unknown, store_double, store_double_pop, load_state, unknown, store_state, store_status
        dw      8 dup (with_short)
        dw      load_short, unknown, store_short, store_short_pop, load_decimal, load_whole, store_decimal_pop, store_whole_pop
of_registers label word
        dw      8 dup (with_register)
        dw      load_register, exchange, unknown, store_register_pop, change, load_constant, functions, more_functions
        dw      8 dup (unknown)
        dw      4 dup (unknown), of_control, 3 dup (unknown)
        dw      8 dup (to_register)
        dw      free, exchange, store_register, store_register_pop, 4 dup (unknown)
        dw      8 dup (to_register_pop)
        dw      free_pop, exchange, store_register_pop, store_register_pop, status_to_ax, 3 dup (unknown)

unknown proc    near
        ret
unknown endp

; ---- The registers ----------------------------------------------------------------------------------------------------------------------------------------------

; ST(AL): its place in SI, its number in BX
place   proc    near
        mov     bl, al
        mov     bh, 0
        add     bx, top
        and     bx, 7
        mov     si, bx
        shl     si, 1
        shl     si, 1
        add     si, bx
        shl     si, 1
        add     si, offset DGROUP:regs
        ret
place   endp

get_b   proc    near
        mov     di, offset DGROUP:b
        jmp     short get
get_b   endp
get_a   proc    near                    ; ST
        mov     di, offset DGROUP:a
        mov     al, 0
get::   call    place
        cmp     used[bx], 0
        je      invalid
        jmp     unpack
get_a   endp

; What an instruction gives that has no result: "indefinite".
invalid_a proc  near
        mov     di, offset DGROUP:a
invalid::
        or      status, IS_INVALID
        xor     ax, ax
        mov     [di+G], ax
        mov     [di+M], ax
        mov     [di+M+2], ax
        mov     [di+M+4], ax
        mov     word ptr [di+TOP_M], 0C000h
        mov     word ptr [di+S], NO_NUMBER*100h+80h
        ret
invalid_a endp

put_a   proc    near                    ; a to ST
        mov     al, 0
put::   call    place
        mov     used[bx], 1
        mov     di, si
        jmp     pack
put_a   endp

push_a  proc    near
        dec     top
        and     top, 7
        mov     bx, top
        cmp     used[bx], 0
        je      put_a
        call    invalid_a
        jmp     put_a
push_a  endp

drop    proc    near
        mov     bx, top
        mov     used[bx], 0
        inc     bx
        and     bx, 7
        mov     top, bx
        ret
drop    endp

; ---- Numbers ------------------------------------------------------------------------------------------------------------------------------------------------------

copy_it proc    near
        mov     cx, NUMBER/2
        rep     movsw
        ret
copy_it endp

swap_ab proc    near
        mov     si, offset DGROUP:a
        mov     cx, NUMBER/2
swap_word:
        mov     ax, [si]
        xchg    ax, [si+NUMBER]     ; (b lies behind a)
        mov     [si], ax
        add     si, 2
        loop    swap_word
        ret
swap_ab endp

; The ten bytes at ES:SI become the number at DI.
unpack  proc    near
        mov     word ptr [di+G], 0
        mov     ax, es:[si]
        mov     [di+M], ax
        mov     ax, es:[si+2]
        mov     [di+M+2], ax
        mov     ax, es:[si+4]
        mov     [di+M+4], ax
        mov     ax, es:[si+6]
        mov     [di+TOP_M], ax
        mov     ax, es:[si+8]
        mov     dx, ax
        and     ah, 7Fh
        and     dx, 8000h
        mov     [di+S], dh
        mov     byte ptr [di+K], NORMAL
        cmp     ax, 7FFFh
        je      not_finite
        sub     ax, 3FFFh
        cmp     ax, -3FFFh
        jne     has_power
        inc     ax                      ; (as small as a number can be: the first bit may be 0)
has_power:
        mov     [di+E], ax
        jmp     short normalize
not_finite:
        mov     ax, [di+TOP_M]
        shl     ax, 1
        or      ax, [di+M+4]
        or      ax, [di+M+2]
        or      ax, [di+M]
        mov     byte ptr [di+K], INFINITE
        jz      unpacked
        mov     byte ptr [di+K], NO_NUMBER
unpacked:
        ret
unpack  endp

; The first bit of the number at DI is to be 1.
normalize proc  near
        mov     cx, 5
by_words:
        cmp     word ptr [di+TOP_M], 0
        jne     by_bits
        mov     ax, [di+M+4]
        mov     [di+TOP_M], ax
        mov     ax, [di+M+2]
        mov     [di+M+4], ax
        mov     ax, [di+M]
        mov     [di+M+2], ax
        mov     ax, [di+G]
        mov     [di+M], ax
        mov     word ptr [di+G], 0
        sub     word ptr [di+E], 16
        loop    by_words
        mov     byte ptr [di+K], ZERO
        ret
by_bits:
        cmp     byte ptr [di+TOP_M+1], 0
        jne     next_left
        mov     ax, [di+M+5]
        mov     [di+TOP_M], ax
        mov     ax, [di+M+3]
        mov     [di+M+4], ax
        mov     ax, [di+M+1]
        mov     [di+M+2], ax
        mov     ax, [di+G+1]
        mov     [di+M], ax
        mov     ah, [di+G]
        mov     al, 0
        mov     [di+G], ax
        sub     word ptr [di+E], 8
next_left:
        test    byte ptr [di+TOP_M+1], 80h
        jnz     normalized
        dec     word ptr [di+E]
        left5   [di+G]
        jmp     next_left
normalized:
        ret
normalize endp

; a to the ten bytes at ES:DI. One below the least power is written with its first bits 0.
pack    proc    near
        cmp     a+K, NORMAL
        jne     as_it_is
        test    byte ptr a+TOP_M+1, 80h
        jz      as_it_is                ; (`settle` has done it)
        mov     cx, -3FFEh
        sub     cx, word ptr a+E
        jle     as_it_is
        push    di
        mov     di, offset DGROUP:a
        call    down
        pop     di
        mov     word ptr a+E, -3FFFh
as_it_is:
        mov     si, offset DGROUP:a
        mov     dx, 7FFFh
        cmp     byte ptr [si+K], ZERO
        ja      packed_power            ; (infinity is written with its first bit 1)
        mov     dx, 0
        je      packed_power
        mov     dx, [si+E]
        add     dx, 3FFFh
packed_power:
        or      dh, [si+S]
        add     si, M
        movsw
        movsw
        movsw
        movsw
        mov     ax, dx
        stosw
        ret
pack    endp

; a shifted down by CX bits; what is lost is noted.
down    proc    near
        cmp     cx, 80
        jbe     down_words
        mov     cx, 80
down_words:
        xor     dx, dx
next_word:
        cmp     cx, 16
        jb      down_bits
        or      dx, [di+G]
        mov     ax, [di+M]
        mov     [di+G], ax
        mov     ax, [di+M+2]
        mov     [di+M], ax
        mov     ax, [di+M+4]
        mov     [di+M+2], ax
        mov     ax, [di+TOP_M]
        mov     [di+M+4], ax
        mov     word ptr [di+TOP_M], 0
        sub     cx, 16
        jmp     next_word
down_bits:
        cmp     cl, 8
        jb      few_bits
        or      dl, [di+G]
        mov     ax, [di+G+1]
        mov     [di+G], ax
        mov     ax, [di+M+1]
        mov     [di+M], ax
        mov     ax, [di+M+3]
        mov     [di+M+2], ax
        mov     ax, [di+M+5]
        mov     [di+M+4], ax
        mov     al, [di+TOP_M+1]
        mov     ah, 0
        mov     [di+TOP_M], ax
        sub     cl, 8
few_bits:
        jcxz    is_down
next_bit:
        right5  [di+G]
        jnc     lost_nothing
        or      dx, 1
lost_nothing:
        loop    next_bit
is_down:
        or      dx, dx
        jz      nothing_lost
        or      byte ptr [di+G], 1
nothing_lost:
        ret
down    endp

; a rounded to 24 (AL 0), 53 (2) or 64 bits (3), as the control word says. With the carry flag it was not exact.
round   proc    near
        mov     di, offset DGROUP:a
        mov     dx, [di+G]
        mov     word ptr [di+G], 0
        cmp     al, 2
        ja      to_64
        je      to_53
        or      dx, [di+M]
        or      dx, [di+M+2]
        jz      no_more
        mov     dx, 1
no_more:
        mov     dh, [di+M+4]            ; (what is lost begins in its lower byte)
        xor     ax, ax
        mov     [di+M], ax
        mov     [di+M+2], ax
        mov     [di+M+4], al
        lea     bx, [di+M+4]
        mov     cx, 100h
        jmp     short choose
to_53:  mov     ax, [di+M]
        and     word ptr [di+M], 0F800h
        mov     cl, 5
        shl     ax, cl
        or      dx, dx
        jz      no_more_53
        inc     ax
no_more_53:
        mov     dx, ax
        lea     bx, [di+M]
        mov     cx, 800h
        jmp     short choose
to_64:  lea     bx, [di+M]
        mov     cx, 1
choose: or      dx, dx                  ; DX: what is lost, 8000h is a half; CX: the last bit that stays, in the word at BX
        jz      exact
        or      status, IS_ROUNDED
        mov     al, byte ptr control+1
        and     al, 0Ch
        jz      to_nearest
        cmp     al, 8
        ja      rounded                 ; towards zero
        mov     ah, [di+S]
        jb      downwards
        xor     ah, 80h
downwards:
        or      ah, ah
        js      away
        jmp     short rounded
to_nearest:
        cmp     dx, 8000h
        ja      away
        jb      rounded
        test    [bx], cx                ; (just between two: the even one)
        jz      rounded
away:   add     [bx], cx
        jnc     rounded
carried:
        add     bx, 2
        cmp     bx, offset DGROUP:a+E
        je      next_power
        add     word ptr [bx], 1
        jc      carried
        jmp     short rounded
next_power:
        mov     word ptr [di+TOP_M], 8000h
        inc     word ptr [di+E]
rounded:
        stc
        ret
exact:  clc
        ret
round   endp

; a brought into a form of numbers: AL as for `round`, the powers from `least` to `most`. One that is too small has the power below `least`, and is not normal.
settle_as_told proc near                ; (what the four kinds of computing and the root give)
        mov     al, byte ptr control+1
        and     al, 3
settle_extended::
        mov     least, -3FFEh
        mov     most, 3FFFh
settle::
        mov     di, offset DGROUP:a
        cmp     byte ptr [di+K], NORMAL
        jne     is_settled
        push    ax
        mov     cx, least
        sub     cx, [di+E]
        jg      too_small
        cmp     word ptr [di+E], 7FFFh
        jne     has_next
        dec     word ptr [di+E]         ; (rounded up it would have no next power; it is too large all the same)
has_next:
        call    round
        pop     ax
        mov     cx, most
        cmp     [di+E], cx
        jle     is_settled

        or      status, IS_ABOVE or IS_ROUNDED
        mov     ah, byte ptr control+1  ; infinity, or the largest number
        and     ah, 0Ch
        jz      to_infinity
        cmp     ah, 8
        ja      to_largest
        mov     dl, [di+S]
        jb      down_from
        xor     dl, 80h
down_from:
        or      dl, dl
        js      to_infinity
to_largest:
        mov     [di+E], cx
        mov     dx, -1
        mov     [di+TOP_M], dx
        cmp     al, 2
        jb      largest_float
        mov     [di+M+4], dx
        mov     [di+M+2], dx
        ja      largest_64
        mov     dx, 0F800h
largest_64:
        mov     [di+M], dx
        ret
largest_float:
        mov     word ptr [di+M+4], 0FF00h
is_settled:
        ret
to_infinity:
        jmp     infinite

too_small:
        call    down
        pop     ax
        call    round
        jnc     small_and_exact
        or      status, IS_BELOW
small_and_exact:
        mov     cx, least
        mov     ax, [di+TOP_M]
        or      ax, ax
        js      is_least
        dec     cx
        or      ax, [di+M+4]
        or      ax, [di+M+2]
        or      ax, [di+M]
        jnz     is_least
        mov     byte ptr [di+K], ZERO
is_least:
        mov     [di+E], cx
        ret
settle_as_told endp

; a becomes infinity, with its sign
infinite proc   near
        mov     di, offset DGROUP:a
        xor     ax, ax
        mov     [di+G], ax
        mov     [di+M], ax
        mov     [di+M+2], ax
        mov     [di+M+4], ax
        mov     word ptr [di+TOP_M], 8000h
        mov     byte ptr [di+K], INFINITE
        ret
infinite endp

; Of a and b one may be no number at all: then that is the result, and the caller of the caller goes on.
no_numbers proc near
        cmp     a+K, NO_NUMBER
        je      stays
        cmp     b+K, NO_NUMBER
        jne     both_are
        copy    a, b
stays:  test    byte ptr a+TOP_M+1, 40h
        jnz     quiet
        or      status, IS_INVALID
        or      byte ptr a+TOP_M+1, 40h
quiet:  pop     ax
        ret
both_are::
        mov     si, offset DGROUP:a
        call    is_it_tiny
        mov     si, offset DGROUP:b
is_it_tiny::
        cmp     byte ptr [si+K], NORMAL
        jne     not_tiny
        cmp     word ptr [si+E], -3FFEh
        jge     not_tiny
        or      status, IS_TINY
not_tiny:
        ret
no_numbers endp

; ---- Computing: a becomes a + b, a - b, a * b, a / b, with G for the rounding ----------------------------------------------------------------------------------

subtract proc   near
        mov     si, offset DGROUP:b
        jmp     short other_sign
subtract endp
subtract_from proc near
        mov     si, offset DGROUP:a
other_sign::
        cmp     byte ptr [si+K], NO_NUMBER
        je      add_ab
        xor     byte ptr [si+S], 80h
subtract_from endp
add_ab  proc    near
        call    no_numbers
        mov     al, a+K
        mov     ah, b+K
        cmp     al, INFINITE
        jne     finite_a
        cmp     ah, INFINITE
        jne     sum_is_a
        mov     al, a+S
        cmp     al, b+S
        je      sum_is_a
        jmp     invalid_a
finite_a:
        cmp     ah, INFINITE
        je      sum_is_b
        cmp     ah, ZERO
        jne     some_b
        cmp     al, ZERO
        jne     sum_is_a
        mov     al, a+S
        cmp     al, b+S
        je      sum_is_a
        jmp     cancelled
some_b: cmp     al, ZERO
        jne     two_numbers
sum_is_b:
        copy    a, b
sum_is_a:
        ret
two_numbers:
        mov     ax, word ptr a+E
        sub     ax, word ptr b+E
        jge     a_is_larger
        push    ax
        call    swap_ab
        pop     ax
        neg     ax
a_is_larger:
        mov     cx, ax
        mov     di, offset DGROUP:b
        call    down
        mov     al, a+S
        cmp     al, b+S
        jne     apart
        each5   add, adc, a, b
        jnc     added
        rcr     word ptr a+TOP_M, 1
        rcr     word ptr a+M+4, 1
        rcr     word ptr a+M+2, 1
        rcr     word ptr a+M, 1
        rcr     word ptr a+G, 1
        jnc     nothing_out
        or      a+G, 1
nothing_out:
        inc     word ptr a+E
added:  ret
apart:  each5   sub, sbb, a, b
        jnc     is_positive
        not     word ptr a+TOP_M        ; (b was larger, of the same power)
        not     word ptr a+M+4
        not     word ptr a+M+2
        not     word ptr a+M
        neg     word ptr a+G
        cmc
        adc     word ptr a+M, 0
        adc     word ptr a+M+2, 0
        adc     word ptr a+M+4, 0
        adc     word ptr a+TOP_M, 0
        xor     a+S, 80h
is_positive:
        mov     di, offset DGROUP:a
        call    normalize
        cmp     a+K, ZERO
        jne     added
cancelled:                              ; nothing is left: -0 when rounding goes down
        mov     al, byte ptr control+1
        and     al, 0Ch
        cmp     al, 4
        mov     al, 0
        jne     plus_zero
        mov     al, 80h
plus_zero:
        mov     a+S, al
        ret
add_ab  endp

multiply proc   near
        call    no_numbers
        mov     al, b+S
        xor     a+S, al
        mov     al, a+K
        mov     ah, b+K
        cmp     ax, NORMAL*100h+NORMAL
        je      product
        cmp     al, ah                  ; nothing times infinity
        ja      larger_kind
        xchg    al, ah
larger_kind:
        cmp     ax, ZERO*100h+INFINITE
        jne     has_sense
        jmp     invalid_a
has_sense:
        cmp     al, INFINITE
        jne     product_zero
        jmp     infinite
product_zero:
        mov     a+K, ZERO
        jmp     clear_a
product:
        mov     ax, word ptr b+E
        inc     ax
        add     word ptr a+E, ax
        jno     power_fits
        mov     word ptr a+E, -20000    ; (only down it can go so far)
power_fits:
        mov     di, offset DGROUP:wide
        mov     cx, 8
        xor     ax, ax
        rep     stosw
        xor     si, si
each_of_a:
        xor     di, di
        xor     cx, cx                  ; what is carried
each_of_b:
        mov     ax, word ptr a+M[si]
        mul     word ptr b+M[di]
        lea     bx, wide[si]
        add     ax, cx
        adc     dx, 0
        add     [bx+di], ax
        adc     dx, 0
        mov     cx, dx
        add     di, 2
        cmp     di, 8
        jb      each_of_b
        mov     [bx+di], cx
        add     si, 2
        cmp     si, 8
        jb      each_of_a
        mov     ax, wide
        or      ax, wide+2
        or      ax, wide+4
        jz      low_is_zero
        or      byte ptr wide+6, 1
low_is_zero:
        mov     si, offset DGROUP:wide+6
from_wide::                             ; five words at SI become a
        mov     di, offset DGROUP:a
        mov     cx, 5
        rep     movsw
        mov     di, offset DGROUP:a
        jmp     normalize
multiply endp

clear_a proc    near
        xor     ax, ax
        mov     word ptr a+G, ax
        mov     word ptr a+M, ax
        mov     word ptr a+M+2, ax
        mov     word ptr a+M+4, ax
        mov     word ptr a+TOP_M, ax
        ret
clear_a endp

divide_by proc  near                    ; b / a
        call    swap_ab
divide_by endp
divide  proc    near
        call    no_numbers
        mov     al, b+S
        xor     a+S, al
        mov     al, a+K
        mov     ah, b+K
        or      ah, ah
        jz      by_number
        cmp     al, ah
        jne     not_alike
        jmp     invalid_a               ; 0 / 0, infinity / infinity
not_alike:
        cmp     ah, ZERO
        jne     quotient_zero           ; by infinity
        cmp     al, INFINITE
        je      quotient_infinite
        or      status, IS_DIVIDED
quotient_infinite:
        jmp     infinite
quotient_zero:
        mov     a+K, ZERO
        jmp     clear_a
by_number:
        or      al, al
        jz      quotient
        cmp     al, INFINITE
        je      quotient_infinite
        ret                             ; 0 / b
quotient:
        mov     ax, word ptr a+E
        sub     ax, word ptr b+E
        jno     quotient_fits
        mov     ax, 20000
        jg      quotient_fits           ; (after an overflow the sign is the other one)
        neg     ax
quotient_fits:
        dec     ax
        mov     word ptr a+E, ax
        xor     cx, cx                  ; the bits of a behind M
        mov     si, 6
compare_m:
        mov     ax, word ptr a+M[si]
        cmp     ax, word ptr b+M[si]
        jb      is_less
        ja      is_more
        sub     si, 2
        jns     compare_m
is_more:
        inc     word ptr a+E            ; a is to be less than b: a half of it
        shr     word ptr a+TOP_M, 1
        rcr     word ptr a+M+4, 1
        rcr     word ptr a+M+2, 1
        rcr     word ptr a+M, 1
        rcr     cx, 1
is_less:
        mov     rest, cx                ; the first word of `rest` is the next of a, the others what is left
        mov     ax, word ptr a+M
        mov     rest+2, ax
        mov     ax, word ptr a+M+2
        mov     rest+4, ax
        mov     ax, word ptr a+M+4
        mov     rest+6, ax
        mov     ax, word ptr a+TOP_M
        mov     rest+8, ax
        mov     di, 6                   ; four digits of 16 bits
each_digit:
        mov     dx, rest+8
        mov     ax, rest+6
        mov     cx, -1
        cmp     dx, word ptr b+TOP_M
        jae     guessed
        div     word ptr b+TOP_M
        mov     cx, ax
guessed:                                ; CX is the digit or up to two more
        jcxz    is_digit
        xor     si, si
        xor     bx, bx
times_b:
        mov     ax, cx
        mul     word ptr b+M[si]
        add     ax, bx
        adc     dx, 0
        sub     rest[si], ax
        adc     dx, 0
        mov     bx, dx
        add     si, 2
        cmp     si, 8
        jb      times_b
        sub     rest+8, bx
        jnc     is_digit
one_less:
        dec     cx
        mov     ax, word ptr b+M
        add     rest, ax
        mov     ax, word ptr b+M+2
        adc     rest+2, ax
        mov     ax, word ptr b+M+4
        adc     rest+4, ax
        mov     ax, word ptr b+TOP_M
        adc     rest+6, ax
        adc     rest+8, 0
        jnc     one_less
is_digit:
        mov     word ptr a+M[di], cx
        mov     ax, rest+6              ; (rest+8 is 0 now)
        mov     rest+8, ax
        mov     ax, rest+4
        mov     rest+6, ax
        mov     ax, rest+2
        mov     rest+4, ax
        mov     ax, rest
        mov     rest+2, ax
        mov     rest, 0
        sub     di, 2
        jns     each_digit
        mov     ax, rest+8              ; what is left says how to round: less than a half of b, a half, or more
        or      ax, rest+6
        or      ax, rest+4
        or      ax, rest+2
        jz      no_rest
        mov     ax, 0C000h
        shl     rest+2, 1
        rcl     rest+4, 1
        rcl     rest+6, 1
        rcl     rest+8, 1
        jc      no_rest
        mov     si, 6
compare_rest:
        mov     dx, rest+2[si]
        cmp     dx, word ptr b+M[si]
        ja      no_rest
        mov     ax, 4000h
        jb      no_rest
        mov     ax, 0C000h
        sub     si, 2
        jns     compare_rest
        mov     ax, 8000h
no_rest:
        mov     word ptr a+G, ax
        ret
divide  endp

; a becomes its root, by digits of 16 bits: as a long division, but what divides is twice the root so far, with the digit itself behind it.
; `wide` is the root, `trial` twice of it (its highest word is the whole part), `rest` what is left.
root    proc    near
        cmp     a+K, NO_NUMBER
        jne     may_be_negative
        jmp     stays_no_number
may_be_negative:
        cmp     a+K, ZERO
        je      root_done
        cmp     a+S, 0
        je      not_negative
        jmp     invalid_a
not_negative:
        cmp     a+K, INFINITE
        je      root_done
        mov     si, offset DGROUP:a
        call    is_it_tiny
        mov     di, offset DGROUP:wide  ; the root so far
        mov     cx, 23                  ; and `rest` and `trial`, which follow it
        xor     ax, ax
        rep     stosw
        sar     word ptr a+E, 1
        jc      odd_power
        right5  a
odd_power:
        mov     dx, word ptr a+TOP_M    ; the first digit, from 32 bits: x = (x + n / x) / 2 as long as it becomes less
        mov     cx, word ptr a+M+4
        mov     bx, -1
        cmp     dx, bx
        je      first_digit
better_digit:
        mov     dx, word ptr a+TOP_M
        mov     ax, cx
        div     bx
        cmp     ax, bx
        jae     first_digit
        add     ax, bx
        rcr     ax, 1
        mov     bx, ax
        jmp     better_digit
first_digit:
        mov     wide+8, bx
        mov     ax, bx
        mul     bx
        sub     cx, ax
        mov     ax, word ptr a+TOP_M
        sbb     ax, dx
        mov     rest+10, ax
        mov     rest+8, cx
        mov     ax, word ptr a+M+2
        mov     rest+6, ax
        mov     ax, word ptr a+M
        mov     rest+4, ax
        mov     ax, word ptr a+G
        mov     rest+2, ax
        shl     bx, 1
        mov     trial+8, bx
        rcl     trial+10, 1
        mov     di, 6                   ; four more
root_digit:
        mov     ax, rest+6              ; half of the rest, by the root
        mov     dx, rest+8
        mov     bx, rest+10
        shr     bx, 1
        rcr     dx, 1
        rcr     ax, 1
        mov     cx, -1
        cmp     dx, wide+8
        jae     root_guessed
        div     wide+8
        mov     cx, ax
root_guessed:
        mov     si, 10
rest_up:
        mov     ax, rest[si]
        mov     rest+2[si], ax
        sub     si, 2
        jns     rest_up
        mov     rest, 0
        jcxz    is_root_digit
        mov     trial[di], cx
        mov     si, di
        xor     bx, bx
times_root:
        mov     ax, cx
        mul     trial[si]
        add     ax, bx
        adc     dx, 0
        sub     rest[si], ax
        adc     dx, 0
        mov     bx, dx
        add     si, 2
        cmp     si, 12
        jb      times_root
        sub     rest+12, bx
        jnc     is_root_digit
root_less:                              ; the digit was too large: back by twice the root, the digit and the next lower one
        dec     cx
        mov     si, di
        mov     ax, cx
        xor     dx, dx
root_back:
        add     ax, trial[si]
        adc     dx, 0
        add     rest[si], ax
        adc     dx, 0
        mov     ax, dx
        xor     dx, dx
        add     si, 2
        cmp     si, 12
        jb      root_back
        mov     trial[di], cx
        add     rest+12, ax
        jnc     root_less
is_root_digit:
        mov     wide[di], cx
        shl     cx, 1
        mov     trial[di], cx
        adc     trial+2[di], 0
        sub     di, 2
        jns     root_digit
        mov     ax, rest
        or      ax, rest+2
        or      ax, rest+4
        or      ax, rest+6
        or      ax, rest+8
        or      ax, rest+10
        jz      root_exact
        or      byte ptr wide, 1
root_exact:
        mov     si, offset DGROUP:wide
        jmp     from_wide
root_done::
        ret
root    endp

stays_no_number proc near
        test    byte ptr a+TOP_M+1, 40h
        jnz     root_done
        or      status, IS_INVALID
        or      byte ptr a+TOP_M+1, 40h
        ret
stays_no_number endp

; a and b compared: C0 a is less, C3 the same, all three no numbers.
compare proc    near
        and     status, not (C0 or C1 or C2 or C3)
        mov     al, a+K
        mov     ah, b+K
        cmp     al, NO_NUMBER
        je      no_order
        cmp     ah, NO_NUMBER
        jne     has_order
no_order:
        or      status, C0 or C2 or C3 or IS_INVALID
        ret
has_order:
        push    ax
        call    both_are
        pop     ax
        cmp     ax, ZERO*100h+ZERO
        je      alike
        mov     dl, a+S                 ; the sign of a, or against that of b where a is 0
        cmp     al, ZERO
        jne     sign_of_a
        mov     dl, b+S
        xor     dl, 80h
        jmp     short by_sign
sign_of_a:
        cmp     ah, ZERO
        je      by_sign
        cmp     dl, b+S
        jne     by_sign
        cmp     al, ah                  ; the same sign: infinity is more
        jne     by_size
        cmp     al, INFINITE
        je      alike
        mov     ax, word ptr a+E
        cmp     ax, word ptr b+E
        jne     by_power
        mov     si, 6
compare_word:
        mov     ax, word ptr a+M[si]
        cmp     ax, word ptr b+M[si]
        jne     by_size
        sub     si, 2
        jns     compare_word
alike:  or      status, C3
        ret
by_power:
        jl      smaller
        jmp     short by_sign
by_size:
        ja      by_sign
smaller:
        xor     dl, 80h
by_sign:
        or      dl, dl
        jns     compared
        or      status, C0
compared:
        ret
compare endp

; ---- Instructions between registers, and with a number in memory ------------------------------------------------------------------------------------------------

; Add, multiply, compare, compare and pop, subtract, subtract from, divide, divide by: the bits 3 to 5 of CL say which. With the carry flag it was a comparison.
calculate proc  near
        mov     bl, cl
        and     bx, 38h
        shr     bx, 1
        shr     bx, 1
        cmp     bl, 4
        je      comparing
        cmp     bl, 6
        je      comparing
        call    cs:kinds[bx]
        call    settle_as_told
        clc
        ret
comparing:
        push    bx
        call    compare
        pop     bx
        cmp     bl, 4
        je      compared_only
        call    drop
compared_only:
        stc
        ret
kinds   dw      add_ab, multiply, 0, 0, subtract, subtract_from, divide, divide_by
calculate endp

with_register proc near
        push    cx
        call    get_b
        jmp     short with_b
with_register endp
with_float proc near
        push    cx
        call    take_float
        jmp     short with_b
with_float endp
with_double proc near
        push    cx
        call    take_double
        jmp     short with_b
with_double endp
with_long proc  near
        push    cx
        call    take_long
        jmp     short with_b
with_long endp
with_short proc near
        push    cx
        call    take_short
with_b::
        call    get_a
        pop     cx
        call    calculate
        jc      no_result
        jmp     put_a
no_result::
        ret
with_short endp

to_register_pop proc near               ; (FCOMPP, too: `calculate` drops the first of the two)
        call    to_register
        jmp     drop
to_register_pop endp
to_register proc near
        push    ax
        push    cx
        call    get_b
        call    get_a
        pop     cx
        call    calculate
        pop     ax
        jc      no_result
        jmp     put
to_register endp

load_register proc near
        call    get_b
        copy    a, b
        jmp     push_a
load_register endp

exchange proc   near
        push    ax
        call    get_b                   ; (an empty one becomes "indefinite")
        call    get_a
        pop     ax
        call    put
        copy    a, b
        jmp     put_a
exchange endp

store_register proc near
        push    ax
        call    get_a
        pop     ax
        jmp     put
store_register endp
store_register_pop proc near
        call    store_register
        jmp     drop
store_register_pop endp

free    proc    near
        call    place
        mov     used[bx], 0
        ret
free    endp
free_pop proc   near
        call    free
        jmp     drop
free_pop endp

; FCHS, FABS, FTST, FXAM
change  proc    near
        cmp     al, 5
        je      examine
        push    ax
        call    get_a
        pop     ax
        cmp     al, 1
        ja      test_it
        mov     al, a+S
        jne     turn
        mov     al, 80h
turn:   xor     al, 80h
        mov     a+S, al
        jmp     put_a
test_it:
        load    b, nothing
        jmp     compare
examine:
        and     status, not (C0 or C1 or C2 or C3)
        mov     al, 0
        call    place
        push    bx
        call    get_quietly
        pop     bx
        mov     ax, C3 or C0
        cmp     used[bx], 0
        je      examined
        mov     ax, C2
        cmp     a+K, NORMAL
        je      examined
        mov     ax, C3
        cmp     a+K, ZERO
        je      examined
        mov     ax, C2 or C0
        cmp     a+K, INFINITE
        je      examined
        mov     ax, C0
examined:
        cmp     a+S, 0
        je      examined_positive
        or      ax, C1
examined_positive:
        or      status, ax
        ret
change  endp
get_quietly proc near
        mov     di, offset DGROUP:a
        jmp     unpack
get_quietly endp

; FLD1, FLDL2T, FLDL2E, FLDPI, FLDLG2, FLDLN2, FLDZ
load_constant proc near
        cmp     al, 7
        je      no_constant
        mov     ah, 10
        mul     ah
        mov     si, ax
        add     si, offset DGROUP:one
        mov     di, offset DGROUP:a
        call    unpack
        jmp     push_a
no_constant:
        ret
load_constant endp

; ---- Functions -------------------------------------------------------------------------------------------------------------------------------------------------

; Each series is computed from its end to its beginning, with 64 bits and rounded to the nearest, whatever the control word says.
functions proc  near                    ; F2XM1, FYL2X, FPTAN, FPATAN, FXTRACT, nothing, FDECSTP, FINCSTP
        mov     bx, offset first_eight
        jmp     short function
functions endp
more_functions proc near                ; FPREM, FYL2XP1, FSQRT, nothing, FRNDINT, FSCALE
        mov     bx, offset second_eight
function::
        shl     ax, 1
        add     bx, ax
        jmp     word ptr cs:[bx]
more_functions endp
first_eight dw  power_less_1, logarithm, tangent, angle, take_apart, unknown, step_back, step_on
second_eight dw remainder, logarithm_plus_1, square_root, unknown, to_whole, scale, unknown, unknown

nearest macro
        push    control
        mov     control, 33Fh
        endm
as_before macro
        pop     control
        endm

settle_64 proc  near
        mov     al, 3
        jmp     settle_extended
settle_64 endp
; a times the number at SI
times   proc    near
        mov     di, offset DGROUP:b
        call    copy_it
        call    multiply
        jmp     settle_64
times   endp
; a = 1 + a
one_more proc   near
        load    b, one
        call    add_ab
        jmp     settle_64
one_more endp

; The series are computed in 80 bits behind the point: x holds what they are of, a the sum so far, without the 1 it begins with.

; x becomes such a fraction, from a number below 1
fraction_x proc near
        mov     di, offset DGROUP:x
        mov     cx, -1
        sub     cx, word ptr x+E
        jge     is_fraction
        xor     cx, cx
is_fraction:
        jmp     down
fraction_x endp

; a = a x. (The words of the product that are lost all the same are not computed.)
; What a is so far is still to be multiplied by all the terms before it, and so its last words count for nothing: `from_term` is where three bytes say from
; which term on (`digit`) one word, two and three can be left out.
fraction_times proc near
        mov     bx, from_term
        mov     al, byte ptr digit
        xor     dx, dx
        mov     cx, 3
leave_out:
        cmp     al, cs:[bx]
        jb      leave_no_more
        inc     bx
        add     dx, 2
        loop    leave_out
leave_no_more:
        mov     low_end, dx
        mov     di, offset DGROUP:wide
        mov     cx, 10
        xor     ax, ax
        rep     stosw
        mov     si, low_end
fraction_row:
        mov     bx, si
        xor     cx, cx
        mov     di, 6
        sub     di, si
        cmp     di, low_end
        jge     fraction_word
        mov     di, low_end
fraction_word:
        mov     ax, word ptr a[si]
        mul     word ptr x[di]
        add     ax, cx
        adc     dx, 0
        add     wide[bx+di], ax
        adc     dx, 0
        mov     cx, dx
        add     di, 2
        cmp     di, 10
        jb      fraction_word
        mov     wide[bx+di], cx
        add     si, 2
        cmp     si, 10
        jb      fraction_row
        mov     si, offset DGROUP:wide+10
        mov     di, offset DGROUP:a
        mov     cx, 5
        rep     movsw
        ret
fraction_times endp
by_factorial db 11, 15, 19              ; (n - 2)! is more than 2^16, 2^32, 2^48
by_powers db    11, 19, 27              ; 0.0718^((n - 1) / 2) is less than 2^-16, 2^-32, 2^-48
        even

; a = the fraction at SI + a, or - a
fraction_and proc near
        cmp     is_less_one, 0
        jne     fraction_less
        each5   add, adc, a, [si]
        ret
fraction_less:
        mov     di, offset DGROUP:a
        mov     cx, 5
        clc
less_word:
        lodsw
        sbb     ax, [di]
        stosw
        loop    less_word
        ret
fraction_and endp

; five words, the highest in DX and at DI, by BX
fraction_divided proc near
        mov     cx, 5
by_small:
        mov     ax, [di]
        div     bx
        mov     [di], ax
        sub     di, 2
        loop    by_small
        ret
fraction_divided endp

; a = x (1 + a) / BX, or x (1 - a) / BX
fraction_term proc near
        push    bx
        call    fraction_times
        mov     si, offset DGROUP:x
        call    fraction_and
        pop     bx
        xor     dx, dx
        mov     di, offset DGROUP:a+TOP_M
        jmp     fraction_divided
fraction_term endp

; the number 1 + a, or 1 - a
from_fraction proc near
        mov     word ptr a+E, -1
        mov     al, is_less_one
        mov     ah, NORMAL
        mov     word ptr a+S, ax
        mov     di, offset DGROUP:a
        call    normalize
        jmp     one_more
from_fraction endp

square_root proc near
        call    get_a
        call    root
        call    settle_as_told
        jmp     put_a
square_root endp

to_whole proc   near
        call    get_a
        cmp     a+K, NORMAL
        jne     whole_done
        cmp     word ptr a+E, 63
        jge     whole_done
        call    whole_a
        mov     word ptr a+E, 63
        mov     di, offset DGROUP:a
        call    normalize
whole_done:
        cmp     a+K, NO_NUMBER
        jne     whole_number
        call    stays_no_number
whole_number:
        jmp     put_a
to_whole endp

; The 64 bits of a as a whole number, rounded as the control word says (the power is less than 64).
whole_a proc    near
        mov     di, offset DGROUP:a
        mov     cx, 63
        sub     cx, [di+E]
        call    down
        mov     al, 3
        jmp     round
whole_a endp

; ST times two to the power of ST(1), the part before the point
scale   proc    near
        mov     al, 1
        call    get_b
        call    get_a
        call    scale_it
        call    settle_64
        jmp     put_a
scale   endp
scale_it proc   near
        call    no_numbers
        cmp     b+K, ZERO
        je      scaled
        cmp     b+K, INFINITE
        je      scale_far
        mov     cx, 15
        sub     cx, word ptr b+E
        jle     scale_beyond
        cmp     cx, 15
        ja      scaled                  ; (less than one)
        mov     ax, word ptr b+TOP_M
        shr     ax, cl
        cmp     b+S, 0
        je      scale_up
        neg     ax
scale_up:
        add     word ptr a+E, ax
        jno     scaled
scale_beyond:
        mov     ax, 20000
        cmp     b+S, 0
        je      scale_beyond_up
        neg     ax
scale_beyond_up:
        mov     word ptr a+E, ax
scaled: ret
scale_far:
        cmp     b+S, 0
        jne     to_nothing
        cmp     a+K, ZERO
        je      no_scale
        jmp     infinite
to_nothing:
        cmp     a+K, INFINITE
        je      no_scale
        mov     a+K, ZERO
        jmp     clear_a
no_scale:
        jmp     invalid_a
scale_it endp

; The power of two instead of ST, and before it what is left
take_apart proc near
        call    get_a
        cmp     a+K, NORMAL
        jne     apart_special
        copy    z, a
        mov     ax, word ptr a+E
        call    number_in_ax
        call    put_a
        copy    a, z
        mov     word ptr a+E, 0
        jmp     push_a
apart_special:
        cmp     a+K, NO_NUMBER
        jne     apart_no_nan
        call    stays_no_number
apart_no_nan:
        copy    z, a
        cmp     a+K, NO_NUMBER
        je      apart_same
        cmp     a+K, INFINITE
        je      apart_power
        or      status, IS_DIVIDED      ; (of 0: minus infinity)
        mov     a+S, 80h
        call    infinite
        jmp     short apart_same
apart_power:
        mov     a+S, 0
apart_same:
        call    put_a
        copy    a, z
        jmp     push_a
take_apart endp

number_in_ax proc near                  ; the whole number AX becomes a
        cwd
number_in_dx_ax::
        mov     cx, dx
        mov     bx, dx
whole_number_in::                       ; the one in BX:CX:DX:AX
        mov     di, offset DGROUP:a
from_words::
        mov     word ptr [di+G], 0
        mov     byte ptr [di+S], 0
        mov     byte ptr [di+K], NORMAL
        mov     word ptr [di+E], 63
        or      bx, bx
        jns     words_positive
        mov     byte ptr [di+S], 80h
        not     bx
        not     cx
        not     dx
        neg     ax
        cmc
        adc     dx, 0
        adc     cx, 0
        adc     bx, 0
words_positive:
        mov     [di+M], ax
        mov     [di+M+2], dx
        mov     [di+M+4], cx
        mov     [di+TOP_M], bx
        jmp     normalize
number_in_ax endp

step_back proc  near
        dec     top
        and     top, 7
        ret
step_back endp
step_on proc    near
        inc     top
        and     top, 7
        ret
step_on endp

; ST less as many ST(1) as go into it, by steps: C2 says that it is not done. C0 C3 C1 are the last bits of how many.
remainder proc  near
        mov     al, 1
        call    get_b
        call    get_a
        and     status, not C2
        call    remainder_it
        call    settle_64
        jmp     put_a
remainder endp
remainder_it proc near
        call    no_numbers
        cmp     a+K, INFINITE
        je      no_remainder
        cmp     b+K, ZERO
        jne     has_remainder
no_remainder:
        jmp     invalid_a
has_remainder:
        and     status, not (C0 or C1 or C2 or C3)
        cmp     a+K, ZERO
        je      small_already
        cmp     b+K, INFINITE
        je      small_already
        mov     cx, word ptr a+E
        sub     cx, word ptr b+E
        jl      small_already
        mov     dx, word ptr b+E
        cmp     cx, 64
        jl      last_step
        or      status, C2              ; from 32 to 63 bits of it now
        mov     ax, cx
        and     cx, 31
        add     cx, 32
        sub     ax, cx
        add     dx, ax
last_step:
        inc     cx
        xor     bx, bx                  ; how many
        mov     di, 0                   ; the bit above M
remainder_bit:
        shl     bx, 1
        or      di, di
        jnz     goes_in
        mov     si, 6
compare_rest:
        mov     ax, word ptr a+M[si]
        cmp     ax, word ptr b+M[si]
        jb      goes_not_in
        ja      goes_in
        sub     si, 2
        jns     compare_rest
goes_in:
        mov     ax, word ptr b+M
        sub     word ptr a+M, ax
        mov     ax, word ptr b+M+2
        sbb     word ptr a+M+2, ax
        mov     ax, word ptr b+M+4
        sbb     word ptr a+M+4, ax
        mov     ax, word ptr b+TOP_M
        sbb     word ptr a+TOP_M, ax
        inc     bx
goes_not_in:
        dec     cx
        jz      remainder_bits_done
        xor     di, di
        left5   a
        rcl     di, 1
        jmp     remainder_bit
remainder_bits_done:
        mov     word ptr a+E, dx
        test    status, C2
        jnz     to_be_continued
        xor     ax, ax
        test    bl, 4
        jz      bit_2_is_0
        or      ax, C0
bit_2_is_0:
        test    bl, 2
        jz      bit_1_is_0
        or      ax, C3
bit_1_is_0:
        test    bl, 1
        jz      bit_0_is_0
        or      ax, C1
bit_0_is_0:
        or      status, ax
to_be_continued:
        mov     di, offset DGROUP:a
        jmp     normalize
small_already:
        ret
remainder_it endp

; 2 to the power of ST, less 1, for ST from 0 to a half: with z = ST ln 2, z (1 + z/2 (1 + z/3 (1 + ...)))
power_less_1 proc near
        call    get_a
        cmp     a+K, NORMAL
        jne     power_done
        nearest
        load    b, ln_2
        call    multiply
        call    settle_64
        copy    x, a
        copy    y, a
        mov     al, a+S
        mov     is_less_one, al
        call    fraction_x
        call    clear_a
        mov     digit, 18
        mov     from_term, offset by_factorial
power_term:
        mov     bx, digit
        call    fraction_term
        dec     digit
        cmp     digit, 1
        ja      power_term
        call    from_fraction
        mov     si, offset DGROUP:y
        call    times
        as_before
power_done:
        jmp     put_a
power_less_1 endp

; ST(1) times the logarithm of ST to the base 2: ST is m times 2 to the power of e, with m near 1. With s = (m - 1) / (m + 1) the logarithm of m is
; 2 / ln 2 (s + s^3/3 + s^5/5 + ...)
logarithm proc  near
        call    get_a
        cmp     a+K, NORMAL
        jne     logarithm_special
        cmp     a+S, 0
        je      logarithm_of
logarithm_none:
        call    invalid_a
        jmp     instead_of_two
logarithm_special:
        cmp     a+K, NO_NUMBER
        je      logarithm_same
        cmp     a+K, ZERO
        jne     logarithm_infinite
        or      status, IS_DIVIDED
        mov     a+S, 80h
        call    infinite
        jmp     short logarithm_same
logarithm_infinite:
        cmp     a+S, 0
        jne     logarithm_none
logarithm_same:
        jmp     times_second
logarithm_of:
        nearest
        mov     ax, word ptr a+E
        mov     word ptr a+E, 0
        cmp     word ptr a+TOP_M, 0B505h
        jb      near_1
        inc     ax
        dec     word ptr a+E
near_1: mov     digit, ax
        copy    y, a
        load    b, one
        call    subtract
        copy    x, a                    ; (exact)
        copy    a, y
        call    one_more
        call    half_logarithm
        copy    z, a
        mov     ax, trial+10            ; e
        call    number_in_ax
        copy    b, z
        call    add_ab
        call    settle_64
        as_before
        jmp     times_second
logarithm endp

; ... of 1 + ST, exact also when ST is very small: s = ST / (ST + 2)
logarithm_plus_1 proc near
        call    get_a
        cmp     a+K, NORMAL
        jne     times_second
        nearest
        copy    x, a
        load    b, one
        inc     word ptr b+E
        call    add_ab
        call    settle_64
        call    half_logarithm
        as_before
times_second::
        copy    z, a
        mov     al, 1
        call    get_b
        copy    a, z
        call    multiply
        call    settle_64
instead_of_two::
        mov     al, 1
        call    put
        jmp     drop
logarithm_plus_1 endp

; the logarithm of m to the base 2, with m - 1 in x and m + 1 in a; `digit` is kept in trial+10
half_logarithm proc near
        mov     ax, digit
        mov     trial+10, ax
        copy    b, x
        call    divide_by
        call    settle_64
        mov     cx, 0                   ; (the terms have all the same sign)
        mov     bx, 27
        call    odd_series
        load    b, two_by_ln_2
        call    multiply
        jmp     settle_64
half_logarithm endp

; With s = a: s + s^3/3 + s^5/5 ..., or with CX 80h s - s^3/3 + s^5/5 ..., up to the power BX
odd_series proc near
        mov     from_term, offset by_powers
        mov     digit, bx
        mov     is_less_one, cl
        copy    y, a
        mov     si, offset DGROUP:a
        call    times
        copy    x, a
        call    fraction_x
        call    clear_a
odd_term:
        call    fraction_times
        mov     bx, digit               ; 1 / BX
        mov     ax, 0
        mov     di, offset DGROUP:rest
        mov     cx, 5
        rep     stosw
        mov     di, offset DGROUP:rest+8
        mov     dx, 1
        call    fraction_divided
        mov     si, offset DGROUP:rest
        call    fraction_and
        sub     digit, 2
        cmp     digit, 1
        ja      odd_term
        call    fraction_times
        call    from_fraction
        mov     si, offset DGROUP:y
        jmp     times
odd_series endp

; The tangent of ST, from 0 to a quarter of pi, and a 1 before it. The sine is x (1 - x^2/(2 3) (1 - x^2/(4 5) (...))), the cosine 1 - x^2/(1 2) (1 - x^2/(3 4) (...)).
tangent proc    near
        call    get_a
        cmp     a+K, NORMAL
        jne     tangent_done
        nearest
        copy    y, a
        mov     si, offset DGROUP:a
        call    times
        copy    x, a
        call    fraction_x
        mov     is_less_one, 80h
        mov     bx, 19
        call    circle_series
        mov     si, offset DGROUP:y
        call    times
        copy    z, a
        mov     bx, 20
        call    circle_series
        copy    b, a
        copy    a, z
        call    divide
        call    settle_64
        as_before
tangent_done:
        call    put_a
        load    a, one
        jmp     push_a
tangent endp

; 1 - x/((BX-1) BX) (1 - ...) from the last term down to the first
circle_series proc near
        mov     from_term, offset by_factorial
        mov     digit, bx
        call    clear_a
circle_term:
        mov     ax, digit
        mov     bx, ax
        dec     ax
        mul     bx
        mov     bx, ax
        call    fraction_term
        sub     digit, 2
        cmp     digit, 1
        ja      circle_term
        jmp     from_fraction
circle_series endp

; The angle whose tangent is ST(1) / ST, for 0 <= ST(1) < ST: t - t^3/3 + t^5/5 ... Above a twelfth of pi, a sixth of pi is taken off: (t root(3) - 1) / (t + root(3))
angle   proc    near
        call    get_a
        copy    z, a
        mov     al, 1
        call    get_b
        copy    a, b
        copy    b, z
        nearest
        call    divide
        call    settle_64
        cmp     a+K, NORMAL
        jne     angle_done
        mov     al, 0
        cmp     word ptr a+E, -2
        jl      angle_small
        jg      angle_large
        cmp     word ptr a+TOP_M, 8930h
        jb      angle_small
angle_large:
        copy    y, a
        load    b, root_3
        call    add_ab
        call    settle_64
        copy    z, a
        copy    a, y
        load    b, root_3
        call    multiply
        call    settle_64
        load    b, one
        call    subtract
        call    settle_64
        copy    b, z
        call    divide
        call    settle_64
        mov     al, 1
angle_small:
        push    ax
        mov     cx, 80h
        mov     bx, 37
        call    odd_series
        pop     ax
        or      al, al
        jz      angle_done
        load    b, pi_6
        call    add_ab
        call    settle_64
angle_done:
        as_before
        jmp     instead_of_two
angle   endp

; ---- Numbers from memory --------------------------------------------------------------------------------------------------------------------------------------

; Each takes the operand into b.
take_short proc near
        les     si, operand
        mov     ax, es:[si]
        cwd
        mov     cx, dx
        mov     bx, dx
        jmp     short took_words
take_short endp
take_long proc  near
        les     si, operand
        mov     ax, es:[si]
        mov     dx, es:[si+2]
        mov     bx, dx
        mov     cl, 15
        sar     bx, cl
        mov     cx, bx
took_words::
        mov     di, offset DGROUP:b
        push    ds
        pop     es
        jmp     from_words
take_long endp

take_float proc near
        les     si, operand
        mov     ax, es:[si]
        mov     dx, es:[si+2]
        push    ds
        pop     es
        mov     di, offset DGROUP:b
        mov     cx, dx
        and     ch, 80h
        mov     [di+S], ch
        mov     cx, dx
        shl     cx, 1
        mov     cl, ch
        mov     ch, 0                   ; the power
        mov     dh, dl                  ; 24 bits, in DX and AH
        mov     dl, ah
        mov     ah, al
        mov     al, 0
        or      dh, 80h
        xor     bx, bx
        mov     [di+G], bx
        mov     [di+M], bx
        mov     [di+M+2], bx
        mov     [di+M+4], ax
        mov     [di+TOP_M], dx
        mov     ax, 255
        mov     bx, 127
        jmp     short took_power
take_float endp

take_double proc near
        les     si, operand
        mov     di, offset DGROUP:b
        mov     word ptr [di+G], 0
        mov     byte ptr [di+M], 0
        mov     ax, es:[si]             ; the 53 bits a byte higher, and then 3 bits
        mov     [di+M+1], ax
        mov     ax, es:[si+2]
        mov     [di+M+3], ax
        mov     ax, es:[si+4]
        mov     [di+M+5], ax
        mov     dx, es:[si+6]
        push    ds
        pop     es
        push    dx
        mov     al, dl
        and     al, 0Fh
        or      al, 10h
        mov     [di+TOP_M+1], al
        and     dh, 80h
        mov     [di+S], dh
        mov     cx, 3
double_up:
        shl     word ptr [di+M], 1
        rcl     word ptr [di+M+2], 1
        rcl     word ptr [di+M+4], 1
        rcl     word ptr [di+TOP_M], 1
        loop    double_up
        pop     ax
        mov     cl, 4
        and     ah, 7Fh
        shr     ax, cl
        mov     cx, ax
        mov     ax, 2047
        mov     bx, 1023
took_power::                            ; CX: the power as it is written, AX the largest that can be written, BX what is to be taken off
        mov     byte ptr [di+K], NORMAL
        cmp     cx, ax
        je      took_special
        sub     cx, bx
        mov     [di+E], cx
        add     cx, bx
        jnz     took_it
        inc     word ptr [di+E]         ; (the first bit is not there)
        and     byte ptr [di+TOP_M+1], 7Fh
        call    normalize
        cmp     byte ptr [di+K], ZERO
        je      took_it
        or      status, IS_TINY
        ret
took_special:
        mov     ax, [di+TOP_M]
        shl     ax, 1
        or      ax, [di+M+4]
        or      ax, [di+M+2]
        or      ax, [di+M]
        mov     byte ptr [di+K], INFINITE
        jz      took_it
        mov     byte ptr [di+K], NO_NUMBER
took_it:
        ret
take_double endp

load_short proc near
        call    take_short
        jmp     short load_b
load_short endp
load_long proc  near
        call    take_long
        jmp     short load_b
load_long endp
load_float proc near
        call    take_float
        jmp     short load_b
load_float endp
load_double proc near
        call    take_double
load_b::
        copy    a, b
        cmp     a+K, NO_NUMBER
        jne     load_a
        call    stays_no_number
load_a::
        jmp     push_a
load_double endp
load_whole proc near
        les     si, operand
        mov     ax, es:[si]
        mov     dx, es:[si+2]
        mov     cx, es:[si+4]
        mov     bx, es:[si+6]
        call    took_words
        jmp     load_b
load_whole endp
load_extended proc near
        les     si, operand
        mov     di, offset DGROUP:a
        call    unpack
        push    ds
        pop     es
        jmp     push_a
load_extended endp

; Eighteen digits, two in a byte, the last ones first; then the sign.
load_decimal proc near
        call    clear_a
        mov     si, 9
two_digits:
        dec     si
        js      all_decimal
        push    si
        push    es
        les     bx, operand
        mov     al, es:[bx+si]
        pop     es
        mov     cl, 4
        mov     ah, al
        shr     al, cl
        call    ten_times
        mov     al, ah
        and     al, 0Fh
        call    ten_times
        pop     si
        jmp     two_digits
all_decimal:
        les     bx, operand
        mov     al, es:[bx+9]
        push    ds
        pop     es
        and     al, 80h
        mov     a+S, al
        mov     a+K, NORMAL
        mov     word ptr a+E, 63
        mov     di, offset DGROUP:a
        call    normalize
        jmp     push_a
load_decimal endp
ten_times proc  near                    ; the 64 bits of a times 10, and AL
        push    ax
        mov     ah, 0
        mov     cx, ax
        mov     bx, 10
        xor     si, si
ten_word:
        mov     ax, word ptr a+M[si]
        mul     bx
        add     ax, cx
        adc     dx, 0
        mov     word ptr a+M[si], ax
        mov     cx, dx
        add     si, 2
        cmp     si, 8
        jb      ten_word
        pop     ax
        ret
ten_times endp

; ---- Numbers to memory --------------------------------------------------------------------------------------------------------------------------------------------

store_extended_pop proc near
        call    get_a
        les     di, operand
        call    pack
        jmp     stored_pop
store_extended_pop endp

store_float_pop proc near
        call    store_float
        jmp     stored_pop
store_float_pop endp
store_float proc near
        call    get_a
        mov     least, -126
        mov     most, 127
        mov     al, 0
        call    settle
        mov     cx, 7Fh                 ; what the power is written with
        mov     dx, 0FFh
        call    written_power
        mov     bx, word ptr a+M+4
        mov     dx, word ptr a+TOP_M
        mov     al, bh                  ; 24 bits down by eight
        mov     ah, dl
        mov     dl, dh
        and     dl, 7Fh
        mov     dh, cl
        shr     dh, 1
        jnc     even_power
        or      dl, 80h
even_power:
        or      dh, a+S
        les     di, operand
        stosw
        mov     ax, dx
        stosw
        ret
store_float endp

store_double_pop proc near
        call    store_double
stored_pop::
        push    ds
        pop     es
        jmp     drop
store_double_pop endp
store_double proc near
        call    get_a
        mov     least, -1022
        mov     most, 1023
        mov     al, 2
        call    settle
        mov     cx, 3FFh
        mov     dx, 7FFh
        call    written_power
        push    cx
        mov     cx, 11
double_down:
        right5  a
        loop    double_down
        pop     dx
        mov     cl, 4
        shl     dx, cl
        mov     ax, word ptr a+TOP_M
        and     ax, 0Fh
        or      dx, ax
        or      dh, a+S
        les     di, operand
        mov     si, offset DGROUP:a+M
        movsw
        movsw
        movsw
        mov     ax, dx
        stosw
        ret
store_double endp
; CX: the power of a as it is written, with CX to be added, and DX for what is no number
written_power proc near
        cmp     a+K, ZERO
        ja      written_special
        je      written_zero
        add     cx, word ptr a+E
        ret
written_zero:
        xor     cx, cx
        ret
written_special:
        push    dx
        cmp     a+K, NO_NUMBER
        jne     written_infinite
        call    stays_no_number
written_infinite:
        pop     cx
        ret
written_power endp

; ST as a whole number of CX words. One that has no room becomes the least of all, 8000h and zeros.
store_short_pop proc near
        call    store_short
        jmp     stored_pop
store_short_pop endp
store_long_pop proc near
        call    store_long
        jmp     stored_pop
store_long_pop endp
store_whole_pop proc near
        mov     cx, 4
        call    store_words
        jmp     stored_pop
store_whole_pop endp
store_long proc near
        mov     cx, 2
        jmp     short store_words
store_long endp
store_short proc near
        mov     cx, 1
store_words::
        push    cx
        call    get_a
        push    status
        pop     rest                    ; (one that has no room is not rounded either)
        call    whole_or_none
        pop     cx
        jc      no_room
        mov     si, 8                   ; what is above has to be 0
        mov     bx, cx
        shl     bx, 1
above:  cmp     si, bx
        je      above_done
        sub     si, 2
        cmp     word ptr a+M[si], 0
        jne     no_room
        jmp     above
above_done:
        mov     ax, word ptr a+G[bx]    ; and the first bit, but for the least of all
        or      ax, ax
        jns     has_room
        cmp     a+S, 0
        je      no_room
        shl     ax, 1
        mov     si, bx
        sub     si, 2
rest_is_zero:
        jz      looked_at
        sub     si, 2
        or      ax, word ptr a+M[si]
        or      si, si
        jmp     rest_is_zero
looked_at:
        or      ax, ax
        jnz     no_room
has_room:
        cmp     a+S, 0
        je      write_words
        not     word ptr a+TOP_M
        not     word ptr a+M+4
        not     word ptr a+M+2
        neg     word ptr a+M
        cmc
        adc     word ptr a+M+2, 0
        adc     word ptr a+M+4, 0
        adc     word ptr a+TOP_M, 0
write_words:
        les     di, operand
        mov     si, offset DGROUP:a+M
        rep     movsw
        ret
no_room:
        push    rest
        pop     status
        or      status, IS_INVALID
        les     di, operand
        xor     ax, ax
        dec     cx
        rep     stosw
        mov     ax, 8000h
        stosw
        ret
store_short endp

; a as a whole number in its 64 bits. With the carry flag there is none.
whole_or_none proc near
        cmp     a+K, ZERO
        je      is_nothing
        ja      is_none
        cmp     word ptr a+E, 63
        jg      is_none
        call    whole_a
        cmp     word ptr a+E, 63
        jg      is_none                 ; (rounded up to 65 bits)
is_nothing:
        clc
        ret
is_none:
        stc
        ret
whole_or_none endp

store_decimal_pop proc near
        call    get_a
        push    status
        pop     rest
        call    whole_or_none
        jc      no_decimal
        cmp     word ptr a+TOP_M, 0DE0h ; 10^18 is 0DE0 B6B3 A764 0000
        ja      no_decimal
        jb      is_decimal
        cmp     word ptr a+M+4, 0B6B3h
        ja      no_decimal
        jb      is_decimal
        cmp     word ptr a+M+2, 0A764h
        jae     no_decimal
is_decimal:
        les     di, operand
        mov     cx, 9
decimal_byte:
        call    last_digit
        mov     bl, dl
        push    bx
        call    last_digit
        pop     ax
        shl     dl, 1
        shl     dl, 1
        shl     dl, 1
        shl     dl, 1
        or      al, dl
        stosb
        loop    decimal_byte
        mov     al, a+S
        stosb
        jmp     stored_pop
no_decimal:
        push    rest
        pop     status
        or      status, IS_INVALID
        les     di, operand
        xor     ax, ax
        stosw
        stosw
        stosw
        mov     ax, 0C000h
        stosw
        mov     ax, 0FFFFh
        stosw
        jmp     stored_pop
store_decimal_pop endp
last_digit proc near                    ; the 64 bits of a by 10, the rest in DL
        mov     bx, 10
        xor     dx, dx
        mov     si, 6
last_word:
        mov     ax, word ptr a+M[si]
        div     bx
        mov     word ptr a+M[si], ax
        sub     si, 2
        jns     last_word
        ret
last_digit endp

; ---- The coprocessor itself ----------------------------------------------------------------------------------------------------------------------------------------

; FENI and FDISI (of the 8087), FCLEX, FINIT, FSETPM
of_control proc near
        cmp     al, 2
        jb      control_done
        je      clear_errors
        cmp     al, 3
        je      begin
control_done::
        ret
clear_errors:
        and     status, 7F00h
        ret
begin::
        mov     control, 37Fh
        xor     ax, ax
        mov     status, ax
        mov     top, ax
        mov     di, offset DGROUP:used
        mov     cx, 4
        rep     stosw
        ret
of_control endp

load_control proc near
        les     si, operand
        mov     ax, es:[si]
        mov     control, ax
        push    ds
        pop     es
        ret
load_control endp
store_control proc near
        mov     ax, control
        jmp     short store_word
store_control endp
store_status proc near
        call    whole_status
store_word::
        les     di, operand
        stosw
        push    ds
        pop     es
        ret
store_status endp
status_to_ax proc near
        or      al, al
        jnz     control_done
        call    whole_status
        mov     [bp+ITS_AX], ax
        ret
status_to_ax endp

; The status word: with the number of ST, and bit 7 for an error that is not masked
whole_status proc near
        mov     dx, status
        mov     ax, control
        not     ax
        and     ax, dx
        and     ax, 3Fh
        jz      all_masked
        or      dl, 80h
all_masked:
        mov     ax, top
        mov     cl, 11
        shl     ax, cl
        or      ax, dx
        ret
whole_status endp

; Seven words: control, status, what each register holds (0 a number, 1 zero, 2 another thing, 3 nothing), the last instruction, its operand. The last two are
; not known here and are 0.
store_environment proc near
        mov     ax, control
        les     di, operand
        stosw
        call    whole_status
        stosw
        mov     cx, 8
        mov     bx, 7
        xor     dx, dx
tag:    shl     dx, 1
        shl     dx, 1
        mov     al, 3
        cmp     used[bx], 0
        je      tagged
        mov     si, bx
        shl     si, 1
        shl     si, 1
        add     si, bx
        shl     si, 1
        mov     al, 2
        push    cx
        mov     cx, word ptr regs+8[si]
        and     ch, 7Fh
        cmp     cx, 7FFFh
        je      tag_found
        or      cx, word ptr regs+6[si]
        mov     al, 1
        jz      tag_found
        mov     al, 0
tag_found:
        pop     cx
tagged: or      dl, al
        dec     bx
        loop    tag
        mov     ax, dx
        stosw
        xor     ax, ax
        mov     cx, 4
        rep     stosw
        or      control, 3Fh
        mov     word ptr operand, di
        push    ds
        pop     es
        ret
store_environment endp
load_environment proc near
        les     si, operand
        mov     ax, es:[si]
        mov     control, ax
        mov     ax, es:[si+2]
        mov     dx, ax
        and     ax, 477Fh
        mov     status, ax
        mov     cl, 11
        shr     dx, cl
        and     dx, 7
        mov     top, dx
        mov     ax, es:[si+4]
        push    ds
        pop     es
        xor     bx, bx
untag:  mov     dl, al
        and     dl, 3
        sub     dl, 3                   ; (nothing: 0)
        mov     used[bx], dl
        shr     ax, 1
        shr     ax, 1
        inc     bx
        cmp     bx, 8
        jb      untag
        add     word ptr operand, 14
        ret
load_environment endp

; The same, and the eight registers from ST on
store_state proc near
        call    store_environment
        les     di, operand
        mov     cx, 8
        mov     dl, 0
store_next:
        mov     al, dl
        call    place
        push    cx
        mov     cx, 5
        rep     movsw
        pop     cx
        inc     dl
        loop    store_next
        push    ds
        pop     es
        jmp     begin
store_state endp
load_state proc near
        call    load_environment
        mov     dl, 0
load_next:
        mov     al, dl
        call    place
        mov     di, si
        push    ds
        lds     si, operand
        mov     cx, 5
        rep     movsw
        pop     ds
        mov     word ptr operand, si
        inc     dl
        cmp     dl, 8
        jb      load_next
        ret
load_state endp

EMULATOR_TEXT ends

; ---- For the library -------------------------------------------------------------------------------------------------------------------------------------------------

_TEXT   segment word public 'CODE'
        assume  cs:_TEXT, ds:DGROUP
        public  __emulator_begin, __emulator_end

FIRST_INTERRUPT equ 34h

__emulator_begin proc THERE
        push    bp
        mov     bp, sp
        push    si
        push    ds
        xor     si, si
        mov     cx, 10
keep:   mov     al, FIRST_INTERRUPT+10
        sub     al, cl
        mov     ah, 35h
        int     21h
        mov     word ptr before[si], bx
        mov     word ptr before+2[si], es
        add     si, 4
        loop    keep
        mov     ax, EMULATOR_TEXT
        mov     ds, ax
        assume  ds:nothing
        mov     cx, 10
        mov     dx, offset EMULATOR_TEXT:put_back
        cmp     word ptr [bp+FIRST], 0
        jne     set_all
        mov     dx, offset EMULATOR_TEXT:compute
set_all:
        mov     al, FIRST_INTERRUPT-1
        add     al, cl
        cmp     al, 3Dh
        jne     set_one
        cmp     word ptr [bp+FIRST], 0
        jne     set_one
        push    dx
        mov     dx, offset EMULATOR_TEXT:wait_only
        mov     ah, 25h
        int     21h
        pop     dx
        loop    set_all
set_one:
        mov     ah, 25h
        int     21h
        loop    set_all
        pop     ds
        pop     si
        pop     bp
        ret
__emulator_begin endp

__emulator_end proc THERE
        push    si
        push    ds
        mov     ax, DGROUP
        mov     es, ax
        mov     si, 36
        assume  es:DGROUP
put_all:
        lds     dx, es:before[si]
        mov     ax, si
        shr     ax, 1
        shr     ax, 1
        add     al, FIRST_INTERRUPT
        mov     ah, 25h
        int     21h
        sub     si, 4
        jns     put_all
        pop     ds
        pop     si
        ret
__emulator_end endp
_TEXT   ends
        end
