// Tests of locals16: a local named for what Windows functions give it, a loop's counter i, and what keeps its name.
#include "decompile/locals16.hpp"

#include <nlohmann/json.hpp>

#include "core/testing.hpp"

namespace {

using namespace cb;
namespace l16 = cb::decompile::locals16;

Json l16_name(const std::string& n, const char* kind = "local") { return {{"node", "Name"}, {"type", {{"kind", "i16"}}}, {"sym", {{"kind", kind}, {"name", n}}}}; }
Json l16_lit(long long v) { return {{"node", "Lit"}, {"type", {{"kind", "i16"}}}, {"value", v}}; }
Json l16_assign(const Json& t, const Json& v) { return {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", t}, {"value", v}}}}; }
Json l16_call(const std::string& f, Json args) {
    return {{"node", "Call"}, {"type", {{"kind", "i16"}}}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", f}}}}}, {"args", std::move(args)}};
}

CB_TEST("decompile.locals16.named_by_what_it_holds_and_counts", [] {
    Json f = {{"node", "MethodDecl"},
              {"body",
               Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iVar2"}}}},
                            {{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "piVar1"}}}},
                            {{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iVar3"}}}},
                            {{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iVar4"}}}},
                            {{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "unaff_DS"}}}},
                            l16_assign(l16_name("iVar2"), l16_call("KERNEL_15", Json::array({l16_lit(0x42)}))),
                            l16_assign(l16_name("piVar1"), {{"node", "Cast"}, {"x", l16_call("KERNEL_18", Json::array({l16_name("iVar2")}))}}),
                            // iVar3: from GlobalAlloc and from a number -- not named
                            l16_assign(l16_name("iVar3"), l16_call("KERNEL_15", Json::array())),
                            l16_assign(l16_name("iVar3"), l16_lit(0)),
                            {{"node", "While"},
                             {"cond", {{"node", "Binary"}, {"op", "<"}, {"left", l16_name("iVar4")}, {"right", l16_lit(16)}}},
                             {"body", Json::array({l16_assign(l16_name("iVar4"), {{"node", "Binary"}, {"op", "+"}, {"left", l16_name("iVar4")}, {"right", l16_lit(1)}})})}},
                            l16_assign(l16_name("unaff_DS"), l16_call("KERNEL_15", Json::array()))})}};
    const l16::ImportNames imports = {{"KERNEL_15", "GlobalAlloc"}, {"KERNEL_18", "GlobalLock"}};
    CB_CHECK_EQ(l16::name(f, imports), 3);
    const Json& body = f["body"];
    CB_CHECK_EQ(body[0]["sym"].value("name", ""), std::string("hMem"));
    CB_CHECK_EQ(body[1]["sym"].value("name", ""), std::string("lpMem"));
    CB_CHECK_EQ(body[2]["sym"].value("name", ""), std::string("iVar3"));
    CB_CHECK_EQ(body[3]["sym"].value("name", ""), std::string("i"));
    CB_CHECK_EQ(body[4]["sym"].value("name", ""), std::string("unaff_DS"));
    CB_CHECK_EQ(body[6]["expr"]["value"]["x"]["args"][0]["sym"].value("name", ""), std::string("hMem"));   // every use
    CB_CHECK_EQ(l16::result_name("_lopen"), std::string("hf"));
    // a structure's field hf (p->hf) leaves the name hf free for a local: fields are a name space of their own
    Json g = {{"node", "MethodDecl"},
              {"body", Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iVar1"}}}},
                                   l16_assign(l16_name("iVar1"), l16_call("KERNEL_85", Json::array())),
                                   l16_assign({{"node", "Select"}, {"obj", l16_name("p")}, {"sym", {{"kind", "field"}, {"name", "hf"}}}}, l16_name("iVar1"))})}};
    CB_CHECK_EQ(l16::name(g, {{"KERNEL_85", "_lopen"}}), 1);
    CB_CHECK_EQ(g["body"][0]["sym"].value("name", ""), std::string("hf"));
});

}  // namespace
