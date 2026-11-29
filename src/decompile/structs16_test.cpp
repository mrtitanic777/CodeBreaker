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

}  // namespace
