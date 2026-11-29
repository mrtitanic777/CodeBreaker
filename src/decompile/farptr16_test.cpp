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

}  // namespace
