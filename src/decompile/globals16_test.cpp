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
    CB_CHECK_EQ(t.size(), std::size_t{1});   // 0x50 is read as two types, 0x900 is past the segment
    CB_CHECK_EQ(t.at(0x30).name, std::string("g_0030"));
    CB_CHECK_EQ(g16::name(f1, t), 1);
    CB_CHECK_EQ(g16::name(f2, t), 1);
    const Json& target = f1["body"][0]["expr"]["target"];
    CB_CHECK_EQ(target.value("node", ""), std::string("Name"));
    CB_CHECK_EQ(target["sym"].value("name", ""), std::string("g_0030"));
    CB_CHECK_EQ(f1["body"][0]["expr"]["value"].value("node", ""), std::string("Unary"));   // (0x50 stays a place)
});

CB_TEST("decompile.globals16.bytes_stored_or_read_unsigned", [] {
    const Json i16 = {{"kind", "i16"}}, u16 = {{"kind", "u16"}}, x2 = {{"kind", "class"}, {"name", "xunknown2"}};
    const Json zero = {{"node", "Lit"}, {"type", x2}, {"value", 0}};
    // 0x30: int2, and stored as bytes (= 0); 0x40: uint2, and read as bytes; 0x44: int2, and read as bytes (signedness unknown: a place)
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
    CB_CHECK_EQ(g16::name(f, t), 5);
    CB_CHECK_EQ(f["body"][5]["expr"].value("node", ""), std::string("Unary"));
    CB_CHECK_EQ(g16::c_type(json::parse(t.at(0x40).type)), std::string("uint2"));
});

}  // namespace
