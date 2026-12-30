// Numbers of 8 bytes multiplied, divided and shifted by a variable with what every processor has: a word at a time, and a bit at a time.
#include "build/codegen16/wide_numbers.hpp"

namespace cb::build::codegen16 {

Wide WideNumbers::multiply_words(const Wide& a, const Wide& b, Node*& first) {
    const int x = in_frame(a, first), y = in_frame(b, first), r = trees_.record_variable(8)->local;
    // (the words of the product from the lowest on: BX has the one that is being added up, CX the next, [r+6] the last)
    first = trees_.after(first, piece({
                                    {{0x8B, 0x86}, x},                      // mov ax,[x]
                                    {{0xF7, 0xA6}, y},                      // mul word [y]
                                    {{0x89, 0x86}, r},                      // mov [r],ax
                                    {{0x8B, 0xDA}},                         // mov bx,dx
                                    {{0x33, 0xC9}},                         // xor cx,cx
                                    {{0xC7, 0x86}, r, 6},                   // mov word [r+6],0
                                    {{0x00, 0x00}},
                                    {{0x8B, 0x86}, x},                      // [x] * [y+2]
                                    {{0xF7, 0xA6}, y, 2},
                                    {{0x03, 0xD8}},                         // add bx,ax
                                    {{0x13, 0xCA}},                         // adc cx,dx
                                    {{0x83, 0x96}, r, 6},                   // adc word [r+6],0
                                    {{0x00}},
                                    {{0x8B, 0x86}, x, 2},                   // [x+2] * [y]
                                    {{0xF7, 0xA6}, y},
                                    {{0x03, 0xD8}},
                                    {{0x13, 0xCA}},
                                    {{0x83, 0x96}, r, 6},
                                    {{0x00}},
                                    {{0x89, 0x9E}, r, 2},                   // mov [r+2],bx
                                    {{0x8B, 0x86}, x},                      // [x] * [y+4]
                                    {{0xF7, 0xA6}, y, 4},
                                    {{0x03, 0xC8}},                         // add cx,ax
                                    {{0x11, 0x96}, r, 6},                   // adc [r+6],dx
                                    {{0x8B, 0x86}, x, 2},                   // [x+2] * [y+2]
                                    {{0xF7, 0xA6}, y, 2},
                                    {{0x03, 0xC8}},
                                    {{0x11, 0x96}, r, 6},
                                    {{0x8B, 0x86}, x, 4},                   // [x+4] * [y]
                                    {{0xF7, 0xA6}, y},
                                    {{0x03, 0xC8}},
                                    {{0x11, 0x96}, r, 6},
                                    {{0x89, 0x8E}, r, 4},                   // mov [r+4],cx
                                    {{0x8B, 0x86}, x},                      // [x] * [y+6]
                                    {{0xF7, 0xA6}, y, 6},
                                    {{0x01, 0x86}, r, 6},                   // add [r+6],ax
                                    {{0x8B, 0x86}, x, 2},                   // [x+2] * [y+4]
                                    {{0xF7, 0xA6}, y, 4},
                                    {{0x01, 0x86}, r, 6},
                                    {{0x8B, 0x86}, x, 4},                   // [x+4] * [y+2]
                                    {{0xF7, 0xA6}, y, 2},
                                    {{0x01, 0x86}, r, 6},
                                    {{0x8B, 0x86}, x, 6},                   // [x+6] * [y]
                                    {{0xF7, 0xA6}, y},
                                    {{0x01, 0x86}, r, 6},
                                }));
    return halves(r);
}

Wide WideNumbers::divide_bits(const Wide& a, const Wide& b, bool remainder, Node*& first) {
    const int x = in_frame(a, first), y = in_frame(b, first), n = trees_.record_variable(2)->local;
    // (the remainder is DX:CX:BX:AX; the bits of x go into it at the top, and those of the quotient come into x at the bottom)
    first = trees_.after(first, piece({
                                    {{0x8B, 0x86}, y},                      // mov ax,[y]
                                    {{0x0B, 0x86}, y, 2},                   // or ax,[y+2]
                                    {{0x0B, 0x86}, y, 4},                   // or ax,[y+4]
                                    {{0x0B, 0x86}, y, 6},                   // or ax,[y+6]
                                    {{0x75, 0x02}},                         // jnz by_some
                                    {{0xF7, 0xF0}},                         // div ax: by 0, as the processor says it
                                    {{0xC7, 0x86}, n},                      // by_some: mov word [n],64
                                    {{0x40, 0x00}},
                                    {{0x33, 0xC0}},                         // xor ax,ax
                                    {{0x33, 0xDB}},                         // xor bx,bx
                                    {{0x33, 0xC9}},                         // xor cx,cx
                                    {{0x33, 0xD2}},                         // xor dx,dx
                                    {{0xD1, 0xA6}, x},                      // next: shl word [x],1
                                    {{0xD1, 0x96}, x, 2},                   // rcl word [x+2],1
                                    {{0xD1, 0x96}, x, 4},                   // rcl word [x+4],1
                                    {{0xD1, 0x96}, x, 6},                   // rcl word [x+6],1
                                    {{0xD1, 0xD0}},                         // rcl ax,1
                                    {{0xD1, 0xD3}},                         // rcl bx,1
                                    {{0xD1, 0xD1}},                         // rcl cx,1
                                    {{0xD1, 0xD2}},                         // rcl dx,1
                                    {{0x72, 0x1E}},                         // jc more
                                    {{0x3B, 0x96}, y, 6},                   // cmp dx,[y+6]
                                    {{0x72, 0x2C}},                         // jb less
                                    {{0x77, 0x16}},                         // ja more
                                    {{0x3B, 0x8E}, y, 4},                   // cmp cx,[y+4]
                                    {{0x72, 0x24}},                         // jb less
                                    {{0x77, 0x0E}},                         // ja more
                                    {{0x3B, 0x9E}, y, 2},                   // cmp bx,[y+2]
                                    {{0x72, 0x1C}},                         // jb less
                                    {{0x77, 0x06}},                         // ja more
                                    {{0x3B, 0x86}, y},                      // cmp ax,[y]
                                    {{0x72, 0x14}},                         // jb less
                                    {{0x2B, 0x86}, y},                      // more: sub ax,[y]
                                    {{0x1B, 0x9E}, y, 2},                   // sbb bx,[y+2]
                                    {{0x1B, 0x8E}, y, 4},                   // sbb cx,[y+4]
                                    {{0x1B, 0x96}, y, 6},                   // sbb dx,[y+6]
                                    {{0xFF, 0x86}, x},                      // inc word [x]
                                    {{0xFF, 0x8E}, n},                      // less: dec word [n]
                                    {{0x75, 0xAE}},                         // jnz next
                                    {{0x89, 0x86}, y},                      // mov [y],ax
                                    {{0x89, 0x9E}, y, 2},                   // mov [y+2],bx
                                    {{0x89, 0x8E}, y, 4},                   // mov [y+4],cx
                                    {{0x89, 0x96}, y, 6},                   // mov [y+6],dx
                                }));
    return halves(remainder ? y : x);
}

// `n`: the variable with the count, of which the low 6 bits count.
void WideNumbers::shift_bits(Op op, int x, int n, bool with_sign, Node*& first) {
    const std::uint8_t top = with_sign ? 0xBE : 0xAE;
    first = trees_.after(first, op == Op::Shl ? piece({
                                                    {{0x8B, 0x8E}, n},              // mov cx,[n]
                                                    {{0x81, 0xE1, 0x3F, 0x00}},     // and cx,63
                                                    {{0xE3, 0x12}},                 // jcxz end
                                                    {{0xD1, 0xA6}, x},              // next: shl word [x],1
                                                    {{0xD1, 0x96}, x, 2},           // rcl word [x+2],1
                                                    {{0xD1, 0x96}, x, 4},           // rcl word [x+4],1
                                                    {{0xD1, 0x96}, x, 6},           // rcl word [x+6],1
                                                    {{0xE2, 0xEE}},                 // loop next
                                                })
                                              : piece({
                                                    {{0x8B, 0x8E}, n},
                                                    {{0x81, 0xE1, 0x3F, 0x00}},
                                                    {{0xE3, 0x12}},
                                                    {{0xD1, top}, x, 6},            // next: sar (or shr) word [x+6],1
                                                    {{0xD1, 0x9E}, x, 4},           // rcr word [x+4],1
                                                    {{0xD1, 0x9E}, x, 2},           // rcr word [x+2],1
                                                    {{0xD1, 0x9E}, x},              // rcr word [x],1
                                                    {{0xE2, 0xEE}},
                                                }));
}

}  // namespace cb::build::codegen16
