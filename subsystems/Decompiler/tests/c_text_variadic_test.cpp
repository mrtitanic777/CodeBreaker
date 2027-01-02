// Tests of c_text_variadic.cpp: a System V function that takes any number of arguments, its stored registers made a `va_start`.
#include <string>

#include "core/testing.hpp"
#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"

namespace {

using cb::decompile::c_text::internal::variadic_body;

const std::string kHead = "void say(int8 param_1,int8 param_2,...)\n\n{\n  char in_AL;\n  xunknown8 in_RCX;\n  xunknown8 in_RDX;\n  xunknown8 in_XMM0_Qa;\n"
                          "  xunknown1 xStack0000000000000008;\n  xunknown1 axStack_f8 [16];\n  xunknown8 xStack_e8;\n  xunknown8 xStack_e0;\n  xunknown8 xStack_c8;\n"
                          "  int8 xStack_28;\n  xunknown1 *pxStack_20;\n  xunknown1 *pxStack_18;\n  \n";
const std::string kStores = "  if (in_AL != '\\0') {\n    xStack_c8 = in_XMM0_Qa;\n  }\n  pxStack_18 = axStack_f8;\n  pxStack_20 = &xStack0000000000000008;\n"
                            "  xStack_28 = 0x3000000010;\n  xStack_e8 = in_RDX;\n  xStack_e0 = in_RCX;\n";

}  // namespace

CB_TEST("decompile.c_text_variadic.the_stored_registers_are_a_va_start", [] {
    CB_CHECK_EQ(variadic_body(kHead + kStores + "  vsay(param_1,param_2,&xStack_28);\n  return;\n}\n"),
                "void say(int8 param_1,int8 param_2, SYSV_REST_2)\n\n{\n  sysv_va_list va_args;\n  \n  sysv_va_start(va_args,2);\n  vsay(param_1,param_2,&va_args);\n  return;\n}\n");
});

CB_TEST("decompile.c_text_variadic.one_that_reads_its_registers_itself_has_each_as_va_start_stored_it", [] {
    const std::string got = variadic_body(kHead + kStores + "  vsay(param_1,in_RDX,pxStack_20);\n  return;\n}\n");
    CB_CHECK(got.find("  sysv_va_start(va_args,2);\n  in_AL = 1;\n") != std::string::npos);
    CB_CHECK(got.find("in_RDX = *(xunknown8 *)((uint1 *)va_args->reg_save_area + 16);") != std::string::npos);
    CB_CHECK(got.find("in_XMM0_Qa = *(xunknown8 *)((uint1 *)va_args->reg_save_area + 48);") != std::string::npos);
    CB_CHECK(got.find("pxStack_20 = ((uint1 *)va_args->overflow_arg_area);") != std::string::npos);
    CB_CHECK(got.find("xStack0000000000000008") == std::string::npos);
});

CB_TEST("decompile.c_text_variadic.another_function_is_left_as_it_is", [] {
    const std::string plain = "void f(int8 param_1)\n\n{\n  xunknown8 in_RDX;\n  \n  g(in_RDX);\n}\n";
    CB_CHECK_EQ(variadic_body(plain), plain);
});

// (Windows' convention: the unnamed ones are in memory one after another)
CB_TEST("decompile.c_text_variadic.windows_convention_is_cs_own_va_start", [] {
    using cb::decompile::c_text::internal::windows_variadic_body;
    const std::string head = "int8 say(int8 param_1,int8 param_2,int8 param_3,...)\n\n{\n  int8 iVar1;\n  xunknown8 in_R9;\n  int8 xStackX_20;\n  \n";
    CB_CHECK_EQ(windows_variadic_body(head + "  xStackX_20 = in_R9;\n  iVar1 = vsay(param_1,param_2,param_3,0,&xStackX_20);\n  return iVar1;\n}\n", 3),
                "int8 say(int8 param_1,int8 param_2,int8 param_3,...)\n\n{\n  int8 iVar1;\n  char *va_args;\n  \n  win64_va_start(va_args,param_3);\n"
                "  iVar1 = vsay(param_1,param_2,param_3,0,((int8 *)va_args));\n  return iVar1;\n}\n");
    const std::string none = "void f(int8 param_1)\n\n{\n  return;\n}\n";
    CB_CHECK_EQ(windows_variadic_body(none, 1), none);
});
