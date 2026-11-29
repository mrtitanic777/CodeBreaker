// Tests of calls16: a Windows function's call in the SDK's order, its two-word arguments made one, and what keeps the stack's order.
#include "decompile/calls16.hpp"

#include <nlohmann/json.hpp>

#include "core/testing.hpp"

namespace {

using namespace cb;
namespace c16 = cb::decompile::calls16;

Json c16t_lit(long long v, const char* kind = "i16") { return {{"node", "Lit"}, {"type", {{"kind", kind}}}, {"value", v}, {"text", std::to_string(v)}}; }
Json c16t_name(const std::string& n, Json type) { return {{"node", "Name"}, {"type", std::move(type)}, {"sym", {{"kind", "local"}, {"name", n}}}}; }
Json c16t_call(const std::string& f, Json args) {
    return {{"node", "Call"}, {"type", {{"kind", "i16"}}}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", f}}}}}, {"args", std::move(args)}};
}
Json c16t_fn(Json calls) {
    Json body = Json::array();
    for (Json& c : calls) body.push_back({{"node", "ExprStmt"}, {"expr", std::move(c)}});
    return {{"node", "MethodDecl"}, {"body", std::move(body)}};
}

CB_TEST("decompile.calls16.sdk_order_with_two_words_made_one", [] {
    const auto alloc = c16::signature({{"UINT", "wFlags"}, {"DWORD", "dwBytes"}});
    const auto open = c16::signature({{"LPCSTR", "lpPathName"}, {"int", "iReadWrite"}});
    const auto seek = c16::signature({{"HFILE", "hf"}, {"LONG", "lOffset"}, {"int", "iOrigin"}});
    CB_CHECK(alloc && open && seek);
    c16::Signatures known = {{"KERNEL_15", *alloc}, {"KERNEL_85", *open}, {"KERNEL_84", *seek}};
    const Json u16 = {{"kind", "u16"}}, i16 = {{"kind", "i16"}};
    Json f = c16t_fn(Json::array({
        // GlobalAlloc(0x1080, 0, 0x2040): the DWORD's words low first, the flags last
        c16t_call("KERNEL_15", Json::array({c16t_lit(0x1080), c16t_lit(0), c16t_lit(0x2040)})),
        // _lopen(0, off, seg): a far pointer's words
        c16t_call("KERNEL_85", Json::array({c16t_lit(0), c16t_name("off", i16), c16t_name("seg", i16)})),
        // _llseek(2, 0, 0, hf)
        c16t_call("KERNEL_84", Json::array({c16t_lit(2), c16t_lit(0), c16t_lit(0), c16t_name("hf", i16)})),
        // GlobalAlloc(w, 0, 0x2040): one word widened
        c16t_call("KERNEL_15", Json::array({c16t_name("w", u16), c16t_lit(0), c16t_lit(0x2040)})),
    }));
    c16::Uses uses;
    c16::collect(f, known, uses);
    const c16::Signatures sdk_order = c16::decide(known, uses);
    CB_CHECK_EQ(sdk_order.size(), std::size_t{3});
    std::set<std::string> misfits;
    CB_CHECK_EQ(c16::order(f, sdk_order, &misfits), 4);
    CB_CHECK(misfits.empty());
    const Json& a = f["body"][0]["expr"]["args"];
    CB_CHECK_EQ(a.size(), std::size_t{2});
    CB_CHECK_EQ(a[0]["value"].get<long long>(), 0x2040LL);
    CB_CHECK_EQ(a[1]["value"].get<long long>(), 0x1080LL);
    CB_CHECK_EQ(a[1]["type"]["kind"].get<std::string>(), std::string("u32"));
    const Json& o = f["body"][1]["expr"]["args"];
    CB_CHECK_EQ(o[0]["target"]["sym"]["name"].get<std::string>(), std::string("MK_FP"));
    CB_CHECK_EQ(o[0]["args"][0]["sym"]["name"].get<std::string>(), std::string("seg"));
    CB_CHECK_EQ(o[0]["args"][1]["sym"]["name"].get<std::string>(), std::string("off"));
    CB_CHECK_EQ(o[1]["value"].get<long long>(), 0LL);
    const Json& s = f["body"][2]["expr"]["args"];
    CB_CHECK_EQ(s.size(), std::size_t{3});
    CB_CHECK_EQ(s[0]["sym"]["name"].get<std::string>(), std::string("hf"));
    CB_CHECK_EQ(s[1]["type"]["kind"].get<std::string>(), std::string("i32"));
    CB_CHECK_EQ(s[2]["value"].get<long long>(), 2LL);
    const Json& w = f["body"][3]["expr"]["args"][1];   // (an unsigned word as it is: the prototype widens it)
    CB_CHECK_EQ(w["sym"]["name"].get<std::string>(), std::string("w"));
    CB_CHECK_EQ(c16::declaration("KERNEL_84", *seek), std::string("extern uint4 __far __pascal KERNEL_84(int2, int4, int2);"));
    CB_CHECK_EQ(c16::declaration("KERNEL_85", *open), std::string("extern uint4 __far __pascal KERNEL_85(void __far *, int2);"));
    CB_CHECK_EQ(c16::pascal_symbol("GlobalAlloc"), std::string("GLOBALALLOC"));
    // a far pointer of two numbers stays two words (a number as a pointer is a near one: DS's), but for the null pointer
    const auto find = c16::signature({{"HINSTANCE", "hInst"}, {"LPCSTR", "lpName"}, {"LPCSTR", "lpType"}});
    c16::Signatures res = {{"KERNEL_60", *find}};
    Json g = c16t_fn(Json::array({c16t_call("KERNEL_60", Json::array({c16t_lit(0), c16t_lit(0), c16t_lit(0x6283), c16t_lit(0), c16t_lit(0x400)}))}));
    // (MAKEINTRESOURCE's 0:6283 does not fit: Watcom folds MK_FP(0, n) to n, a near pointer, which it makes far with DS)
    c16::Uses ru;
    c16::collect(g, res, ru);
    CB_CHECK(c16::decide(res, ru).empty());
    Json h = c16t_fn(Json::array({c16t_call("KERNEL_60", Json::array({c16t_lit(0), c16t_lit(0), c16t_lit(0x6283), c16t_lit(0x1158), c16t_lit(0x400)}))}));
    CB_CHECK_EQ(c16::order(h, res), 1);
    const Json& r = h["body"][0]["expr"]["args"];
    CB_CHECK_EQ(r[1]["target"]["sym"]["name"].get<std::string>(), std::string("MK_FP"));   // (a segment's number stays a word)
    CB_CHECK_EQ(r[1]["args"][1]["value"].get<long long>(), 0x6283LL);
    CB_CHECK_EQ(r[2]["node"].get<std::string>(), std::string("Cast"));   // the null pointer
    CB_CHECK_EQ(r[2]["x"]["value"].get<long long>(), 0LL);
});

CB_TEST("decompile.calls16.an_import_keeps_the_stack_order_where_one_call_does_not_fit", [] {
    const auto seek = c16::signature({{"HFILE", "hf"}, {"LONG", "lOffset"}, {"int", "iOrigin"}});
    c16::Signatures known = {{"KERNEL_84", *seek}};
    // three words where the prototype has four, and a DWORD's words split by a far pointer's
    Json f = c16t_fn(Json::array({
        c16t_call("KERNEL_84", Json::array({c16t_lit(2), c16t_lit(0), c16t_lit(0), c16t_lit(5)})),
        c16t_call("KERNEL_84", Json::array({c16t_lit(2), c16t_lit(0), c16t_lit(5)})),
    }));
    c16::Uses uses;
    c16::collect(f, known, uses);
    CB_CHECK(c16::decide(known, uses).empty());
    // a far pointer that is two of the caller's own parameters waits for the parameter to be recovered
    const auto atom = c16::signature({{"LPCSTR", "lpString"}});
    c16::Signatures atoms = {{"KERNEL_70", *atom}};
    const Json pa1 = {{"node", "Name"}, {"type", {{"kind", "i16"}}}, {"sym", {{"kind", "param"}, {"name", "a1"}}}};
    const Json pa2 = {{"node", "Name"}, {"type", {{"kind", "i16"}}}, {"sym", {{"kind", "param"}, {"name", "a2"}}}};
    Json g = c16t_fn(Json::array({c16t_call("KERNEL_70", Json::array({pa1, pa2}))}));
    c16::Uses au;
    c16::collect(g, atoms, au);
    CB_CHECK(c16::decide(atoms, au).empty());
    CB_CHECK(!c16::signature({{"double", "x"}}).has_value());
    CB_CHECK(c16::signature({{"void", ""}})->empty());
    // a call order() cannot fit is named, and left as it was
    std::set<std::string> misfits;
    CB_CHECK_EQ(c16::order(f, known, &misfits), 1);
    CB_CHECK(misfits.contains("KERNEL_84"));
    CB_CHECK_EQ(f["body"][1]["expr"]["args"].size(), std::size_t{3});
});

CB_TEST("decompile.calls16.a_carried_word_is_the_dword_plus_the_number", [] {
    const auto alloc = c16::signature({{"UINT", "wFlags"}, {"DWORD", "dwBytes"}});
    c16::Signatures known = {{"KERNEL_15", *alloc}};
    const Json u16 = {{"kind", "u16"}};
    // GlobalAlloc(x + 1, (WORD)(0xfffe < x), 0x2040) -> GlobalAlloc(0x2040, (DWORD)x + 1)
    const Json x = c16t_name("x", u16);
    Json lo = {{"node", "Binary"}, {"type", u16}, {"op", "+"}, {"left", x}, {"right", c16t_lit(1, "u16")}};
    Json hi = {{"node", "Cast"}, {"type", u16}, {"x", {{"node", "Binary"}, {"type", {{"kind", "bool"}}}, {"op", "<"}, {"left", c16t_lit(0xfffe, "u16")}, {"right", x}}}};
    Json f = c16t_fn(Json::array({c16t_call("KERNEL_15", Json::array({lo, hi, c16t_lit(0x2040)}))}));
    CB_CHECK_EQ(c16::order(f, known), 1);
    const Json& sum = f["body"][0]["expr"]["args"][1];
    CB_CHECK_EQ(sum["node"].get<std::string>(), std::string("Binary"));
    CB_CHECK_EQ(sum["left"]["node"].get<std::string>(), std::string("Cast"));
    CB_CHECK_EQ(sum["left"]["type"]["kind"].get<std::string>(), std::string("u32"));
    CB_CHECK_EQ(sum["right"]["value"].get<long long>(), 1LL);
});

CB_TEST("decompile.calls16.a_number_the_sdk_names_is_written_by_its_name", [] {
    const auto alloc = c16::signature({{"UINT", "wFlags"}, {"DWORD", "dwBytes"}});
    c16::Signatures known = {{"KERNEL_15", *alloc}};
    Json f = c16t_fn(Json::array({c16t_call("KERNEL_15", Json::array({c16t_lit(0x1080), c16t_lit(0), c16t_lit(0x2040)}))}));
    const c16::ConstantName names = [](const std::string& symbol, std::size_t index, std::size_t count, std::int64_t value) -> std::optional<std::string> {
        if (symbol == "KERNEL_15" && index == 0 && count == 2 && value == 0x2040) return "GMEM_SHARE | GMEM_ZEROINIT";
        return std::nullopt;
    };
    std::set<std::string> named;
    CB_CHECK_EQ(c16::order(f, known, nullptr, &names, &named), 1);
    const Json& a = f["body"][0]["expr"]["args"];
    CB_CHECK_EQ(a[0]["text"].get<std::string>(), std::string("GMEM_SHARE | GMEM_ZEROINIT"));
    CB_CHECK_EQ(a[0]["value"].get<long long>(), 0x2040LL);   // (its value the same)
    CB_CHECK_EQ(a[1]["text"].get<std::string>(), std::string("4224"));
    CB_CHECK(named == (std::set<std::string>{"GMEM_SHARE", "GMEM_ZEROINIT"}));
});

}  // namespace
