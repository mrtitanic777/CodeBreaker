// Tests of structs16: the structure behind a table of handles, once for the module, its fields by offset; one that disagrees is none.
#include "decompile/structs16.hpp"

#include <nlohmann/json.hpp>

#include "core/testing.hpp"

namespace {

using namespace cb;
namespace s16 = cb::decompile::structs16;

const Json kS16I16 = {{"kind", "i16"}};
const Json kS16Far = {{"kind", "ptr"}, {"space", "far"}, {"to", kS16I16}};
const Json kS16Byte = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "u8"}}}};

Json s16t_local(const char* n, const Json& t) { return {{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; }
Json s16t_assign(Json t, Json v) { return {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; }
Json s16t_table(Json i) {
    return {{"node", "Index"}, {"type", kS16I16}, {"arr", {{"node", "Name"}, {"sym", {{"kind", "global"}, {"name", "g_0010"}}}}}, {"index", std::move(i)}};
}
Json s16t_lock(Json h) {
    return {{"node", "Cast"}, {"type", kS16Far},
            {"x", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "KERNEL_18"}}}}}, {"args", Json::array({std::move(h)})}}}};
}
// *(T __far *)((BYTE __far *)p + k)
Json s16t_field(const char* p, long long k, const Json& t) {
    return {{"node", "Unary"}, {"type", t}, {"op", "*"},
            {"x", {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", t}}},
                   {"x", {{"node", "Binary"}, {"type", kS16Byte}, {"op", "+"}, {"left", {{"node", "Cast"}, {"type", kS16Byte}, {"x", s16t_local(p, kS16Far)}}},
                          {"right", {{"node", "Lit"}, {"type", kS16I16}, {"value", k}}}}}}}};
}

CB_TEST("decompile.structs16.one_structure_behind_a_table_of_handles", [] {
    const s16::ImportNames imports = {{"KERNEL_18", "GlobalLock"}};
    const Json u16 = {{"kind", "u16"}};
    // f: h = g_0010[i]; p = GlobalLock(h); return p's word at 5;  g: h = ...; g_0010[i] = h; q = GlobalLock(h); q's int at 0 = 1
    Json f = {{"node", "MethodDecl"},
              {"body", Json::array({s16t_assign(s16t_local("h", kS16I16), s16t_table(s16t_local("i", kS16I16))),
                                   s16t_assign(s16t_local("p", kS16Far), s16t_lock(s16t_local("h", kS16I16))),
                                   {{"node", "Return"}, {"expr", s16t_field("p", 5, u16)}}})}};
    Json g = {{"node", "MethodDecl"},
              {"body", Json::array({s16t_assign(s16t_local("h", kS16I16), {{"node", "Lit"}, {"type", kS16I16}, {"value", 7}}),
                                   s16t_assign(s16t_table(s16t_local("i", kS16I16)), s16t_local("h", kS16I16)),
                                   s16t_assign(s16t_local("q", kS16Far), s16t_lock(s16t_local("h", kS16I16))),
                                   s16t_assign({{"node", "Unary"}, {"type", kS16I16}, {"op", "*"}, {"x", s16t_local("q", kS16Far)}}, {{"node", "Lit"}, {"type", kS16I16}, {"value", 1}})})}};
    s16::Uses uses;
    s16::collect(f, imports, uses);
    s16::collect(g, imports, uses);
    const s16::Structs s = s16::decide(uses);
    CB_CHECK_EQ(s.size(), std::size_t{1});
    CB_CHECK_EQ(s.at("g_0010").name, std::string("s_0010"));
    CB_CHECK_EQ(s16::declaration(s.at("g_0010")), std::string("typedef _Packed struct s_0010 { int2 f_0; uint1 _pad_2[3]; uint2 f_5; } s_0010;"));
    CB_CHECK_EQ(s16::name(f, imports, s), 1);
    CB_CHECK_EQ(f["body"][2]["expr"].value("node", ""), std::string("Select"));
    CB_CHECK_EQ(f["body"][2]["expr"]["sym"].value("name", ""), std::string("f_5"));
    CB_CHECK_EQ(s16::name(g, imports, s), 1);
    CB_CHECK_EQ(g["body"][3]["expr"]["target"]["sym"].value("name", ""), std::string("f_0"));
    // a pointer added to (not a field) keeps its type, and with it the table has no structure from it
    Json h = {{"node", "MethodDecl"},
              {"body", Json::array({s16t_assign(s16t_local("h", kS16I16), s16t_table(s16t_local("i", kS16I16))),
                                   s16t_assign(s16t_local("p", kS16Far), s16t_lock(s16t_local("h", kS16I16))),
                                   {{"node", "Return"}, {"expr", {{"node", "Binary"}, {"type", kS16Far}, {"op", "+"}, {"left", s16t_local("p", kS16Far)}, {"right", {{"node", "Lit"}, {"type", kS16I16}, {"value", 1}}}}}}})}};
    CB_CHECK_EQ(s16::name(h, imports, s), 0);
});

CB_TEST("decompile.structs16.arrays_field_addresses_and_the_decompiler_s_own_structure", [] {
    const s16::ImportNames imports = {{"KERNEL_18", "GlobalLock"}};
    const Json u8 = {{"kind", "u8"}}, u16 = {{"kind", "u16"}};
    const auto lit = [](long long v) { return Json{{"node", "Lit"}, {"type", kS16I16}, {"value", v}}; };
    const auto lock_from_table = [&](const char* p) {
        return Json::array({s16t_assign(s16t_local("h", kS16I16), s16t_table(s16t_local("i", kS16I16))), s16t_assign(s16t_local(p, kS16Far), s16t_lock(s16t_local("h", kS16I16)))});
    };
    const auto byte_sum = [&](const char* p, Json rest) {
        return Json{{"node", "Binary"}, {"type", kS16Byte}, {"op", "+"}, {"left", {{"node", "Cast"}, {"type", kS16Byte}, {"x", s16t_local(p, kS16Far)}}}, {"right", std::move(rest)}};
    };
    // f: a byte of the array at 0x20 (p + j + 0x20), the word at 0x40's address kept (q = (WORD __far *)(p + 0x40)), FP_SEG(p) read;
    // the word at 0x40 read
    Json f = {{"node", "MethodDecl"}, {"body", lock_from_table("p")}};
    const Json elem = {{"node", "Unary"}, {"type", u8}, {"op", "*"},
                       {"x", byte_sum("p", {{"node", "Binary"}, {"type", kS16I16}, {"op", "+"}, {"left", s16t_local("j", kS16I16)}, {"right", lit(0x20)}})}};
    const Json far_u16 = {{"kind", "ptr"}, {"space", "far"}, {"to", u16}};
    f["body"].push_back(s16t_assign(s16t_local("b", u8), elem));
    f["body"].push_back(s16t_assign(s16t_local("q", far_u16), {{"node", "Cast"}, {"type", far_u16}, {"x", byte_sum("p", lit(0x40))}}));
    f["body"].push_back(s16t_assign(s16t_local("s", u16),
                                    {{"node", "Cast"}, {"type", u16},
                                     {"x", {{"node", "Binary"}, {"type", {{"kind", "u32"}}}, {"op", ">>"}, {"left", {{"node", "Cast"}, {"type", {{"kind", "u32"}}}, {"x", s16t_local("p", kS16Far)}}}, {"right", lit(16)}}}}));
    f["body"].push_back({{"node", "Return"}, {"expr", s16t_field("p", 0x40, u16)}});
    // g: the decompiler's own structure R { f_2 at 2 } for its pointer r, read as *MK_FP(r._2_2_, &((R *)r)->f_2); r's words stored
    // into themselves
    const Json rec = {{"kind", "record"}, {"name", "s_g_r"}, {"size", 4}, {"fields", Json::array({{{"name", "f_2"}, {"offset", 2}, {"type", u16}}})}};
    const Json rec_far = {{"kind", "ptr"}, {"space", "far"}, {"to", rec}};
    const Json x2 = {{"kind", "class"}, {"name", "xunknown2"}};
    const Json half = {{"node", "Select"}, {"type", x2}, {"obj", s16t_local("r", x2)}, {"sym", {{"kind", "field"}, {"name", "_2_2_"}}}};
    const Json near_u16 = {{"kind", "ptr"}, {"space", "near"}, {"to", u16}, {"seg", "ds"}};
    const Json mk = {{"node", "Call"}, {"type", near_u16}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}}}}},
                     {"args", Json::array({half, {{"node", "Unary"}, {"type", near_u16}, {"op", "&"},
                                                  {"x", {{"node", "Select"}, {"type", near_u16}, {"obj", {{"node", "Unary"}, {"op", "*"}, {"x", {{"node", "Cast"}, {"type", rec_far}, {"x", s16t_local("r", rec_far)}}}}},
                                                         {"sym", {{"kind", "field"}, {"name", "f_2"}}}}}}})}};
    Json g = {{"node", "MethodDecl"}, {"body", Json::array({s16t_assign(s16t_local("h", kS16I16), s16t_table(s16t_local("i", kS16I16))),
                                                            s16t_assign(s16t_local("r", rec_far), {{"node", "Cast"}, {"type", rec_far}, {"x", s16t_lock(s16t_local("h", kS16I16))["x"]}}),
                                                            // (r's segment as farptr16 writes it: FP_SEG(r))
                                                            s16t_assign(half, {{"node", "Cast"}, {"type", x2}, {"x", {{"node", "Call"}, {"type", u16}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "FP_SEG"}}}}},
                                                                                                                      {"args", Json::array({s16t_local("r", rec_far)})}}}}),
                                                            s16t_assign({{"node", "Unary"}, {"op", "*"}, {"x", mk}}, lit(1)),   // (a store: its * untyped)
                                                            {{"node", "Return"}, {"expr", {{"node", "Unary"}, {"type", u16}, {"op", "*"}, {"x", mk}}}}})}};
    // k reads a byte where g reads a word (offset 2): its pointer is left out, the structure stands
    Json k = {{"node", "MethodDecl"}, {"body", lock_from_table("t")}};
    k["body"].push_back({{"node", "Return"}, {"expr", s16t_field("t", 2, u8)}});
    s16::Uses uses;
    s16::collect(f, imports, uses);
    s16::collect(g, imports, uses);
    s16::collect(k, imports, uses);
    const s16::Structs s = s16::decide(uses);
    CB_CHECK_EQ(s.size(), std::size_t{1});
    CB_CHECK_EQ(s16::declaration(s.at("g_0010")), std::string("typedef _Packed struct s_0010 { uint1 _pad_0[2]; uint2 f_2; uint1 _pad_4[28]; uint1 f_20[0x20]; uint2 f_40; } s_0010;"));
    CB_CHECK_EQ(s16::name(k, imports, s), 0);
    CB_CHECK_EQ(k["body"][1]["expr"]["target"]["type"].value("space", ""), std::string("far"));   // (its own type kept)
    CB_CHECK(!k["body"][1]["expr"]["target"]["type"]["to"].contains("name"));
    CB_CHECK_EQ(s16::name(f, imports, s), 3);
    CB_CHECK_EQ(f["body"][2]["expr"]["value"].value("node", ""), std::string("Index"));   // p->f_20[j]
    CB_CHECK_EQ(f["body"][2]["expr"]["value"]["arr"]["sym"].value("name", ""), std::string("f_20"));
    CB_CHECK_EQ(f["body"][3]["expr"]["value"].value("op", ""), std::string("&"));         // &p->f_40
    CB_CHECK_EQ(f["body"][5]["expr"]["sym"].value("name", ""), std::string("f_40"));
    CB_CHECK_EQ(s16::name(g, imports, s), 2);
    CB_CHECK_EQ(g["body"].size(), std::size_t{4});   // (r's segment stored into itself: nothing)
    CB_CHECK_EQ(g["body"][2]["expr"]["target"]["sym"].value("name", ""), std::string("f_2"));
    CB_CHECK_EQ(g["body"][3]["expr"]["sym"].value("name", ""), std::string("f_2"));
    CB_CHECK_EQ(g["body"][1]["expr"]["target"]["type"]["to"].value("name", ""), std::string("s_0010"));
});

}  // namespace

namespace {

CB_TEST("decompile.structs16.a_wider_store_at_a_field_is_through_its_address", [] {
    const s16::ImportNames imports = {{"KERNEL_18", "GlobalLock"}};
    const Json u8 = {{"kind", "u8"}}, u16 = {{"kind", "u16"}}, u32 = {{"kind", "u32"}};
    const auto fn = [&](const char* p, Json last) {
        return Json{{"node", "MethodDecl"},
                    {"body", Json::array({s16t_assign(s16t_local("h", kS16I16), s16t_table(s16t_local("i", kS16I16))),
                                          s16t_assign(s16t_local(p, kS16Far), s16t_lock(s16t_local("h", kS16I16))), std::move(last)})}};
    };
    const Json one = {{"node", "Lit"}, {"type", kS16I16}, {"value", 0}};
    // f reads the byte at 3 and the word at 5; g stores a word at 3 (the byte and the one after it, free); k stores four bytes at 3,
    // over the word at 5: left out
    Json f = fn("p", {{"node", "Return"}, {"expr", s16t_field("p", 3, u8)}});
    f["body"].push_back({{"node", "Return"}, {"expr", s16t_field("p", 5, u16)}});
    Json g = fn("q", s16t_assign(s16t_field("q", 3, u16), one));
    Json k = fn("r", s16t_assign(s16t_field("r", 3, u32), one));
    s16::Uses uses;
    s16::collect(f, imports, uses);
    s16::collect(g, imports, uses);
    s16::collect(k, imports, uses);
    const s16::Structs s = s16::decide(uses);
    CB_CHECK_EQ(s16::declaration(s.at("g_0010")), std::string("typedef _Packed struct s_0010 { uint1 _pad_0[3]; uint1 f_3; uint1 _pad_4[1]; uint2 f_5; } s_0010;"));
    CB_CHECK_EQ(s16::name(g, imports, s), 1);
    const Json& t = g["body"][2]["expr"]["target"];   // *(uint2 __far *)&q->f_3
    CB_CHECK_EQ(t.value("op", ""), std::string("*"));
    CB_CHECK_EQ(t["x"].value("node", ""), std::string("Cast"));
    CB_CHECK_EQ(t["x"]["x"].value("op", ""), std::string("&"));
    CB_CHECK_EQ(t["x"]["x"]["x"]["sym"].value("name", ""), std::string("f_3"));
    CB_CHECK_EQ(s16::name(k, imports, s), 0);
});

}  // namespace

namespace {

CB_TEST("decompile.structs16.a_field_passed_to_windows_as_one_handle_type_is_named_so", [] {
    const s16::ImportNames imports = {{"KERNEL_18", "GlobalLock"}};
    const Json u16 = {{"kind", "u16"}};
    const auto call = [](const char* callee, Json arg) {
        return Json{{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", callee}}}}}, {"args", Json::array({std::move(arg)})}}}};
    };
    // _lclose(*p) (HFILE): f_0 is hf; GlobalFree(p's word at 5) (HGLOBAL) and GlobalUnlock of it too: hMem; the word at 7 passed as
    // HFILE and as HGLOBAL: no name
    Json f = {{"node", "MethodDecl"},
              {"body", Json::array({s16t_assign(s16t_local("h", kS16I16), s16t_table(s16t_local("i", kS16I16))),
                                   s16t_assign(s16t_local("p", kS16Far), s16t_lock(s16t_local("h", kS16I16))),
                                   call("KERNEL_81", {{"node", "Unary"}, {"type", kS16I16}, {"op", "*"}, {"x", s16t_local("p", kS16Far)}}),
                                   call("KERNEL_17", s16t_field("p", 5, u16)), call("KERNEL_19", s16t_field("p", 5, u16)),
                                   call("KERNEL_81", s16t_field("p", 7, u16)), call("KERNEL_17", s16t_field("p", 7, u16))})}};
    const s16::ParamTypes params = {{"KERNEL_81", {"HFILE"}}, {"KERNEL_17", {"HGLOBAL"}}, {"KERNEL_19", {"HGLOBAL"}}};
    s16::Uses uses;
    s16::collect(f, imports, uses, &params);
    const s16::Structs s = s16::decide(uses);
    CB_CHECK_EQ(s16::declaration(s.at("g_0010")), std::string("typedef _Packed struct s_0010 { int2 hf; uint1 _pad_2[3]; uint2 hMem; uint2 f_7; } s_0010;"));
    CB_CHECK(s16::name(f, imports, s) >= 3);
    CB_CHECK_EQ(f["body"][2]["expr"]["args"][0]["sym"].value("name", ""), std::string("hf"));
});

}  // namespace
