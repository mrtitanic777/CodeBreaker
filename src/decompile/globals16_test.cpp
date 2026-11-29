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
