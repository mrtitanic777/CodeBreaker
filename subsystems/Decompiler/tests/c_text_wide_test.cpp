// Tests of c_text_wide.cpp: values of 9 to 16 bytes in the decompiler's x64 C, made calls of the header's functions.
#include <string>

#include "core/testing.hpp"
#include "decompile/c_text_internal.hpp"

namespace {

using cb::decompile::c_text::internal::wide_values;

// `statement`, in a function with two 16-byte variables, one of 14, and a pointer to 16 bytes, as it is written.
std::string one(const std::string& statement) {
    const std::string head = "void f(xunknown1 (*pa) [16],int4 n,uint8 u)\n\n{\n  xunknown1 ax [16];\n  xunknown1 ay [16];\n  xunknown1 az [14];\n  uint1 au [16];\n  uint8 v;\n  \n  ";
    const std::string got = wide_values(head + statement + "\n  return;\n}");
    const std::size_t end = got.rfind("\n  return;");
    return got.starts_with(head) ? got.substr(head.size(), end - head.size()) : got;
}

}  // namespace

CB_TEST("decompile.c_text_wide.operators_on_16_bytes_are_the_headers_functions", [] {
    CB_CHECK_EQ(one("ax = ax & ay;"), "__cb_wst(ax, 16, __cb_wand(__cb_wl(ax, 16), __cb_wl(ay, 16)));");
    CB_CHECK_EQ(one("ax = ~ax & ay | az;"), "__cb_wst(ax, 16, __cb_wor(__cb_wand(__cb_wnot(__cb_wl(ax, 16), 16), __cb_wl(ay, 16)), __cb_wl(az, 14)));");
    CB_CHECK_EQ(one("*(xunknown1 (*) [16])(u + v) =\n       (xunknown1  [16])0x0;"), "__cb_wst((void *)((u + v)), 16, __cb_wz(0x0));");
    CB_CHECK_EQ(one("axRam0000000040030490 = ax & axRam000000004005a210;"), "__cb_wst(axRam0000000040030490, 16, __cb_wand(__cb_wl(ax, 16), __cb_wl(axRam000000004005a210, 16)));");
    CB_CHECK_EQ(one("ax = ay;"), "__cb_wst(ax, 16, __cb_wl(ay, 16));");
    CB_CHECK_EQ(one("*pa = pa[1] ^ ax;"), "__cb_wst(pa, 16, __cb_wxor(__cb_wl(pa[1], 16), __cb_wl(ax, 16)));");
    CB_CHECK_EQ(one("ax = *(xunknown1 (*) [16])(u + 0x10);"), "__cb_wst(ax, 16, __cb_wl((const void *)((u + 0x10)), 16));");
});

CB_TEST("decompile.c_text_wide.parts_of_a_wide_value", [] {
    CB_CHECK_EQ(one("ax._1_10_ = SUB1510(ay << 0x28,5);"), "__cb_wst((uint1 *)&ax + 1, 10, __cb_wx(__cb_wshl(__cb_wl(ay, 16), (int)(0x28), 16), 5, 10));");
    CB_CHECK_EQ(one("ax._0_12_ = ay._0_12_;"), "__cb_wst((uint1 *)&ax + 0, 12, __cb_wx(__cb_wl(ay, 16), 0, 12));");
    CB_CHECK_EQ(one("v = (uint8)((unkuint10)ax._0_10_ >> 0x10);"), "v = (uint8)__cb_wn(__cb_wshr(__cb_wx(__cb_wl(ax, 16), 0, 10), (int)(0x10), 10), 0, 8);");
    CB_CHECK_EQ(one("ax = ZEXT816(u);"), "__cb_wst(ax, 16, __cb_wzx(u, 8));");
    CB_CHECK_EQ(one("ax = ZEXT1416(az);"), "__cb_wst(ax, 16, __cb_wl(az, 14));");
    CB_CHECK_EQ(one("ax._0_9_ = CONCAT18(au[3],u);"), "__cb_wst((uint1 *)&ax + 0, 9, __cb_wcat(__cb_wzx(au[3], 1), __cb_wzx(u, 8), 8));");
    CB_CHECK_EQ(one("ax._0_9_ = CONCAT81((int8)(CONCAT81(u,-(n == ',')) >> 8),n);"),
                "__cb_wst((uint1 *)&ax + 0, 9, __cb_wcat(__cb_wzx((int8)__cb_wn(__cb_wshr(__cb_wcat(__cb_wzx(u, 8), __cb_wzx(-(n == ','), 1), 1), (int)(8), 9), 0, 8), 8), __cb_wzx(n, 1), 1));");
    CB_CHECK_EQ(one("ax._2_10_ = CONCAT91(CONCAT81(u,n),n);"), "__cb_wst((uint1 *)&ax + 2, 10, __cb_wcat(__cb_wcat(__cb_wzx(u, 8), __cb_wzx(n, 1), 1), __cb_wzx(n, 1), 1));");
});

CB_TEST("decompile.c_text_wide.an_arrays_name_cast_to_a_number_is_its_address", [] {
    CB_CHECK_EQ(one("v = (uint8)ax ^ (uint8)CONCAT81(u,n);").find("v = (uint8)ax ^ "), 0u);
});

CB_TEST("decompile.c_text_wide.vector_instructions", [] {
    CB_CHECK_EQ(one("ax = packssdw(ay,ay);"), "__cb_wst(ax, 16, __cb_w_packssdw(__cb_wl(ay, 16), __cb_wl(ay, 16)));");
    // (the register's old value, all of which is written, is left out)
    CB_CHECK_EQ(one("ax = pshuflw(ay,ZEXT416((uint4)n),0);"), "__cb_wst(ax, 16, __cb_w_pshuflw(__cb_wzx((uint4)n, 4), (int)(0)));");
    CB_CHECK_EQ(one("ax = psrlw(ay,8);"), "__cb_wst(ax, 16, __cb_w_psrlw(__cb_wl(ay, 16), (int)(8)));");
    CB_CHECK_EQ(one("ax = divpd(ax,ay);"), "__cb_wst(ax, 16, __cb_w_divpd(__cb_wl(ax, 16), __cb_wl(ay, 16)));");
});

// A result in two registers made of a wide value, and one that is made one; an overflow seen in a product; assignments in a list with commas.
CB_TEST("decompile.c_text_wide.aes_and_numbers_with_an_exponent", [] {
    CB_CHECK_EQ(one("ax = aesenc(ax ^ *pa,pa[1]);"), "__cb_wst(ax, 16, __cb_w_aesenc(__cb_wxor(__cb_wl(ax, 16), __cb_wl(pa, 16)), __cb_wl(pa[1], 16)));");
    CB_CHECK_EQ(one("ax = aesimc(ay);"), "__cb_wst(ax, 16, __cb_w_aesimc(__cb_wl(ay, 16)));");
    CB_CHECK_EQ(one("ax = aeskeygenassist(ay,0x10);"), "__cb_wst(ax, 16, __cb_w_aeskeygenassist(__cb_wl(ay, 16), (int)(0x10)));");
    CB_CHECK(one("ax._0_8_ = f(3.95252516672997e-323,ax);").find("3.95252516672997e-323") != std::string::npos);
});

CB_TEST("decompile.c_text_wide.two_words_products_and_lists", [] {
    CB_CHECK_EQ(one("return (two_words)(ax << 0x40);"), "return __cb_wtwo(__cb_wshl(__cb_wl(ax, 16), (int)(0x40), 16));");
    CB_CHECK_EQ(one("return (two_words)ZEXT816(1);"), "return __cb_wtwo(__cb_wzx(1, 8));");
    CB_CHECK_EQ(one("ax = sub_0874B0(u,1,8);"), "__cb_wst(ax, 16, __cb_wpair(sub_0874B0(u,1,8)));");
    CB_CHECK_EQ(one("if (SEXT816(u) != SEXT816(n) * SEXT816(10)) {\n    v = 1;\n  }"),
                "if ((!__cb_weq(__cb_wsx(u, 8), __cb_wmul(__cb_wsx(n, 8), __cb_wsx(10, 8))))) {\n    v = 1;\n  }");
    CB_CHECK_EQ(one("ax = ax * ay + az;"), "__cb_wst(ax, 16, __cb_wadd(__cb_wmul(__cb_wl(ax, 16), __cb_wl(ay, 16)), __cb_wl(az, 14)));");
    CB_CHECK_EQ(one("ax[0xb] = -(n < SUB161((xunknown1  [16])0x0,0xb));"), "ax[0xb] = -(n < (uint1)__cb_wn(__cb_wz(0x0), 11, 1));");
    CB_CHECK_EQ(one("if ((ax = ay, n != 5)) {\n    v = 1;\n  }"), "if ((__cb_wst(ax, 16, __cb_wl(ay, 16)), n != 5)) {\n    v = 1;\n  }");
    CB_CHECK_EQ(one("if ((v = 1, ax = ay, v < n)) {\n    v = 1;\n  }"), "if ((v = 1, __cb_wst(ax, 16, __cb_wl(ay, 16)), v < n)) {\n    v = 1;\n  }");
});

CB_TEST("decompile.c_text_wide.what_is_no_wide_value_or_not_known_stays", [] {
    for (const char* same : {"v = u + 1;", "v = ax._0_8_;", "ax = ZEXT816(2) * ay;", "au[3] = 1;", "ax._0_4_ = n;", "ax = unheard_of(ay);", "g(ax,\"a;b(\",1);", "v = CONCAT44(n,n);"}) CB_CHECK_EQ(one(same), same);
});

CB_TEST("decompile.c_text_wide.a_condition_and_a_variable_of_ten_bytes", [] {
    const std::string got = wide_values("int4 f(uint8 u)\n\n{\n  unkbyte10 Var5;\n  xunknown1 ax [16];\n  \n  Var5 = ax._0_10_;\n  if (Var5 == ax._0_10_) {\n    ax._0_10_ = Var5;\n  }\n  return 1;\n}");
    CB_CHECK_EQ(got,
                "int4 f(uint8 u)\n\n{\n  xunknown1 Var5 [10];\n  xunknown1 ax [16];\n  \n  __cb_wst(Var5, 10, __cb_wx(__cb_wl(ax, 16), 0, 10));\n"
                "  if ((__cb_weq(__cb_wl(Var5, 10), __cb_wx(__cb_wl(ax, 16), 0, 10)))) {\n    __cb_wst((uint1 *)&ax + 0, 10, __cb_wl(Var5, 10));\n  }\n  return 1;\n}");
});

// (a field read from a vector register is an array of bytes in C: read and written whole, or the address arithmetic starts from)
CB_TEST("decompile.c_text_wide.a_structures_field_of_16_bytes", [] {
    const auto fields = [](const std::string& statement) {
        const std::string head = "void f(s_a *param_1,s_b *param_2)\n\n{\n  xunknown1 ax [16];\n  uint8 v;\n  \n  ";
        const std::string got = wide_values(head + statement + "\n}", {{"s_a.f_0", 16}, {"s_a.f_10", 16}});
        return got.starts_with(head) ? got.substr(head.size(), got.size() - head.size() - 2) : got;
    };
    CB_CHECK_EQ(fields("param_1->f_10 = ax;"), "__cb_wst(param_1->f_10, 16, __cb_wl(ax, 16));");
    CB_CHECK_EQ(fields("ax = param_1->f_0 | param_1->f_10;"), "__cb_wst(ax, 16, __cb_wor(__cb_wl(param_1->f_0, 16), __cb_wl(param_1->f_10, 16)));");
    CB_CHECK_EQ(fields("ax = *&param_1->f_10 | *&param_1->f_0;"), "__cb_wst(ax, 16, __cb_wor(__cb_wl(param_1->f_10, 16), __cb_wl(param_1->f_0, 16)));");
    CB_CHECK_EQ(fields("v = *(uint8 *)(param_1->f_0 + v);"), "v = *(uint8 *)(param_1->f_0 + v);");
    CB_CHECK_EQ(fields("v = (uint8)param_1->f_0[v];"), "v = (uint8)param_1->f_0[v];");
    CB_CHECK_EQ(fields("((s_a *)(param_2->f_0 + v))->f_0 = ax;"), "__cb_wst(((s_a *)(param_2->f_0 + v))->f_0, 16, __cb_wl(ax, 16));");
    CB_CHECK_EQ(fields("param_2->f_10 = v;"), "param_2->f_10 = v;");
});

CB_TEST("decompile.c_text_wide.what_is_left_of_products_and_quotients", [] {
    const std::string head = "void f(int8 n,uint8 u)\n\n{\n  xunknown1 ax [16];\n  uint8 v;\n  \n  ", tail = "\n}";
    const auto left = [&](const std::string& statement) { const std::string got = wide_values(head + statement + tail, {}, true); return got.substr(head.size(), got.size() - head.size() - tail.size()); };
    CB_CHECK_EQ(left("v = SUB168(ax * ZEXT816(3) + ax,8);"), "v = (uint8)__cb_wn(__cb_wadd(__cb_wmul(__cb_wl(ax, 16), __cb_wzx(3, 8)), __cb_wl(ax, 16)), 8, 8);");
    CB_CHECK_EQ(left("v = SUB168(ax / SEXT816(n),0);"), "v = (uint8)__cb_wn(__cb_wdiv(__cb_wl(ax, 16), __cb_wsx(n, 8), 1, 0), 0, 8);");
    CB_CHECK_EQ(left("v = SUB168(ax % ZEXT816(u),0);"), "v = (uint8)__cb_wn(__cb_wdiv(__cb_wl(ax, 16), __cb_wzx(u, 8), 0, 1), 0, 8);");
});
