// C that loses the segment of a far pointer is found whatever stands between the two pointers, and C that keeps it is left alone.
#include "build/lost_segment.hpp"

#include <string>

#include "core/testing.hpp"

using cb::build::lost_segment::find;

namespace {

std::string function(const std::string& body) {
    return "int __cdecl16far f(a1,a2,a3)\nint a1;\nWORD __far *a2;\ns_f_a3 __far *a3;\n{\n  int i;\n  WORD *n;\n  BYTE __far *p;\n  DWORD __far *q;\n  " + body + "\n}\n";
}

}  // namespace

CB_TEST("build.lost_segment.every_way_between_two_far_pointers", [] {
    for (const char* body : {
             "g((BYTE __far *)((int)((BYTE __far *)a3 + 8)));",                                             // (NETDI's 17:06CE)
             "g((BYTE __far *)((int)(code *)(BYTE __far *)a3));",                                          // (MNMSHCO's 3:0ED6)
             "*(DWORD __far *)((BYTE __far *)(((BYTE *)(((s_f_a3 __far *)codebreaker_frame.p)) + 0xe))) = 4;",  // (WINFILE's 11:0430)
             "if (*(WORD __far *)((BYTE __far *)(((BYTE *)(((s_f_a3 __far *)a3)) + 0x134))) == a1) g(a1);",     // (MNMFT_'s 5:052E)
             "return *((BYTE __far *)(((int)(WORD __far *)a2 + 0x33))) & 0x10;",                            // (GDI's 1:382D)
             "g((BYTE __far *)&((s_f_a3 *)(s_f_a3 __far *)a3)->f_4);",
             "g((BYTE __far *)(int)(*(BYTE __far * *)(a1 + 4)));",
             "p = (BYTE *)a2;",
             "i = (int)a2; g((BYTE __far *)i);",
             "*q = (BYTE __far *)(BYTE *)(int)FP_OFF(a2);",
         })
        CB_CHECK(find(function(body)).has_value());
});

CB_TEST("build.lost_segment.c_that_keeps_it_is_no_place", [] {
    for (const char* body : {
             // an offset beside a segment of its own (TYPELIB's 2:46C0, COMMDLG's 5:1B9A)
             "i = *((WORD __far *)MK_FP((*(WORD *)((char *)&(*(BYTE __far * *)((BYTE *)codebreaker_frame.a + 0x10)) + 2)), (i + 10)));",
             "*((int __far *)MK_FP(i, &((s_f_a3 *)(int)FP_OFF((*(s_f_a3 __far * *)((BYTE *)codebreaker_frame.a + 0x4))))->f_c)) = 10;",
             // the offset stored as a word, the segment by the next statement (TYPELIB's 7:4F96)
             "*a2 = (WORD __far *)(WORD *)(int)FP_OFF(a3); *((WORD __far *)MK_FP(FP_SEG(a2), (WORD *)(int)FP_OFF(a2) + 1)) = FP_SEG(a3);",
             "g((BYTE __far *)a3 + 8);",
             "g((BYTE __far *)((WORD __far *)a3 + 8));",
             "g((BYTE __far *)((s_f_a3 *)n)->f_4);",
             "g((BYTE __far *)(int)*a2);",                                    // (a word read through it: a place in the data segment)
             "g((BYTE __far *)(DWORD)a2);",
             "g((BYTE __far *)&a1);",
             "i = (int)a2; i = a1 + 4; g((BYTE __far *)i);",                  // (the variable was set again)
             "i = (int)a2; if (a1) { i = a1; } g((BYTE __far *)i);",
             "*(BYTE **)p = (BYTE *)a2;",
         }) {
        const auto found = find(function(body));
        CB_CHECK_EQ(found.value_or(""), std::string());
    }
});
