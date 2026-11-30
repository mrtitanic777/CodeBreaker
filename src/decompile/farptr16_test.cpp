// Tests of farptr16: a far pointer put together from its own two words is the pointer plus the bytes; other MK_FPs stay.
#include "decompile/farptr16.hpp"

#include <nlohmann/json.hpp>

#include "core/testing.hpp"

namespace {

using namespace cb;
namespace f16 = cb::decompile::farptr16;

Json f16t_x(const char* name) { return {{"node", "Name"}, {"type", {{"kind", "class"}, {"name", "xunknown4"}}}, {"sym", {{"kind", "global"}, {"name", name}}}}; }
Json f16t_i16(Json x) { return {{"node", "Cast"}, {"type", {{"kind", "i16"}}}, {"x", std::move(x)}}; }
Json f16t_high(Json x) {
    return f16t_i16({{"node", "Binary"}, {"type", {{"kind", "u32"}}}, {"op", ">>"}, {"left", {{"node", "Cast"}, {"type", {{"kind", "u32"}}}, {"x", std::move(x)}}},
                     {"right", {{"node", "Lit"}, {"type", {{"kind", "u32"}}}, {"value", 16}}}});
}
Json f16t_mkfp(Json seg, Json off) {
    const Json near_byte = {{"kind", "ptr"}, {"space", "near"}, {"to", {{"kind", "u8"}}}, {"seg", "ds"}};
    return {{"node", "Call"}, {"type", near_byte}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}}}}},
            {"args", Json::array({std::move(seg), {{"node", "Cast"}, {"type", near_byte}, {"x", std::move(off)}}})}};
}

CB_TEST("decompile.farptr16.a_far_pointer_of_its_own_words_is_the_pointer", [] {
    const Json n = {{"node", "Name"}, {"type", {{"kind", "i16"}}}, {"sym", {{"kind", "local"}, {"name", "i"}}}};
    // MK_FP((int)((DWORD)g >> 16), (int)g + i) -> (BYTE __far *)g + i; MK_FP of g's segment and h's offset stays
    Json f = {{"node", "MethodDecl"},
              {"body", Json::array({{{"node", "Return"}, {"expr", f16t_mkfp(f16t_high(f16t_x("g")), {{"node", "Binary"}, {"type", {{"kind", "i16"}}}, {"op", "+"}, {"left", f16t_i16(f16t_x("g"))}, {"right", n}})}},
                                   {{"node", "Return"}, {"expr", f16t_mkfp(f16t_high(f16t_x("g")), f16t_i16(f16t_x("g")))}},
                                   {{"node", "Return"}, {"expr", f16t_mkfp(f16t_high(f16t_x("g")), f16t_i16(f16t_x("h")))}}})}};
    CB_CHECK_EQ(f16::join(f), 2);
    const Json& a = f["body"][0]["expr"];
    CB_CHECK_EQ(a.value("node", ""), std::string("Binary"));
    CB_CHECK_EQ(a["type"].value("space", ""), std::string("far"));
    CB_CHECK_EQ(a["left"]["x"]["sym"].value("name", ""), std::string("g"));
    CB_CHECK_EQ(a["right"]["sym"].value("name", ""), std::string("i"));
    CB_CHECK_EQ(f["body"][1]["expr"].value("node", ""), std::string("Cast"));   // the pointer itself
    CB_CHECK_EQ(f["body"][2]["expr"].value("node", ""), std::string("Call"));   // two pointers' words: stays
});

CB_TEST("decompile.farptr16.a_far_pointer_passed_as_two_words_is_one_parameter", [] {
    const Json i16 = {{"kind", "i16"}};
    const auto param = [&](const char* n) { return Json{{"node", "Name"}, {"type", i16}, {"sym", {{"kind", "param"}, {"name", n}}}}; };
    const auto typed = [&](const char* n, int at) { return Json{{"name", n}, {"type", i16}, {"at", {{"stack", at}}}}; };
    const auto node = [&](const char* n) { return Json{{"node", "Param"}, {"sym", {{"kind", "param"}, {"name", n}}}, {"type", i16}}; };
    // f(a1, a2, a3): a1 a number, a2:a3 a far pointer it reads a byte through (MK_FP(a3, a2 + 1)); g's a1:a2, one of them stored into
    Json f = {{"node", "MethodDecl"},
              {"sym", {{"kind", "function"}, {"name", "f"}, {"type", {{"kind", "fn"}, {"params", Json::array({typed("a1", 6), typed("a2", 8), typed("a3", 10)})}}}}},
              {"params", Json::array({node("a1"), node("a2"), node("a3")})},
              {"body", Json::array({{{"node", "Return"}, {"expr", f16t_mkfp(param("a3"), {{"node", "Binary"}, {"type", i16}, {"op", "+"}, {"left", param("a2")}, {"right", param("a1")}})}}})}};
    CB_CHECK_EQ(f16::merge_parameters(f), 1);
    CB_CHECK_EQ(f["params"].size(), std::size_t{2});
    CB_CHECK_EQ(f["sym"]["type"]["params"][1]["type"].value("space", ""), std::string("far"));
    CB_CHECK_EQ(f16::join(f), 1);   // MK_FP((WORD)((DWORD)a2 >> 16), (int)a2 + a1) -> (BYTE __far *)a2 + a1
    CB_CHECK_EQ(f["body"][0]["expr"].value("node", ""), std::string("Binary"));
    CB_CHECK_EQ(f["body"][0]["expr"]["left"]["x"]["sym"].value("name", ""), std::string("a2"));
    Json g = {{"node", "MethodDecl"},
              {"sym", {{"kind", "function"}, {"name", "g"}, {"type", {{"kind", "fn"}, {"params", Json::array({typed("a1", 6), typed("a2", 8)})}}}}},
              {"params", Json::array({node("a1"), node("a2")})},
              {"body", Json::array({{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", param("a1")}, {"value", f16t_i16(f16t_x("h"))}}}},
                                   {{"node", "Return"}, {"expr", f16t_mkfp(param("a2"), param("a1"))}}})}};
    CB_CHECK_EQ(f16::merge_parameters(g), 0);
    // h(a1, a2) tests the pointer against null by its words: FP_SEG(a1) == 0 && FP_OFF(a1) == 0 -> a1 == 0
    const auto eq0 = [&](Json x) { return Json{{"node", "Binary"}, {"type", {{"kind", "bool"}}}, {"op", "=="}, {"left", std::move(x)}, {"right", {{"node", "Lit"}, {"type", i16}, {"value", 0}}}}; };
    Json h = {{"node", "MethodDecl"},
              {"sym", {{"kind", "function"}, {"name", "h"}, {"type", {{"kind", "fn"}, {"params", Json::array({typed("a1", 6), typed("a2", 8)})}}}}},
              {"params", Json::array({node("a1"), node("a2")})},
              {"body", Json::array({{{"node", "Return"}, {"expr", {{"node", "Binary"}, {"type", {{"kind", "bool"}}}, {"op", "&&"}, {"left", eq0(param("a2"))}, {"right", eq0(param("a1"))}}}},
                                   {{"node", "Return"}, {"expr", f16t_mkfp(param("a2"), param("a1"))}}})}};
    CB_CHECK_EQ(f16::merge_parameters(h), 1);
    f16::join(h);
    CB_CHECK_EQ(h["body"][0]["expr"].value("op", ""), std::string("=="));
    CB_CHECK_EQ(h["body"][0]["expr"]["left"]["sym"].value("name", ""), std::string("a1"));
    CB_CHECK_EQ(h["body"][1]["expr"]["sym"].value("name", ""), std::string("a1"));   // MK_FP(a2, a1): the pointer itself
});

CB_TEST("decompile.farptr16.only_a_far_pointer_s_words_passed_on_are_one_parameter", [] {
    const Json i16 = {{"kind", "i16"}};
    const auto param = [&](const char* n) { return Json{{"node", "Name"}, {"type", i16}, {"sym", {{"kind", "param"}, {"name", n}}}}; };
    const auto typed = [&](const char* n, int at) { return Json{{"name", n}, {"type", i16}, {"at", {{"stack", at}}}}; };
    const auto node = [&](const char* n) { return Json{{"node", "Param"}, {"sym", {{"kind", "param"}, {"name", n}}}, {"type", i16}}; };
    const auto fn = [&](Json call) {
        return Json{{"node", "MethodDecl"},
                    {"sym", {{"kind", "function"}, {"name", "f"}, {"type", {{"kind", "fn"}, {"params", Json::array({typed("a1", 6), typed("a2", 8), typed("a3", 10), typed("a4", 12)})}}}}},
                    {"params", Json::array({node("a1"), node("a2"), node("a3"), node("a4")})},
                    {"body", Json::array({{{"node", "Return"}, {"expr", std::move(call)}}})}};
    };
    const auto call = [&](const char* callee) {
        return Json{{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", callee}}}}},
                    {"args", Json::array({param("a1"), param("a2"), param("a3"), param("a4")})}};
    };
    namespace c16 = cb::decompile::calls16;
    // _llseek(HFILE, LONG, int), its words on the stack iOrigin, lOffset's low, its high, hf: no far pointer among them (LZSeek's own
    // parameters passed on as they came)
    const c16::Signatures known = {{"KERNEL_84", {c16::Param{1, false, true}, c16::Param{2, false, true}, c16::Param{1, false, true}}},
                                   {"KERNEL_88", {c16::Param{1, false, true}, c16::Param{2, true, false}, c16::Param{1, false, true}}}};
    Json f = fn(call("KERNEL_84"));
    CB_CHECK_EQ(f16::merge_parameters(f, &known), 0);
    CB_CHECK_EQ(f["params"].size(), std::size_t{4});
    // the same words passed where the prototype has a far pointer between the two numbers: a2:a3 the pointer
    Json g = fn(call("KERNEL_88"));
    CB_CHECK_EQ(f16::merge_parameters(g, &known), 1);
    CB_CHECK_EQ(g["params"].size(), std::size_t{3});
    CB_CHECK_EQ(g["params"][1]["sym"].value("name", ""), std::string("a2"));
    CB_CHECK_EQ(g["sym"]["type"]["params"][1]["type"].value("space", ""), std::string("far"));
});

CB_TEST("decompile.farptr16.a_far_pointer_s_words_kept_in_locals", [] {
    const Json i16 = {{"kind", "i16"}}, far_int = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "i16"}}}};
    const auto local = [&](const char* n, const Json& t) { return Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto assign = [](Json t, Json v) { return Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    // p = ...; s = (int)((DWORD)p >> 16); o = p; return *MK_FP(s, (int)o + 3)  ->  (BYTE __far *)p + 3
    Json f = {{"node", "MethodDecl"},
              {"body", Json::array({assign(local("p", far_int), f16t_x("g")),
                                   assign(local("s", i16), f16t_high(local("p", far_int))),
                                   assign(local("o", far_int), local("p", far_int)),
                                   {{"node", "Return"}, {"expr", f16t_mkfp(local("s", i16), {{"node", "Binary"}, {"type", i16}, {"op", "+"}, {"left", f16t_i16(local("o", far_int))},
                                                                                            {"right", {{"node", "Lit"}, {"type", i16}, {"value", 3}}}})}}})}};
    CB_CHECK(f16::join(f) >= 1);
    const Json& r = f["body"][3]["expr"];
    CB_CHECK_EQ(r.value("node", ""), std::string("Binary"));
    CB_CHECK_EQ(r["left"]["x"]["sym"].value("name", ""), std::string("p"));
    CB_CHECK_EQ(r["right"].value("value", 0), 3);
});

}  // namespace
