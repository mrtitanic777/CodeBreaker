// Tests of globals16: a data-segment global read and written as one type is named; one read as two types, or past the segment, is not.
#include "decompile/globals16.hpp"

#include <nlohmann/json.hpp>

#include "core/json.hpp"
#include "core/testing.hpp"

namespace {

using namespace cb;
namespace g16 = cb::decompile::globals16;

// `*(T *)0x<off>` as the decompiler's L2 has it: a Unary * of a Cast to a near pointer through DS of a number
Json g16_place(std::int64_t off, const Json& to) {
    const Json ptr = {{"kind", "ptr"}, {"space", "near"}, {"to", to}, {"seg", "ds"}};
    return {{"node", "Unary"}, {"type", to}, {"op", "*"}, {"x", {{"node", "Cast"}, {"type", ptr}, {"x", {{"node", "Lit"}, {"type", ptr}, {"value", off}}}}}};
}

CB_TEST("decompile.globals16.named_where_every_use_agrees", [] {
    const Json i16 = {{"kind", "i16"}}, u16 = {{"kind", "u16"}};
    Json f1 = {{"node", "MethodDecl"},
               {"body", Json::array({{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", g16_place(0x30, i16)}, {"value", g16_place(0x50, i16)}}}}})}};
    Json f2 = {{"node", "MethodDecl"}, {"body", Json::array({{{"node", "Return"}, {"expr", g16_place(0x50, u16)}}, {{"node", "Return"}, {"expr", g16_place(0x30, i16)}}})}};
    Json f3 = {{"node", "MethodDecl"}, {"body", Json::array({{{"node", "Return"}, {"expr", g16_place(0x900, i16)}}})}};
    g16::Uses uses;
    for (const Json* f : {&f1, &f2, &f3}) g16::collect(*f, uses);
    const g16::Table t = g16::decide(uses, 0x284);
    CB_CHECK_EQ(t.size(), std::size_t{2});   // 0x900 is past the segment
    CB_CHECK_EQ(t.at(0x30).name, std::string("g_0030"));
    CB_CHECK_EQ(g16::name(f1, t), 2);
    CB_CHECK_EQ(g16::name(f2, t), 2);
    const Json& target = f1["body"][0]["expr"]["target"];
    CB_CHECK_EQ(target.value("node", ""), std::string("Name"));
    CB_CHECK_EQ(target["sym"].value("name", ""), std::string("g_0030"));
    // 0x50, a word read as int here and as WORD there: the global of the first type, read by a cast as the other
    CB_CHECK_EQ(f1["body"][0]["expr"]["value"]["sym"].value("name", ""), std::string("g_0050"));
    CB_CHECK_EQ(f2["body"][0]["expr"].value("node", ""), std::string("Cast"));
    CB_CHECK_EQ(f2["body"][0]["expr"]["type"].value("kind", ""), std::string("u16"));
    CB_CHECK_EQ(f2["body"][0]["expr"]["x"]["sym"].value("name", ""), std::string("g_0050"));
    // its address, or a word of another type stored where it is an lvalue of that type, keeps the place
    const Json ptr = {{"kind", "ptr"}, {"space", "near"}, {"to", u16}, {"seg", "ds"}};
    Json f4 = {{"node", "MethodDecl"}, {"body", Json::array({{{"node", "Return"}, {"expr", {{"node", "Unary"}, {"type", ptr}, {"op", "&"}, {"x", g16_place(0x50, u16)}}}}})}};
    CB_CHECK_EQ(g16::name(f4, t), 0);
    CB_CHECK_EQ(f4["body"][0]["expr"]["x"].value("node", ""), std::string("Unary"));
});

// A place in another segment of the module, `*(int2 near <segment 3> *)0x30`, is no global of the data segment (GDI and NETDI were not written at all for one).
CB_TEST("decompile.globals16.a_place_in_another_segment_is_none", [] {
    const Json i16 = {{"kind", "i16"}};
    Json there = g16_place(0x30, i16);
    const Json segment = {{"module_segment", 3}};
    there["x"]["type"]["seg"] = segment;
    there["x"]["x"]["type"]["seg"] = segment;
    Json f = {{"node", "MethodDecl"}, {"body", Json::array({{{"node", "Return"}, {"expr", there}}})}};
    g16::Uses uses;
    g16::collect(f, uses);
    const g16::Table t = g16::decide(uses, 0x284);
    CB_CHECK(t.empty());
    CB_CHECK_EQ(g16::name(f, t), 0);
});

CB_TEST("decompile.globals16.bytes_stored_or_read_unsigned", [] {
    const Json i16 = {{"kind", "i16"}}, u16 = {{"kind", "u16"}}, x2 = {{"kind", "class"}, {"name", "xunknown2"}};
    const Json zero = {{"node", "Lit"}, {"type", x2}, {"value", 0}};
    // 0x30: int2, and stored as bytes (= 0); 0x40: uint2, and read as bytes; 0x44: int2, and read as bytes (read by a cast to them)
    Json f = {{"node", "MethodDecl"},
              {"body", Json::array({{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", g16_place(0x30, x2)}, {"value", zero}}}},
                                   {{"node", "Return"}, {"expr", g16_place(0x30, i16)}},
                                   {{"node", "Return"}, {"expr", g16_place(0x40, u16)}},
                                   {{"node", "Return"}, {"expr", g16_place(0x40, x2)}},
                                   {{"node", "Return"}, {"expr", g16_place(0x44, i16)}},
                                   {{"node", "Return"}, {"expr", g16_place(0x44, x2)}}})}};
    g16::Uses uses;
    g16::collect(f, uses);
    const g16::Table t = g16::decide(uses, 0x100);
    CB_CHECK_EQ(t.size(), std::size_t{3});
    CB_CHECK_EQ(g16::name(f, t), 6);
    CB_CHECK_EQ(f["body"][5]["expr"].value("node", ""), std::string("Cast"));
    CB_CHECK_EQ(g16::c_type(json::parse(t.at(0x40).type)), std::string("uint2"));
});

CB_TEST("decompile.globals16.a_long_and_its_low_word", [] {
    const Json i16 = {{"kind", "i16"}}, u32 = {{"kind", "u32"}};
    // 0x44: read as a DWORD and as its low word (int); 0x48: the same, but its low word is also stored alone
    Json f = {{"node", "MethodDecl"},
              {"body", Json::array({{{"node", "Return"}, {"expr", g16_place(0x44, u32)}},
                                   {{"node", "Return"}, {"expr", g16_place(0x44, i16)}},
                                   {{"node", "Return"}, {"expr", g16_place(0x48, u32)}},
                                   {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", g16_place(0x48, i16)}, {"value", g16_place(0x48, i16)}}}}})}};
    g16::Uses uses;
    g16::collect(f, uses);
    const g16::Table t = g16::decide(uses, 0x100);
    CB_CHECK_EQ(g16::c_type(json::parse(t.at(0x44).type)), std::string("uint4"));
    CB_CHECK_EQ(g16::name(f, t), 4);   // 0x44 twice, 0x48 as the long and its word read; the word stored alone keeps the place
    CB_CHECK_EQ(f["body"][1]["expr"].value("node", ""), std::string("Cast"));
    CB_CHECK_EQ(f["body"][1]["expr"]["x"]["sym"].value("name", ""), std::string("g_0044"));
    CB_CHECK_EQ(f["body"][3]["expr"]["target"].value("node", ""), std::string("Unary"));
    CB_CHECK_EQ(f["body"][3]["expr"]["value"].value("node", ""), std::string("Cast"));
    // as bytes alone (xunknown4, xunknown2: the decompiler's): the long's bytes, its word read by a cast, stored alone a place
    const Json x2 = {{"kind", "class"}, {"name", "xunknown2"}}, x4 = {{"kind", "class"}, {"name", "xunknown4"}};
    Json b = {{"node", "MethodDecl"},
              {"body", Json::array({{{"node", "Return"}, {"expr", g16_place(0x50, x4)}},
                                   {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", g16_place(0x50, x2)}, {"value", g16_place(0x50, x2)}}}}})}};
    g16::Uses bu;
    g16::collect(b, bu);
    const g16::Table bt = g16::decide(bu, 0x100);
    CB_CHECK_EQ(g16::name(b, bt), 2);
    CB_CHECK_EQ(b["body"][1]["expr"]["target"].value("node", ""), std::string("Unary"));
    CB_CHECK_EQ(b["body"][1]["expr"]["value"].value("node", ""), std::string("Cast"));
});

CB_TEST("decompile.globals16.a_table_indexed_and_one_indexed_from_a_bias", [] {
    const Json i16 = {{"kind", "i16"}};
    const Json ptr = {{"kind", "ptr"}, {"space", "near"}, {"to", i16}, {"seg", "ds"}};
    const auto name = [&](const char* n) { return Json{{"node", "Name"}, {"type", i16}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto place = [&](Json e, long long base) {
        Json scaled = {{"node", "Binary"}, {"type", i16}, {"op", "*"}, {"left", std::move(e)}, {"right", {{"node", "Lit"}, {"type", i16}, {"value", 2}}}};
        return Json{{"node", "Unary"}, {"type", i16}, {"op", "*"},
                    {"x", {{"node", "Cast"}, {"type", ptr}, {"x", {{"node", "Binary"}, {"type", i16}, {"op", "+"}, {"left", std::move(scaled)}, {"right", {{"node", "Lit"}, {"type", i16}, {"value", base}}}}}}}};
    };
    // *(int *)(i * 2 + 0x10) and *(int *)(hf * 2 + -0x7f0): g_0010[i], g_0010[hf - 0x400]
    Json f = {{"node", "MethodDecl"}, {"body", Json::array({{{"node", "Return"}, {"expr", place(name("i"), 0x10)}}, {{"node", "Return"}, {"expr", place(name("hf"), -0x7f0)}}})}};
    g16::TableUses uses;
    g16::collect_tables(f, uses);
    const g16::Arrays a = g16::decide_tables(uses, 0x284, {});
    CB_CHECK_EQ(a.size(), std::size_t{1});
    CB_CHECK_EQ(a.at(0x10).name, std::string("g_0010"));
    CB_CHECK_EQ(g16::name_tables(f, a, 0x284), 2);
    CB_CHECK_EQ(f["body"][0]["expr"].value("node", ""), std::string("Index"));
    const Json& biased = f["body"][1]["expr"]["index"];
    CB_CHECK_EQ(biased.value("op", ""), std::string("-"));
    CB_CHECK_EQ(biased["right"].value("value", 0), 0x400);
});

}  // namespace

namespace {

CB_TEST("decompile.globals16.a_far_address_of_the_data_segment_is_its_global", [] {
    namespace g = cb::decompile::globals16;
    const cb::Json i16 = {{"kind", "i16"}}, far_void = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "void"}}}};
    const auto ds = cb::Json{{"node", "Name"}, {"type", i16}, {"sym", {{"kind", "local"}, {"name", "unaff_DS"}}}};
    const auto mk = [&](long long k) {
        return cb::Json{{"node", "Call"}, {"type", far_void}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}}}}},
                        {"args", cb::Json::array({ds, {{"node", "Lit"}, {"type", i16}, {"value", k}}})}};
    };
    const auto call = [&](long long k) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "KERNEL_88"}}}}}, {"args", cb::Json::array({mk(k)})}}}};
    };
    // the global at 0x280 (stays), the bytes at 0x1e0, and 0x900 past the segment's end (stays)
    cb::Json f = {{"node", "MethodDecl"}, {"body", cb::Json::array({call(0x280), call(0x1e0), call(0x900)})}};
    const g::Table globals = {{0x280, {"g_0280", R"({"kind":"u16"})"}}};
    std::set<std::int64_t> bytes;
    const std::set<std::string> prototyped = {"KERNEL_88"};
    CB_CHECK_EQ(g::name_addresses(f, globals, g::Arrays(), 0x284, prototyped, bytes), 1);
    const cb::Json& a = f["body"][0]["expr"]["args"][0];
    CB_CHECK_EQ(a.value("node", ""), std::string("Call"));   // (the global's address stays MK_FP: a near place's far conversion is folded as a number)
    CB_CHECK_EQ(f["body"][1]["expr"]["args"][0]["sym"].value("name", ""), std::string("g_01e0"));
    CB_CHECK_EQ(f["body"][2]["expr"]["args"][0].value("node", ""), std::string("Call"));
    CB_CHECK(bytes == std::set<std::int64_t>{0x1e0});
    // DS assigned in the function: not known to be the data segment
    cb::Json h = {{"node", "MethodDecl"}, {"body", cb::Json::array({{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", ds}, {"value", {{"node", "Lit"}, {"type", i16}, {"value", 7}}}}}}, call(0x1e0)})}};
    CB_CHECK_EQ(g::name_addresses(h, globals, g::Arrays(), 0x284, prototyped, bytes), 0);
    // an import not called by its prototype: stays
    cb::Json k = {{"node", "MethodDecl"}, {"body", cb::Json::array({call(0x1e0)})}};
    CB_CHECK_EQ(g::name_addresses(k, globals, g::Arrays(), 0x284, std::set<std::string>(), bytes), 0);
});

}  // namespace

namespace {

CB_TEST("decompile.globals16.a_far_address_of_a_stack_array_is_the_array", [] {
    namespace g = cb::decompile::globals16;
    const cb::Json i16 = {{"kind", "i16"}}, far_void = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "void"}}}};
    const auto ss = cb::Json{{"node", "Name"}, {"type", i16}, {"sym", {{"kind", "local"}, {"name", "unaff_SS"}}}};
    const auto arr = cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", "axStack_e"}}}};
    const cb::Json mk = {{"node", "Call"}, {"type", far_void}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}}}}},
                         {"args", cb::Json::array({ss, {{"node", "Cast"}, {"type", i16}, {"x", arr}}})}};
    // lstrcmp(MK_FP(unaff_SS, (int)axStack_e), ...) -> lstrcmp(axStack_e, ...)
    cb::Json f = {{"node", "MethodDecl"},
                  {"body", cb::Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "axStack_e"}}}, {"type", {{"kind", "array"}, {"elem", {{"kind", "u8"}}}, {"count", 10}}}},
                                            {{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "USER_430"}}}}}, {"args", cb::Json::array({mk})}}}}})}};
    std::set<std::int64_t> bytes;
    CB_CHECK_EQ(g::name_addresses(f, g::Table(), g::Arrays(), 0x284, std::set<std::string>{"USER_430"}, bytes), 1);
    CB_CHECK_EQ(f["body"][1]["expr"]["args"][0]["sym"].value("name", ""), std::string("axStack_e"));
});

CB_TEST("decompile.globals16.far_pointer_held_to_a_global", [] {
    namespace g = cb::decompile::globals16;
    const Json i16 = {{"kind", "i16"}};
    const Json far_i16 = {{"kind", "ptr"}, {"space", "far"}, {"to", i16}};
    const Json near_i16 = {{"kind", "ptr"}, {"space", "near"}, {"to", i16}, {"seg", "ds"}};
    const auto p = [&](const char* n) { return Json{{"node", "Name"}, {"type", far_i16}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto deref = [&](const char* n) { return Json{{"node", "Unary"}, {"type", i16}, {"op", "*"}, {"x", p(n)}}; };
    const auto set = [&](const char* n, std::int64_t k) {
        return Json{{"node", "ExprStmt"},
                    {"expr", {{"node", "Assign"}, {"target", p(n)}, {"value", {{"node", "Cast"}, {"type", near_i16}, {"x", {{"node", "Lit"}, {"type", near_i16}, {"value", k}}}}}}}};
    };
    const Json minus = {{"node", "Lit"}, {"type", i16}, {"value", -0x400}};
    // sub_1_0000: piVar1 = &DS:0x27c (twice, the same); *piVar1 = *piVar1 + -0x400; return *piVar1 -- piVar2 is also passed: kept
    Json f = {{"node", "MethodDecl"},
              {"body", Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "piVar1"}}}, {"type", far_i16}},
                                    {{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "piVar2"}}}, {"type", far_i16}},
                                    set("piVar1", 0x27c), set("piVar2", 0x30),
                                    {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", deref("piVar1")},
                                                                     {"value", {{"node", "Binary"}, {"type", i16}, {"op", "+"}, {"left", deref("piVar1")}, {"right", minus}}}}}},
                                    set("piVar1", 0x27c),
                                    {{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"args", Json::array({p("piVar2")})}}}},
                                    {{"node", "Return"}, {"expr", deref("piVar1")}}})}};
    Json before = f;
    CB_CHECK_EQ(g::fold_pointers(f), 3);
    // the local and its two assignments gone; piVar2's kept
    CB_CHECK_EQ(f["body"].size(), std::size_t{5});
    CB_CHECK_EQ(f["body"][0]["sym"].value("name", ""), std::string("piVar2"));
    g::Uses uses;
    g::collect(before, uses);   // (collect folds as well: 0x27c is read and written as int2)
    const g::Table t = g::decide(uses, 0x284);
    CB_CHECK(t.contains(0x27c));
    CB_CHECK_EQ(g::name(f, t), 3);
    CB_CHECK_EQ(f["body"][2]["expr"]["target"]["sym"].value("name", ""), std::string("g_027c"));
    CB_CHECK_EQ(f["body"][4]["expr"]["sym"].value("name", ""), std::string("g_027c"));
    // a function that sets DS: nothing (the far address was DS as it was then)
    Json h = before;
    h["body"].push_back({{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", {{"node", "Name"}, {"type", {{"kind", "u16"}}}, {"sym", {{"kind", "local"}, {"name", "unaff_DS"}}}}},
                                                       {"value", {{"node", "Lit"}, {"type", {{"kind", "u16"}}}, {"value", 0}}}}}});
    CB_CHECK_EQ(g::fold_pointers(h), 0);
});

}  // namespace
