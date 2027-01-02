// Tests of the typed client of the L2 core library. The library itself (translate/l2, linked in) has its own tests
// (l2_tests, cpp17_tests); these check what this client adds -- the answers' shapes, the errors -- on inputs
// whose answers are the C back end's rules (PrintC's: a rule per case).
//
// Design notes: the library's errors are LibraryError (Declined, Cpp17Declined) carrying the back end's own word; the facts a
// function is written with are typed (Given, Left); the schema is read once per distinct text.
#include "core/dynlib.hpp"
#include "l2/backends/cpp17_tree/native.hpp"
#include "l2/native_l2.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <iostream>
#include <nlohmann/json.hpp>

#include "core/arena.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "l2/l2.hpp"

namespace {

namespace nl = cb::translate::native_l2;
using cb::Json;

// The library, or null (with a note on stderr) when it is not built.
const nl::Library* library() {
    static const std::optional<nl::Library> lib = []() -> std::optional<nl::Library> {
        return nl::Library::builtin();
    }();
    return lib ? &*lib : nullptr;
}

Json parse(const char* text) { return cb::json::parse(text); }

Json lit(std::int64_t v, const char* kind = "i32", const char* text = nullptr) {
    Json j{{"node", "Lit"}, {"type", Json{{"kind", kind}}}, {"value", v}};
    if (text != nullptr) j["text"] = text;
    return j;
}
Json name(const char* n, const char* kind = "i32") {
    return Json{{"node", "Name"}, {"type", Json{{"kind", kind}}}, {"sym", Json{{"kind", "local"}, {"name", n}}}};
}
Json binary(const char* op, Json a, Json b) { return Json{{"node", "Binary"}, {"op", op}, {"left", std::move(a)}, {"right", std::move(b)}}; }
Json joined(const char* op, Json a, Json b) {   // a condition the structure joined, as the decompiler's printer marks one
    return binary(op, Json{{"node", "Paren"}, {"x", std::move(a)}}, Json{{"node", "Paren"}, {"x", std::move(b)}});
}
Json ptr(Json to, const char* space = "far") { return Json{{"kind", "ptr"}, {"space", space}, {"to", std::move(to)}}; }

// A function document with this body.
Json function_doc(Json body, std::optional<std::string> mods = std::nullopt) {
    Json doc = parse(
        R"({"node":"MethodDecl","name":"f","kind":"function","ret":{"kind":"i16"},"params":[],)"
        R"("sym":{"kind":"function","name":"f","type":{"kind":"fn","conv":"cdecl","distance":"far","params":[],"result":{"at":"none"}}}})");
    doc["body"] = std::move(body);
    if (mods) doc["mods"] = Json::array({*mods});
    return doc;
}

Json normalised(const Json& j) {   // (what the typed tree keeps: no nulls, no false flags, no empty lists)
    if (j.is_object()) {
        Json out = Json::object();
        for (const auto& [k, v] : j.items()) {
            if (v.is_null() || (v.is_boolean() && !v.get<bool>()) || (v.is_array() && v.empty())) continue;
            out[k] = normalised(v);
        }
        return out;
    }
    if (j.is_array()) {
        Json out = Json::array();
        for (const Json& v : j) out.push_back(normalised(v));
        return out;
    }
    return j;
}

const std::vector<std::string>& moved_all() {
    static const std::vector<std::string> all = {
        "far", "near_calls", "far_from_stack", "frame_through_ss", "pieces", "segment_registers", "null_is_zero",
        "global_pointer_steps", "one_name_for_globals", "far_result", "model_word", "joined_arguments", "far_arguments",
        "void_result", "byte_result", "export", "loadds", "selector_structs", "struct_gaps", "own_segment_calls",
        "open_arguments", "interrupts", "far_addresses", "far_casts", "entry_sp", "stack_arguments", "far_locals",
        "far_concat_casts", "buffer_fields", "far_reads", "near_to_far", "stack_segment_stores", "callee_pops",
        "caller_frame_slots", "selector_imports", "segment_values", "code_segment_reads", "names_used", "heading_facts",
        "int_result", "register_arguments", "code_pointers", "compare_as_numbers", "keep_frame", "globals_through",
        "global_widths", "same_cast", "fit_calls", "struct_fields", "wide_address", "homed_arguments", "uint8_result"};
    return all;
}

}  // namespace


CB_TEST("translate.native_l2.numbers_in_their_natural_base", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    // up to 10 in decimal; past it, whichever base ends in a run of 0s/9s or 0s/Fs
    const std::vector<std::pair<std::int64_t, const char*>> cases = {{0, "0"},      {9, "9"},     {10, "10"},    {11, "0xb"},    {500, "500"},
                                                                     {1000, "1000"}, {0x400, "0x400"}, {0x104, "0x104"}, {0xfff, "0xfff"}, {-0x400, "-0x400"}};
    for (const auto& [value, text] : cases) CB_CHECK_EQ(lib->expr(lit(value)), std::string(text));
    CB_CHECK_EQ(lib->expr(Json{{"node", "Lit"}, {"type", ptr(Json{{"kind", "i16"}}, "flat")}, {"value", 0}}), std::string("0x0"));
    CB_CHECK_EQ(lib->expr(lit(0xff0f, "u32", "0xff0fU")), std::string("0xff0fU"));   // the spelling, where L2 has it
});

CB_TEST("translate.native_l2.a_line_of_cpp_before_1998", [] {
    using cb::translate::cpp17tree::native::before_1998;
    CB_CHECK_EQ(before_1998("std::uint32_t f(std::uint8_t *a, bool b) {"), std::string("unsigned int f(unsigned char *a, int b) {"));
    CB_CHECK_EQ(before_1998("p = nullptr; q = static_cast<std::int32_t>(g(static_cast<std::int16_t>(x), \")\"));"), std::string("p = 0; q = ((int)(g(((short)(x)), \")\")));"));
    CB_CHECK_EQ(before_1998("return (f(), std::uint64_t(0)) & 255ull;"), std::string("return (f(), ((unsigned __int64)0)) & 255ui64;"));
    CB_CHECK_EQ(before_1998("class A : public ::B { void f() override; };"), std::string("class A : public B { void f(); };"));
    CB_CHECK_EQ(before_1998("p->::B::f(); A::g();"), std::string("p->B::f(); A::g();"));
    CB_CHECK_EQ(before_1998("s = \"std::nullptr true\"; c = '\\''; // true, std::int32_t"), std::string("s = \"std::nullptr true\"; c = '\\''; // true, std::int32_t"));
});

// What Visual C++ 4 takes and makes the original's code of (subsystems/Decompiler/tests/testdata/native_cpp/leaving.cpp has the program some of these are from).
CB_TEST("translate.native_l2.cpp_before_1998_calls_stores_and_compares_as_the_program_did", [] {
    namespace ir = cb::translate::ir;
    cb::Arena arena;
    const ir::TypeP number = ir::class_type("int4"), plain = ir::class_type("uint4"), pair = ir::class_type("cb_pair");
    const auto symbol = [](ir::SymKind kind, const char* name, const ir::TypeP& type) { return ir::make_sym(kind, name, std::nullopt, false, type); };
    const auto named = [&](const ir::SymP& s, const ir::TypeP& type) { return ir::make(arena, ir::Name{.sym = s}, type); };
    const auto called = [&](const char* name, std::vector<ir::Node*> args, const ir::TypeP& type) {
        ir::Call c;
        c.target = named(symbol(ir::SymKind::Function, name, type), type);
        c.args = std::move(args);
        return ir::make(arena, std::move(c), type);
    };
    const ir::SymP a = symbol(ir::SymKind::Param, "a", number), p = symbol(ir::SymKind::Param, "p", pair), level = symbol(ir::SymKind::Field, "level", plain);
    ir::ArrayType bytes;
    bytes.elem = ir::class_type("uint1");
    bytes.count = 0x7FFFFFF0;
    const ir::TypeP whole = ir::make_type(bytes);
    ir::FieldDecl global;
    global.sym = level;
    global.type = plain;
    ir::Local local;   // (bigger than the program's memory, and named by nothing)
    local.sym = symbol(ir::SymKind::Local, "huge", whole);
    local.type = whole;
    ir::If compared;   // (level is declared without a sign; here it is compared with one)
    compared.cond = ir::make(arena, ir::Binary{.op = "<", .left = named(level, number), .right = named(a, number)}, number);
    compared.then = std::vector<ir::Node*>{ir::make(arena, ir::ExprStmt{.expr = called("PtInRect", {named(a, number), named(p, pair)}, number)})};
    ir::While always;
    always.cond = ir::make(arena, ir::Lit{.value = std::int64_t{1}}, number);
    always.body = std::vector<ir::Node*>{ir::make(arena, ir::ExprStmt{.expr = called("fclose", {named(a, number)}, number)})};
    ir::MethodDecl f;
    f.sym = symbol(ir::SymKind::Function, "f", number);
    f.name = "f";
    f.kind = "function";
    f.ret = number;
    f.params = {ir::make(arena, ir::Param{.sym = a, .type = number}), ir::make(arena, ir::Param{.sym = p, .type = pair})};
    f.body = ir::make(arena, ir::Block{.stmts = {ir::make(arena, std::move(local)), ir::make(arena, std::move(compared)), ir::make(arena, std::move(always))}});
    ir::Unit unit;
    unit.lang = "cpp";
    unit.target = ir::CompilerTarget{};
    unit.target->pointer = 32;
    unit.imports = {"stdcall:PtInRect:12", "direct:PtInRect"};
    unit.types = {ir::make(arena, std::move(global)), ir::make(arena, std::move(f))};
    ir::Node* units[] = {ir::make(arena, std::move(unit))};
    cb::translate::cpp17tree::native::Options options;
    options.before_1998 = true;
    options.word = 4;
    const std::string text = cb::translate::cpp17tree::native::write(units, options).text;
    const auto has = [&](const char* what) {
        const bool there = text.find(what) != std::string::npos;
        if (!there) std::cerr << "not in the text: " << what << "\n" << text.substr(text.size() > 1500 ? text.size() - 1500 : 0) << "\n";
        return there;
    };
    CB_CHECK(has("((int)(level)) < a"));
    CB_CHECK(has("((unsigned int (__stdcall *)(unsigned int, cb_pair))PtInRect)("));
    CB_CHECK(has("PtInRect(unsigned int, unsigned int, unsigned int);"));   // (its declaration keeps the three words its name has)
    CB_CHECK(has("(*)(...))fclose)("));
    CB_CHECK(text.find("huge") == std::string::npos);
    const std::size_t loop = text.rfind("fclose");
    CB_CHECK(loop != std::string::npos && text.find("return", loop) != std::string::npos);   // (Visual C++ 4 takes no function that gives a value without one)
});

// CRTDLL of Windows NT 4 has expressions a hundred deep: written on a thread's own 1 MB of stack, they ended the program.
CB_TEST("translate.native_l2.an_expression_nested_deep_is_written_as_cpp", [] {
    namespace ir = cb::translate::ir;
    cb::Arena arena;
    const ir::TypeP number = ir::i32_type();
    const ir::SymP x = ir::make_sym(ir::SymKind::Param, "x", std::nullopt, false, number);
    constexpr int kDeep = 3000;
    ir::Node* e = ir::make(arena, ir::Name{.sym = x}, number);
    for (int i = 0; i < kDeep; ++i) e = ir::make(arena, ir::Binary{.op = "-", .left = ir::make(arena, ir::Name{.sym = x}, number), .right = e}, number);
    ir::MethodDecl f;
    f.sym = ir::make_sym(ir::SymKind::Function, "f", std::nullopt, false, number);
    f.name = "f";
    f.kind = "function";
    f.ret = number;
    f.params = {ir::make(arena, ir::Param{.sym = x, .type = number})};
    f.body = ir::make(arena, ir::Block{.stmts = {ir::make(arena, ir::Return{.expr = e})}});
    ir::Unit unit;
    unit.lang = "cpp";
    unit.types = {ir::make(arena, std::move(f))};
    ir::Node* units[] = {ir::make(arena, std::move(unit))};
    const std::string text = cb::translate::cpp17tree::native::write(units).text;
    CB_CHECK(std::ranges::count(text, '-') >= kDeep);
});

// A call inside a call inside a call: each argument is written once (written twice at every level, sixty levels never end).
CB_TEST("translate.native_l2.calls_nested_deep_are_written_as_cpp", [] {
    namespace ir = cb::translate::ir;
    cb::Arena arena;
    const ir::TypeP number = ir::i32_type();
    const ir::SymP x = ir::make_sym(ir::SymKind::Param, "x", std::nullopt, false, number);
    const ir::SymP self = ir::make_sym(ir::SymKind::Function, "f", std::nullopt, false, number);
    constexpr int kDeep = 60;
    ir::Node* e = ir::make(arena, ir::Name{.sym = x}, number);
    std::string wanted = "x";
    for (int i = 0; i < kDeep; ++i) {
        ir::Call call;
        call.target = ir::make(arena, ir::Name{.sym = self});
        call.args = {e};
        e = ir::make(arena, std::move(call), number);
        wanted = "f(" + wanted + ")";
    }
    ir::MethodDecl f;
    f.sym = self;
    f.name = "f";
    f.kind = "function";
    f.ret = number;
    f.params = {ir::make(arena, ir::Param{.sym = x, .type = number})};
    f.body = ir::make(arena, ir::Block{.stmts = {ir::make(arena, ir::Return{.expr = e})}});
    ir::Unit unit;
    unit.lang = "cpp";
    unit.types = {ir::make(arena, std::move(f))};
    ir::Node* units[] = {ir::make(arena, std::move(unit))};
    CB_CHECK(cb::translate::cpp17tree::native::write(units).text.find("return " + wanted + ";") != std::string::npos);
});

CB_TEST("translate.native_l2.brackets_and_conditions", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json a = name("a"), b = name("b"), d = name("d");
    CB_CHECK_EQ(lib->expr(binary("-", binary("+", a, b), d)), std::string("(a + b) - d"));   // same precedence, other operator
    CB_CHECK_EQ(lib->expr(binary("+", binary("+", a, b), d)), std::string("a + b + d"));     // the same associative one
    CB_CHECK_EQ(lib->expr(binary("-", a, binary("-", b, d))), std::string("a - (b - d)"));
    CB_CHECK_EQ(lib->expr(binary("&&", binary("<", a, b), binary("==", b, d))), std::string("a < b && b == d"));
    const Json cast = Json{{"node", "Cast"}, {"type", Json{{"kind", "u16"}}}, {"x", binary("<", a, b)}};
    CB_CHECK_EQ(lib->expr(cast), std::string("(uint2)(a < b)"));
    const Json deref = Json{{"node", "Unary"}, {"op", "*"}, {"x", Json{{"node", "Cast"}, {"type", ptr(Json{{"kind", "i16"}}, "flat")}, {"x", lit(70)}}}};
    CB_CHECK_EQ(lib->expr(deref), std::string("*(int2 *)0x46"));

    const Json x = binary("!=", name("a"), lit(0)), y = binary("!=", name("b"), lit(0)), z = binary("!=", name("d"), lit(0));
    CB_CHECK_EQ(lib->condition(x), std::string("(a != 0)"));
    CB_CHECK_EQ(lib->condition(joined("&&", x, y)), std::string("((a != 0) && (b != 0))"));
    CB_CHECK_EQ(lib->condition(joined("&&", joined("&&", x, y), joined("||", x, z))), std::string("(((a != 0) && (b != 0)) && ((a != 0 || (d != 0))))"));
    CB_CHECK_EQ(lib->condition(joined("&&", x, y), true), std::string("(a != 0 && (b != 0))"));   // a loop's: comma separated
});

CB_TEST("translate.native_l2.function_text", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json cond = binary("==", name("x"), lit(0));
    const Json body = Json::array(
        {parse(R"({"node":"Local","sym":{"kind":"local","name":"x"},"type":{"kind":"i16"}})"),
         Json{{"node", "If"}, {"cond", cond}, {"then", parse(R"({"node":"Goto","label":"LAB_1"})")}},
         Json{{"node", "If"}, {"cond", cond}, {"then", Json::array({Json{{"node", "Return"}, {"expr", lit(1)}}})},
              {"orelse", Json::array({Json{{"node", "If"}, {"cond", cond}, {"then", Json::array({Json{{"node", "Return"}, {"expr", lit(2)}}})}}})}},
         Json{{"node", "If"}, {"cond", cond}, {"then", Json::array()}, {"orelse", Json::array({parse(R"({"node":"Block","stmts":[]})")})}},
         Json{{"node", "Return"}, {"expr", lit(0)}}});
    const std::string text = lib->function(function_doc(body, "__stdcall16far"));
    CB_CHECK(text.starts_with("int2 __stdcall16far f(void)"));
    CB_CHECK(text.find("  int2 x;") != std::string::npos);
    CB_CHECK(text.find("  if (x == 0) goto LAB_1;") != std::string::npos);
    CB_CHECK(text.find("  else if (x == 0) {") != std::string::npos);
    CB_CHECK(text.find("  else {\n  }") != std::string::npos);
    // the heading as its own entry point says it
    CB_CHECK_EQ(lib->signature(function_doc(body, "__stdcall16far")), std::string("int2 __stdcall16far f(void)"));
    CB_CHECK_EQ(lib->type_text(parse(R"({"kind":"i16"})")), std::string("int2"));
    CB_CHECK_EQ(lib->type_text(parse(R"({"kind":"i16"})"), "x"), std::string("int2 x"));
});

// A call through a pointer into the function's own code segment is near, casts around it or not: VER's 4:091E is handed a near callback, and its C called it far.
CB_TEST("translate.native_l2.a_call_through_a_near_callback_is_near", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json a2 = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a2"}}}, {"type", Json{{"kind", "i16"}}}};
    const Json far_code = Json{{"kind", "fnptr"}, {"space", "far"}, {"fn", Json{{"kind", "fn"}}}};
    const auto text_with = [&](std::int64_t segment) {
        const Json place = Json{{"node", "Call"}, {"target", name("MK_FP")}, {"args", Json::array({lit(segment), a2})}};
        const Json call = Json{{"node", "Call"},
                               {"target", Json{{"node", "Unary"}, {"op", "*"},
                                               {"x", Json{{"node", "Cast"}, {"type", far_code}, {"x", Json{{"node", "Cast"}, {"type", ptr(Json{{"kind", "u8"}}, "far")}, {"x", place}}}}}}},
                               {"args", Json::array()}};
        Json doc = parse(R"({"node":"MethodDecl","name":"f","kind":"function","ret":{"kind":"void"},"origin":{"module":"","segment":1,"offset":0}})");
        doc["params"] = Json::array({Json{{"node", "Param"}, {"sym", Json{{"kind", "param"}, {"name", "a2"}}}, {"type", Json{{"kind", "i16"}}}}});
        doc["body"] = Json::array({Json{{"node", "ExprStmt"}, {"expr", call}}});
        cb::translate::ctree::Given given;
        given.lane = cb::translate::ctree::Lane::win16;
        given.selector = 0x1018;
        return lib->function(doc, moved_all(), given, nullptr);
    };
    CB_CHECK(text_with(0x1018).find("(*(code __near *)a2)") != std::string::npos);
    CB_CHECK(text_with(0x1020).find("__near") == std::string::npos);   // (another segment's: far, as it was)
});

// A far pointer kept in memory as four bytes is read through whole: DDEML's DdeEnableCallback took its offset alone, and read through DS.
CB_TEST("translate.native_l2.a_far_pointer_in_memory_is_read_through_whole", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json a4 = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a4"}}}, {"type", Json{{"kind", "i16"}}}};
    const Json four = Json{{"kind", "class"}, {"name", "xunknown4"}};
    const Json place = Json{{"node", "Binary"}, {"op", "+"}, {"type", Json{{"kind", "i16"}}}, {"left", a4}, {"right", lit(0x16)}};
    const Json kept = Json{{"node", "Unary"}, {"op", "*"}, {"type", four}, {"x", Json{{"node", "Cast"}, {"type", ptr(four, "near")}, {"x", place}}}};
    const Json through = Json{{"node", "Unary"}, {"op", "*"}, {"type", Json{{"kind", "i32"}}}, {"x", Json{{"node", "Cast"}, {"type", ptr(Json{{"kind", "i32"}}, "far")}, {"x", kept}}}};
    Json doc = function_doc(Json::array({Json{{"node", "If"}, {"cond", binary("==", through, lit(0))}, {"then", Json::array({Json{{"node", "Return"}, {"expr", lit(1)}}})}},
                                         Json{{"node", "Return"}, {"expr", lit(0)}}}));
    doc["params"] = Json::array({Json{{"node", "Param"}, {"sym", Json{{"kind", "param"}, {"name", "a4"}}}, {"type", Json{{"kind", "i16"}}}}});
    doc["origin"] = parse(R"({"module":"","segment":1,"offset":0})");
    cb::translate::ctree::Given given;
    given.lane = cb::translate::ctree::Lane::win16;
    given.selector = 0x1018;
    const std::string text = lib->function(doc, moved_all(), given, nullptr);
    CB_CHECK(text.find("*(int4 __far *)*(xunknown4 *)") != std::string::npos);
});

// What a 16-bit function's C must keep of its numbers' kinds, from bodies MMSYSTEM and COMMCTRL have.
static std::string win16_text(const nl::Library* lib, const Json& body, const std::vector<std::pair<std::string, Json>>& params, const std::set<std::string>& locals4 = {},
                              cb::translate::ctree::Lane lane = cb::translate::ctree::Lane::win16, const std::set<std::string>* called_through = nullptr,
                              const std::set<std::string>* functions = nullptr) {
    Json doc = function_doc(body);
    Json given_params = Json::array();
    for (const auto& [n, type] : params) given_params.push_back(Json{{"node", "Param"}, {"sym", Json{{"kind", "param"}, {"name", n}}}, {"type", type}});
    doc["params"] = given_params;
    Json all = Json::array();
    for (const std::string& n : locals4) all.push_back(Json{{"node", "Local"}, {"sym", Json{{"kind", "local"}, {"name", n}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown4"}}}});
    for (const Json& s : body) all.push_back(s);
    doc["body"] = all;
    doc["origin"] = parse(lane == cb::translate::ctree::Lane::win16 ? R"({"module":"","segment":1,"offset":0})" : R"({"module":"","va":4096})");
    cb::translate::ctree::Given given;
    given.lane = lane;
    given.called_through = called_through;
    given.imports = called_through;
    given.functions = functions;
    if (lane == cb::translate::ctree::Lane::win16) given.selector = 0x1018;
    return lib->function(doc, moved_all(), given, nullptr);
}

CB_TEST("translate.native_l2.a_signed_number_read_by_place_stays_signed", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const auto typed = [](Json n, const char* kind) {
        n["type"] = Json{{"kind", kind}};
        return n;
    };
    const auto less = [&](const char* kind) {
        const Json a = typed(Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "_a1"}}}}, kind);
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", binary("<", a, typed(lit(1), kind))}}}), {{"a1", Json{{"kind", "i16"}}}, {"a2", Json{{"kind", "i16"}}}});
    };
    CB_CHECK(less("i32").find("(*(int4 *)&a1)") != std::string::npos);   // (MMIOSETBUFFER)
    CB_CHECK(less("u32").find("(*(uint4 *)&a1)") != std::string::npos);
    const auto halved = [&](const char* kind) {
        const Json x = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", "xStack_2c"}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown4"}}}};
        const Json half = Json{{"node", "Select"}, {"obj", x}, {"sym", Json{{"kind", "field"}, {"name", "_2_2_"}}}, {"type", Json{{"kind", kind}}}};
        const Json sum = typed(binary("-", half, typed(lit(3), kind)), kind);
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", typed(binary("/", Json{{"node", "Paren"}, {"x", sum}}, typed(lit(2), kind)), kind)}}}), {}, {"xStack_2c"});
    };
    CB_CHECK(halved("i16").find("*(int2 *)((char *)&") != std::string::npos);   // (COMMCTRL's 8:0804)
    CB_CHECK(halved("u16").find("*(uint2 *)((char *)&") != std::string::npos);
    const auto compared = [&](const Json& type) {
        const Json x = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", "xStack_6"}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown4"}}}};
        const Json half = Json{{"node", "Select"}, {"obj", x}, {"sym", Json{{"kind", "field"}, {"name", "_2_2_"}}}, {"type", type}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", binary("<", lit(4), half)}}}), {}, {"xStack_6"});
    };
    CB_CHECK(compared(Json{{"kind", "class"}, {"name", "xunknown2"}}).find("*(uint2 *)((char *)&") != std::string::npos);   // (WINFILE's 8:093A)
    CB_CHECK(compared(Json{{"kind", "i16"}}).find("*(int2 *)((char *)&") != std::string::npos);
    const auto beside = [&](const char* kind, cb::translate::ctree::Lane lane) {   // (a half of no known type and a value of one that is not cast)
        const Json x = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", "xStack_6"}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown4"}}}};
        const Json half = Json{{"node", "Select"}, {"obj", x}, {"sym", Json{{"kind", "field"}, {"name", "_2_2_"}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown2"}}}};
        const Json a1 = typed(Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a1"}}}}, kind);
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", binary("<=", half, a1)}}}), {{"a1", Json{{"kind", kind}}}}, {"xStack_6"}, lane);
    };
    for (const auto lane : {cb::translate::ctree::Lane::win16, cb::translate::ctree::Lane::flat32}) {
        CB_CHECK(beside("i16", lane).find("*(int2 *)((char *)&") != std::string::npos);    // (KERNEL32's BFFA1ED7)
        CB_CHECK(beside("u16", lane).find("*(uint2 *)((char *)&") != std::string::npos);
    }
});

// A byte of a wider number is written without a sign, so what has one is taken without it where the two are compared for being equal.
CB_TEST("translate.native_l2.a_byte_without_a_sign_is_equal_to_a_char", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json byte = Json{{"kind", "i8"}};
    const Json x = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", "xStack_a"}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown4"}}}};
    const Json part = Json{{"node", "Select"}, {"obj", x}, {"sym", Json{{"kind", "field"}, {"name", "_2_1_"}}}, {"type", byte}};
    const auto returned = [&](const Json& condition) {
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", condition}}}), {{"a1", byte}}, {"xStack_a"});
    };
    Json number = lit(0x64), minus = Json{{"node", "Unary"}, {"op", "-"}, {"type", byte}};
    number["type"] = byte;
    minus["x"] = number;
    const Json other = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a1"}}}, {"type", byte}};
    const std::string read = "(*(uint1 *)((char *)&";
    const std::string counted = returned(binary("==", part, minus));
    CB_CHECK(counted.find(read) != std::string::npos);
    CB_CHECK(counted.find("== (uint1)-") != std::string::npos);                                        // (SYSDETMG's 4:486A)
    CB_CHECK(returned(binary("!=", part, other)).find("!= (uint1)a1") != std::string::npos);           // (SUWIN's 6:6B22)
    CB_CHECK(returned(binary("==", other, part)).find("(uint1)a1 == ") != std::string::npos);
    CB_CHECK(returned(binary("==", part, number)).find("(uint1)0") == std::string::npos);              // (64h is the same either way)
    CB_CHECK(returned(binary("==", other, minus)).find("(uint1)") == std::string::npos);               // (both have a sign)

    Json far_below = minus;
    far_below["type"] = Json{{"kind", "i32"}};
    CB_CHECK(returned(binary("==", part, far_below)).find("(uint1)") == std::string::npos);            // (an int below 0 is no byte: never equal, in the original either)

    // two bytes, where an int has four
    const Json word = Json{{"kind", "i16"}};
    const auto joined = [&](cb::translate::ctree::Lane lane) {
        Json call = Json{{"node", "Call"}, {"type", word}, {"target", name("CONCAT11")}, {"args", Json::array({other, other})}};
        Json below = Json{{"node", "Unary"}, {"op", "-"}, {"type", word}, {"x", lit(0x7879)}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", binary("!=", call, below)}}}), {{"a1", byte}}, {}, lane);
    };
    CB_CHECK(joined(cb::translate::ctree::Lane::flat32).find("!= (uint2)-") != std::string::npos);      // (KERNEL32's BFFAA072)
    CB_CHECK(joined(cb::translate::ctree::Lane::win16).find("(uint2)") == std::string::npos);

    // (a local kept in the function's frame is still named with it: three functions of GDI32 did not compile)
    const Json kept = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", "cStack_10"}}}, {"type", byte}};
    const std::string framed = win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", binary("==", part, kept)}}}), {}, {"cStack_10", "xStack_a"}, cb::translate::ctree::Lane::flat32);
    CB_CHECK(framed.find("== (uint1)_f.cStack_10") != std::string::npos);
});

// A place counted to in a local keeps its address an address: Microsoft's C 9 drops what was put in the local otherwise. (Windows NT 4's TSD32)
CB_TEST("translate.native_l2.a_place_counted_to_in_a_local_stays_an_address", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const Json number = Json{{"kind", "i32"}}, pointer = ptr(Json{{"kind", "i16"}}, "near");
    const auto cast = [](const Json& type, const Json& x) { return Json{{"node", "Cast"}, {"type", type}, {"x", x}}; };
    const Json local = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", "xStack_14"}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown4"}}}};
    const Json index = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a1"}}}, {"type", number}};
    const Json address = Json{{"node", "Unary"}, {"op", "&"}, {"x", local}, {"type", ptr(local["type"], "near")}};
    const auto read = [&](const Json& step) {
        Json sum = binary("+", cast(number, address), step);
        sum["type"] = number;
        const Json value = Json{{"node", "Unary"}, {"op", "*"}, {"type", Json{{"kind", "i16"}}}, {"x", cast(pointer, Json{{"node", "Paren"}, {"x", sum}})}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", value}}}), {{"a1", number}}, {"xStack_14"}, cb::translate::ctree::Lane::flat32, &none);
    };
    CB_CHECK(read(index).find("(char *)&") != std::string::npos);
    CB_CHECK(read(index).find("(int4)&") == std::string::npos);
    Json two = lit(2);
    two["type"] = number;
    CB_CHECK(read(two).find("(char *)&") == std::string::npos);   // (a fixed place: the compilers see that one)
});

CB_TEST("translate.native_l2.a_store_of_what_is_there_is_kept", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const Json number = Json{{"kind", "i32"}};
    const auto through = [&](const char* name) {
        const Json a = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", name}}}, {"type", number}};
        return Json{{"node", "Unary"}, {"op", "*"}, {"type", number}, {"x", Json{{"node", "Cast"}, {"type", ptr(number, "near")}, {"x", a}}}};
    };
    const auto text = [&](const char* to, const char* from) {
        const Json assign = Json{{"node", "Assign"}, {"target", through(to)}, {"value", through(from)}, {"type", number}};
        return win16_text(lib, Json::array({Json{{"node", "ExprStmt"}, {"expr", assign}}}), {{"a1", number}, {"a2", number}}, {}, cb::translate::ctree::Lane::flat32, &none);
    };
    CB_CHECK(text("a1", "a1").find("*(volatile int4 *)a1 = *(int4 *)a1;") != std::string::npos);
    CB_CHECK(text("a1", "a2").find("volatile") == std::string::npos);
});

// A jump written over the beginning of a function, and a place counted from where one begins. (Windows NT 4's kernel and HALMPS did not compile.)
CB_TEST("translate.native_l2.a_function_written_over_is_its_bytes", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none, functions = {"KeAcquire", "KiStart"};
    const auto named = [](const char* name, const char* kind) {
        Json n = Json{{"node", "Name"}, {"sym", Json{{"kind", kind}, {"name", name}}}};
        return n;
    };
    Json value = lit(0xe9);
    value["type"] = Json{{"kind", "u8"}};
    Json code = value;   // (as the kernel's own read: a byte of code)
    code["type"] = Json{{"kind", "class"}, {"name", "code"}};
    Json wide = named("_KeAcquire", "global");
    wide["type"] = Json{{"kind", "u16"}};
    Json counted = lit(0x3eeb);
    counted["type"] = Json{{"kind", "u16"}};
    const auto assigned = [](const Json& to, const Json& from) { return Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Assign"}, {"target", to}, {"value", from}}}}; };
    const Json place = Json{{"node", "Cast"}, {"type", Json{{"kind", "i32"}}}, {"x", binary("+", named("KiStart", "function"), lit(8))}};
    const std::string text = win16_text(lib, Json::array({assigned(named("KeAcquire", "function"), value), assigned(wide, counted), assigned(named("KiStart", "function"), code), Json{{"node", "Return"}, {"expr", place}}}), {}, {},
                                        cb::translate::ctree::Lane::flat32, &none, &functions);
    const auto has = [&](const char* what) { return text.find(what) != std::string::npos; };
    CB_CHECK_EQ(has("*(uint1 *)KeAcquire = ") && has("*(uint2 *)KeAcquire = ") && has("*(uint1 *)KiStart = ") && has("(int4)KiStart + 8") ? std::string() : text, std::string());
});

// An argument read with the one behind it, as one double: what it is called then is declared nowhere. (GLU32 and OS2 of Windows NT 4 did not compile.)
CB_TEST("translate.native_l2.an_argument_read_with_the_next_is_read_at_its_place", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const Json both = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "_a1"}}}, {"type", Json{{"kind", "f64"}}}};
    const Json word = Json{{"kind", "i32"}};
    const std::string text = win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", binary("<", both, name("a2"))}}}), {{"a1", word}, {"a2", word}}, {}, cb::translate::ctree::Lane::flat32, &none);
    CB_CHECK_EQ(text.find("*(float8 *)&a1 < a2") != std::string::npos ? std::string() : text, std::string());
});

// Three bytes set and read as one number: an array has no value in C, and where it lies was taken for it. (WIN32K's itrp_InnerExecute.)
CB_TEST("translate.native_l2.three_bytes_are_set_and_read_as_a_number", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const std::map<std::string, std::int64_t> sizes;
    const Json bytes = Json{{"kind", "array"}, {"elem", Json{{"kind", "class"}, {"name", "xunknown1"}}}, {"count", 3}};
    const auto named = [&](const char* name) { return Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", name}}}, {"type", bytes}}; };
    const auto local = [&](const char* name) { return Json{{"node", "Local"}, {"sym", Json{{"kind", "local"}, {"name", name}}}, {"type", bytes}}; };
    const auto call = [&](const char* name, const Json& a, const Json& b) {
        return Json{{"node", "Call"}, {"target", Json{{"node", "Name"}, {"sym", Json{{"kind", "function"}, {"name", name}}}}}, {"args", Json::array({a, b})}};
    };
    const auto assigned = [](const Json& to, const Json& from) { return Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Assign"}, {"target", to}, {"value", from}}}}; };
    Json doc = function_doc(Json::array({local("axVar6"), local("axVar7"), assigned(named("axVar6"), call("SUB43", name("a1"), lit(0))), assigned(named("axVar7"), named("axVar6")),
                                         Json{{"node", "Return"}, {"expr", call("CONCAT13", lit(1), named("axVar7"))}}}));
    doc["params"] = Json::array({Json{{"node", "Param"}, {"sym", Json{{"kind", "param"}, {"name", "a1"}}}, {"type", Json{{"kind", "i32"}}}}});
    doc["origin"] = parse(R"({"module":"","va":4096})");
    cb::translate::ctree::Given given;
    given.lane = cb::translate::ctree::Lane::flat32;
    given.called_through = given.imports = &none;
    given.struct_sizes = &sizes;
    const std::string text = lib->function(doc, moved_all(), given, nullptr);
    const auto has = [&](const char* what) { return text.find(what) != std::string::npos; };
    CB_CHECK_EQ(has("codebreaker_set3(axVar6,SUB43(a1,0))") && has("codebreaker_set3(axVar7,(*(uint2 *)axVar6 | (uint4)axVar6[2] << 0x10))") &&
                        has("CONCAT13(1,(*(uint2 *)axVar7 | (uint4)axVar7[2] << 0x10))") ? std::string() : text, std::string());
});

// Four bytes set from four others, each an array in C. (NTVDM's demRenameFCB)
CB_TEST("translate.native_l2.an_array_of_four_bytes_is_copied_as_a_number", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const std::map<std::string, std::int64_t> sizes;
    const Json bytes = Json{{"kind", "array"}, {"elem", Json{{"kind", "class"}, {"name", "xunknown1"}}}, {"count", 4}};
    const auto named = [&](const char* node, const char* name) { return Json{{"node", node}, {"sym", Json{{"kind", "local"}, {"name", name}}}, {"type", bytes}}; };
    const Json copy = Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Assign"}, {"target", named("Name", "a1_00")}, {"value", named("Name", "axVar1")}}}};
    Json doc = function_doc(Json::array({named("Local", "a1_00"), named("Local", "axVar1"), copy, Json{{"node", "Return"}, {"expr", lit(0)}}}));
    doc["origin"] = parse(R"({"module":"","va":4096})");
    cb::translate::ctree::Given given;
    given.lane = cb::translate::ctree::Lane::flat32;
    given.called_through = given.imports = &none;
    given.struct_sizes = &sizes;
    const std::string text = lib->function(doc, moved_all(), given, nullptr);
    CB_CHECK_EQ(text.find("*(int4 *)a1_00 = *(int4 *)axVar1") != std::string::npos ? std::string() : text, std::string());
});

// A structure of four bytes is given half of a wider number: C has no such assignment. (The C library's _winput, in WINCHAT of Windows NT 4.)
CB_TEST("translate.native_l2.a_structure_is_given_part_of_a_number", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const std::map<std::string, std::int64_t> sizes = {{"s_X", 4}};
    const Json held = Json{{"kind", "class"}, {"name", "s_X"}}, pointer = ptr(held, "near"), wide = Json{{"kind", "class"}, {"name", "xunknown8"}};
    const auto named = [&](const char* node, const char* name, const Json& type) { return Json{{"node", node}, {"sym", Json{{"kind", "local"}, {"name", name}}}, {"type", type}}; };
    const Json place = Json{{"node", "Unary"}, {"op", "*"}, {"x", named("Name", "psVar1", pointer)}, {"type", held}};
    const Json set = Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Assign"}, {"target", place}, {"value", named("Name", "xVar2._0_4_", wide)}}}};
    Json doc = function_doc(Json::array({named("Local", "psVar1", pointer), named("Local", "xVar2", wide), set, Json{{"node", "Return"}, {"expr", lit(0)}}}));
    doc["origin"] = parse(R"({"module":"","va":4096})");
    cb::translate::ctree::Given given;
    given.lane = cb::translate::ctree::Lane::flat32;
    given.called_through = given.imports = &none;
    given.struct_sizes = &sizes;
    const std::string text = lib->function(doc, moved_all(), given, nullptr);
    CB_CHECK_EQ(text.find("*(int4 *)&*psVar1 = ") != std::string::npos ? std::string() : text, std::string());
});

// Three bytes of ESP kept with another: an array of 2 GB in the decompiler's words, which the compiler refused. (NTOSKRNL's NtQueryTimer.)
CB_TEST("translate.native_l2.the_stack_pointer_as_a_number_takes_no_array", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const Json bytes = Json{{"kind", "array"}, {"elem", Json{{"kind", "class"}, {"name", "xunknown1"}}}, {"count", 2147483546}};
    const Json sym = Json{{"kind", "local"}, {"name", "axStackY_7ffffffe"}};
    const Json value = Json{{"node", "Cast"}, {"type", Json{{"kind", "u32"}}}, {"x", binary("+", Json{{"node", "Name"}, {"sym", sym}, {"type", bytes}}, lit(0x7fffffb2))}};
    const std::string text = win16_text(lib, Json::array({Json{{"node", "Local"}, {"sym", sym}, {"type", bytes}}, Json{{"node", "Return"}, {"expr", value}}}), {{"a1", Json{{"kind", "i32"}}}}, {},
                                        cb::translate::ctree::Lane::flat32, &none);
    CB_CHECK_EQ(text.find("axStackY") == std::string::npos && text.find("((uint1 *)&a1 + 2147483646) + 0x7fffffb2") != std::string::npos ? std::string() : text, std::string());
});

// An array of pages that nothing names is no local: a frame that keeps the places of the others does without it. (VSQP6's NumtoLetters took 32 KB for 8 bytes.)
CB_TEST("translate.native_l2.an_array_nothing_names_takes_no_stack", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::set<std::string> none;
    const auto array = [](const char* name, int count) {
        return Json{{"node", "Local"}, {"sym", Json{{"kind", "local"}, {"name", name}}}, {"type", Json{{"kind", "array"}, {"elem", Json{{"kind", "class"}, {"name", "char"}}}, {"count", count}}}};
    };
    const auto text = [&](const char* used) {
        const Json take = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", used}}}, {"type", Json{{"kind", "array"}, {"elem", Json{{"kind", "class"}, {"name", "char"}}}, {"count", 8}}}};
        const Json call = Json{{"node", "Call"}, {"target", Json{{"node", "Name"}, {"sym", Json{{"kind", "function"}, {"name", "take"}}}}}, {"args", Json::array({take})}};
        return win16_text(lib, Json::array({array("acStack_8008", 32760), array("acStack_8", 8), Json{{"node", "Return"}, {"expr", call}}}), {}, {}, cb::translate::ctree::Lane::flat32, &none);
    };
    const std::string without = text("acStack_8"), with = text("acStack_8008");
    CB_CHECK_EQ(without.find("acStack_8008") == std::string::npos && without.find("acStack_8") != std::string::npos ? std::string() : without, std::string());
    CB_CHECK_EQ(with.find("acStack_8008[32760]") != std::string::npos || with.find("acStack_8008 [32760]") != std::string::npos ? std::string() : with, std::string());
});

// A float handed to another module's function goes as its four bytes, one of an array too, though the operation that reads it does not say that it is a float.
// (Windows NT 4's SSPIPES: `glNormal3f(.., v[1])` gave eight bytes.)
CB_TEST("translate.native_l2.a_float_of_an_array_is_handed_on_as_its_bits", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json single = Json{{"kind", "class"}, {"name", "float4"}}, plain = Json{{"kind", "class"}, {"name", "xunknown4"}};
    const std::set<std::string> imports = {"glNormal3f"};
    const auto text = [&](const Json& held) {
        const Json array = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "v"}}}, {"type", Json{{"kind", "array"}, {"elem", held}, {"count", 4}}}};
        const Json one = Json{{"node", "Index"}, {"arr", array}, {"index", lit(1)}, {"type", plain}};
        const Json call = Json{{"node", "Call"}, {"target", Json{{"node", "Name"}, {"sym", Json{{"kind", "function"}, {"name", "glNormal3f"}}}}}, {"args", Json::array({one})}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", call}}}), {{"v", ptr(held, "flat")}}, {}, cb::translate::ctree::Lane::flat32, &imports);
    };
    const std::string floats = text(single), words = text(plain);
    CB_CHECK_EQ(floats.find("glNormal3f(*(uint4 *)&v[1])") != std::string::npos ? std::string() : floats, std::string());
    CB_CHECK_EQ(words.find("glNormal3f(v[1])") != std::string::npos ? std::string() : words, std::string());
});

// 16 bits: a function defined with its parameters' types behind its heading takes a float as a double. Such a parameter is a uint4, each call gives the bits, and
// the decompiler's words that work on the number are given the number. (OLE2DISP's VarI2FromR4)
CB_TEST("translate.native_l2.a_float_of_16_bit_code_is_handed_on_as_its_bits", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json single = Json{{"kind", "class"}, {"name", "float4"}};
    const auto text = [&](const char* callee) {
        const Json given = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "value"}}}, {"type", single}};
        const Json call = Json{{"node", "Call"}, {"target", Json{{"node", "Name"}, {"sym", Json{{"kind", "function"}, {"name", callee}}}}}, {"args", Json::array({given})}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", call}}}), {{"value", single}});
    };
    const std::string handed = text("take"), rounded = text("ROUND");
    CB_CHECK_EQ(handed.find("uint4 value;") != std::string::npos && handed.find("take(value)") != std::string::npos ? std::string() : handed, std::string());
    CB_CHECK_EQ(rounded.find("uint4 value;") != std::string::npos && rounded.find("ROUND((*(float4 *)&value))") != std::string::npos ? std::string() : rounded, std::string());
});

// 16 bits: the same bits as another type, which a cast would make another number of. (OLE2DISP's VarI2FromR8 joins its four words to a double)
CB_TEST("translate.native_l2.the_bits_of_a_double_in_16_bit_code_go_through_a_helper", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json real = Json{{"kind", "f64"}}, bits = Json{{"kind", "u64"}};
    const auto text = [&](const Json& from, const Json& to) {
        const Json given = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "value"}}}, {"type", from}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", Json{{"node", "Cast"}, {"conv", "bitcast"}, {"type", to}, {"x", given}}}}}), {{"value", from}});
    };
    const std::string made = text(bits, real), cut = text(real, bits);
    CB_CHECK_EQ(made.find("return codebreaker_float8(value)") != std::string::npos ? std::string() : made, std::string());
    CB_CHECK_EQ(cut.find("return codebreaker_bits8(value)") != std::string::npos ? std::string() : cut, std::string());
});

// An array of far pointers is declared as one, and half of a variable in the function's own code segment is read through a far address: TAPI's TAPIREQUESTDROP
// stored through DS what belongs in its allocator's segment, and its 20:3DC8 took a text's segment from DS.
CB_TEST("translate.native_l2.far_pointers_in_an_array_and_halves_beside_the_code_stay_far", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json word = Json{{"kind", "i16"}};
    const auto array_of = [&](const char* space) {
        const Json elem = ptr(word, space), type = Json{{"kind", "array"}, {"elem", elem}, {"count", 2}}, sym = Json{{"kind", "local"}, {"name", "apiStack_a"}};
        const Json first = Json{{"node", "Index"}, {"type", elem}, {"arr", Json{{"node", "Name"}, {"sym", sym}, {"type", type}}}, {"index", lit(0)}};
        return win16_text(lib, Json::array({Json{{"node", "Local"}, {"sym", sym}, {"type", type}}, Json{{"node", "Return"}, {"expr", Json{{"node", "Unary"}, {"op", "*"}, {"type", word}, {"x", first}}}}}), {});
    };
    const std::string far = array_of("far"), near = array_of("near");
    CB_CHECK_EQ(far.find("int2 __far *apiStack_a [2];") != std::string::npos ? std::string() : far, std::string());
    CB_CHECK_EQ(near.find("int2 *apiStack_a [2];") != std::string::npos ? std::string() : near, std::string());
    const auto half_of = [&](const char* variable) {
        const Json whole = Json{{"node", "Name"}, {"sym", Json{{"kind", "global"}, {"name", variable}}}, {"type", Json{{"kind", "class"}, {"name", "xunknown4"}}}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", Json{{"node", "Select"}, {"obj", whole}, {"sym", Json{{"kind", "field"}, {"name", "_2_2_"}}}, {"type", Json{{"kind", "u16"}}}}}}}), {});
    };
    const std::string own = half_of("xRam1018000c"), other = half_of("xRam10b8000c");   // (win16_text's functions are in segment 1018)
    CB_CHECK_EQ(own.find("(*(uint2 __far *)((char __far *)&") != std::string::npos ? std::string() : own, std::string());
    CB_CHECK_EQ(other.find("(*(uint2 *)((char *)&") != std::string::npos ? std::string() : other, std::string());
});

// Locals that share bytes, and a place of the frame no local begins at: each at its own place in `_f`. (Windows NT 4's SKDLL and FASTFAT did not compile.)
CB_TEST("translate.native_l2.locals_that_share_bytes_keep_their_places_in_the_frame", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const auto named = [](const char* name) { return Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", name}}}, {"type", Json{{"kind", "i32"}}}}; };
    const auto address = [](const Json& x) { return Json{{"node", "Unary"}, {"op", "&"}, {"x", x}}; };
    const std::set<std::string> none;
    const auto text = [&](const char* place, const std::set<std::string>& locals) {
        const Json call = Json{{"node", "Call"}, {"target", named("take")}, {"args", Json::array({address(named(place)), named(locals.begin()->c_str())})}};
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", call}}}), {}, locals, cb::translate::ctree::Lane::flat32, &none);
    };
    const std::string over = text("xStack_8", {"xStack_6", "xStack_8"});   // (the last two bytes of one are the first two of the other)
    CB_CHECK_EQ(over.find("union {") != std::string::npos && over.find("uint1 _whole[8]; }; } _f;") != std::string::npos && over.find("uint1 _gap_1_6[2]; xunknown4 xStack_6;") != std::string::npos
                    ? std::string() : over, std::string());
    const std::string below = text("stack0xffffffdc", {"xStack_8"});
    CB_CHECK_EQ(below.find("uint1 lowStack_24[1];") != std::string::npos && below.find("stack0x") == std::string::npos ? std::string() : below, std::string());
    const std::string given = text("stack0xffffffdc", {"in_stack_ffffffdc", "xStack_8"});   // (FASTFAT's FatFastLock: the place is there, read before it is written)
    CB_CHECK_EQ(given.find("xunknown4 in_stack_ffffffdc;") != std::string::npos && given.find("lowStack") == std::string::npos && given.find("stack0x") == std::string::npos ? std::string() : given, std::string());
});

// A pointer's own segment with a place worked out from it, cast to a word: the pointer that far on. NETDI's 17:06CE lost the segment, and DS took its place.
CB_TEST("translate.native_l2.a_place_past_a_far_pointer_keeps_its_segment", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json byte = Json{{"kind", "class"}, {"name", "xunknown1"}}, word = Json{{"kind", "i16"}};
    const Json a3 = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a3"}}}, {"type", ptr(byte, "far")}};
    const Json segment = Json{{"node", "Select"}, {"obj", a3}, {"sym", Json{{"kind", "field"}, {"name", "_2_2_"}}}, {"type", word}};
    Json sum = binary("+", Json{{"node", "Cast"}, {"type", ptr(byte, "far")}, {"x", a3}}, lit(8));
    sum["type"] = ptr(byte, "far");
    const Json place = Json{{"node", "Call"}, {"type", ptr(Json{{"kind", "void"}}, "far")}, {"target", name("MK_FP")},
                            {"args", Json::array({segment, Json{{"node", "Cast"}, {"type", word}, {"x", Json{{"node", "Paren"}, {"x", sum}}}}})}};
    const Json call = Json{{"node", "Call"}, {"target", name("SETUPX_381")}, {"args", Json::array({place})}};
    const std::string text = win16_text(lib, Json::array({Json{{"node", "ExprStmt"}, {"expr", call}}}), {{"a3", ptr(byte, "far")}});
    CB_CHECK(text.find("a3 + 8") != std::string::npos);
    CB_CHECK(text.find("(int2)") == std::string::npos);

    // the same of the pointer itself, cast to a word, a near code pointer and a word again (MNMSHCO's 3:0ED6)
    const Json code = ptr(Json{{"kind", "fn"}}, "far"), near_code = ptr(Json{{"kind", "fn"}}, "near");
    const Json pc = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a3"}}}, {"type", code}};
    const Json high = Json{{"node", "Select"}, {"obj", pc}, {"sym", Json{{"kind", "field"}, {"name", "_2_2_"}}}, {"type", word}};
    const Json near_place = Json{{"node", "Cast"}, {"type", word}, {"x", Json{{"node", "Cast"}, {"type", near_code}, {"x", Json{{"node", "Cast"}, {"type", word}, {"x", pc}}}}}};
    const Json whole = Json{{"node", "Call"}, {"type", ptr(Json{{"kind", "void"}}, "far")}, {"target", name("MK_FP")}, {"args", Json::array({high, near_place})}};
    const Json hook = Json{{"node", "Call"}, {"target", name("USER_403")}, {"args", Json::array({whole})}};
    const std::string unhook = win16_text(lib, Json::array({Json{{"node", "ExprStmt"}, {"expr", hook}}}), {{"a3", code}});
    CB_CHECK(unhook.find("(int2)") == std::string::npos);
    CB_CHECK(unhook.find("(uint1 __far *)a3") != std::string::npos);

    // ... and of the bytes past it, cast to near bytes behind parentheses (WINFILE's 11:0430)
    const Json bytes = Json{{"node", "Cast"}, {"type", ptr(byte, "near")}, {"x", Json{{"node", "Paren"}, {"x", Json{{"node", "Cast"}, {"type", ptr(word, "near")}, {"x", pc}}}}}};
    const Json past = Json{{"node", "Binary"}, {"op", "+"}, {"type", ptr(byte, "near")}, {"left", bytes}, {"right", Json{{"node", "Lit"}, {"type", word}, {"text", "0xe"}, {"value", 14}}}};
    const Json there = Json{{"node", "Call"}, {"type", ptr(byte, "far")}, {"target", name("MK_FP")}, {"args", Json::array({high, past})}};
    const std::string stored = win16_text(lib, Json::array({Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Call"}, {"target", name("USER_403")}, {"args", Json::array({there})}}}}}), {{"a3", code}});
    CB_CHECK(stored.find("0xe") != std::string::npos);
    CB_CHECK(stored.find("(uint1 *)") == std::string::npos);

    // ... and with an index beside it (WAVIFILE's 1:99A0), compared with a word (MNMFT_'s 5:052E)
    const Json index = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "a1"}}}, {"type", word}};
    const Json indexed = Json{{"node", "Binary"}, {"op", "+"}, {"type", ptr(byte, "near")}, {"left", past}, {"right", index}};
    const Json read = Json{{"node", "Unary"}, {"op", "*"}, {"type", word}, {"x", Json{{"node", "Cast"}, {"type", ptr(word, "far")}, {"x", Json{{"node", "Call"}, {"type", ptr(byte, "far")}, {"target", name("MK_FP")}, {"args", Json::array({high, indexed})}}}}}};
    Json compared = binary("==", read, index);
    const std::string equal = win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", compared}}}), {{"a1", word}, {"a3", code}});
    CB_CHECK(equal.find("0xe + a1") != std::string::npos);
    CB_CHECK(equal.find("(uint1 *)") == std::string::npos);
    CB_CHECK(equal.find("(int2)") == std::string::npos);

    // a place whose way from the pointer has something else in it keeps the segment and the offset it has
    const Json product = Json{{"node", "Binary"}, {"op", "+"}, {"type", word}, {"left", Json{{"node", "Paren"}, {"x", Json{{"node", "Cast"}, {"type", Json{{"kind", "u8"}}}, {"x", pc}}}}}, {"right", lit(3)}};
    const Json odd = Json{{"node", "Call"}, {"type", ptr(byte, "far")}, {"target", name("MK_FP")}, {"args", Json::array({high, product})}};
    const std::string kept = win16_text(lib, Json::array({Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Call"}, {"target", name("USER_403")}, {"args", Json::array({odd})}}}}}), {{"a3", code}});
    CB_CHECK(kept.find("MK_FP(") != std::string::npos);
});

// The pointer itself may lie in an array of the frame (MNMSHCO's 7:2C26): it has no name of its own then, and its segment is read where it lies.
CB_TEST("translate.native_l2.the_segment_of_a_pointer_in_the_frame_is_read_where_it_lies", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json byte = Json{{"kind", "class"}, {"name", "xunknown1"}}, word = Json{{"kind", "i16"}}, far_bytes = ptr(byte, "far");
    const auto local = [](const char* id, const Json& type, const char* node) {
        return Json{{"node", node}, {"sym", Json{{"kind", "local"}, {"name", id}}}, {"type", type}};
    };
    const auto call = [](const char* function, const Json& argument) {
        return Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Call"}, {"target", name(function)}, {"args", Json::array({argument})}}}};
    };
    const Json pointer = local("pxStack_6", far_bytes, "Name"), buffer = local("axStack_12", ptr(byte, "near"), "Name");
    const Json high = Json{{"node", "Select"}, {"obj", pointer}, {"sym", Json{{"kind", "field"}, {"name", "_2_2_"}}}, {"type", word}};
    const Json past = Json{{"node", "Binary"}, {"op", "+"}, {"type", ptr(byte, "near")}, {"left", Json{{"node", "Cast"}, {"type", ptr(byte, "near")}, {"x", pointer}}}, {"right", lit(22)}};
    const Json place = Json{{"node", "Call"}, {"type", far_bytes}, {"target", name("MK_FP")}, {"args", Json::array({high, past})}};
    const std::string text = win16_text(lib, Json::array({local("axStack_12", Json{{"kind", "array"}, {"count", 16}, {"elem", byte}}, "Local"), local("pxStack_6", far_bytes, "Local"),
                                                          call("GDI_1", buffer), call("USER_403", place)}), {});
    CB_CHECK_EQ(text.find("pxStack_6") == std::string::npos && text.find("axStack_12 + 0xc)) + 2))") != std::string::npos ? std::string() : text, std::string());
});

CB_TEST("translate.native_l2.a_step_from_a_global_pointer_is_counted_in_what_it_points_at", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const auto step = [&](const Json& to) {
        const Json p = Json{{"node", "Name"}, {"sym", Json{{"kind", "global"}, {"name", "piRam10f8029c"}}}, {"type", ptr(to, "near")}};
        Json sum = binary("+", p, lit(-4));
        sum["type"] = ptr(to, "near");
        return win16_text(lib, Json::array({Json{{"node", "Return"}, {"expr", sum}}}), {});
    };
    CB_CHECK(step(Json{{"kind", "i16"}}).find("(uint1 *)piRam10f8029c") == std::string::npos);   // (USER's 5:0A6E: 8 bytes back, not 4)
    CB_CHECK(step(Json{{"kind", "i16"}}).find("piRam10f8029c + -4") != std::string::npos);
    CB_CHECK(step(Json{{"kind", "class"}, {"name", "xunknown1"}}).find("(uint1 *)piRam10f8029c + -4") != std::string::npos);
});

CB_TEST("translate.native_l2.a_store_through_joined_words_is_as_wide_as_it_was", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const auto store = [&](const Json& type) {
        const Json a = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "_a1"}}}, {"type", ptr(type, "far")}};
        const Json set = Json{{"node", "Assign"}, {"target", Json{{"node", "Unary"}, {"op", "*"}, {"x", a}}}, {"value", lit(5)}};
        return win16_text(lib, Json::array({Json{{"node", "ExprStmt"}, {"expr", set}}}), {{"a1", Json{{"kind", "i16"}}}, {"a2", Json{{"kind", "i16"}}}});
    };
    CB_CHECK(store(Json{{"kind", "class"}, {"name", "xunknown4"}}).find("*(*(uint4 __far * *)&a1)") != std::string::npos);   // (MMSYSTEM's 3:0476)
    CB_CHECK(store(Json{{"kind", "i16"}}).find("*(*(int2 __far * *)&a1)") != std::string::npos);
});

CB_TEST("translate.native_l2.passes_moved_onto_the_tree", [] {
    // c_text's far and near-call passes done on the tree: a four-byte pointer is written __far where it is declared and in the
    // cast assigned to it; a call through a word is near
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json word = Json{{"node", "Unary"}, {"op", "*"}, {"x", Json{{"node", "Cast"}, {"type", ptr(Json{{"kind", "class"}, {"name", "xunknown2"}}, "near")}, {"x", lit(0x18)}}}};
    const Json call = Json{{"node", "Call"},
                           {"target", Json{{"node", "Unary"}, {"op", "*"},
                                           {"x", Json{{"node", "Cast"}, {"type", Json{{"kind", "fnptr"}, {"space", "far"}, {"fn", Json{{"kind", "fn"}}}}}, {"x", word}}}}},
                           {"args", Json::array()}};
    const Json p = Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", "p"}}}, {"type", ptr(Json{{"kind", "i16"}})}};
    const Json q = Json{{"node", "Name"}, {"sym", Json{{"kind", "param"}, {"name", "q"}}}, {"type", ptr(Json{{"kind", "void"}})}};
    const Json set_p = Json{{"node", "Assign"}, {"target", p}, {"value", Json{{"node", "Cast"}, {"type", ptr(Json{{"kind", "i16"}}, "near")}, {"x", q}}}};
    const Json set_data = Json{{"node", "Assign"}, {"target", p}, {"value", Json{{"node", "Cast"}, {"type", ptr(Json{{"kind", "i16"}}, "near")}, {"x", lit(0x40)}}}};
    Json doc = parse(R"({"node":"MethodDecl","name":"f","kind":"function","ret":{"kind":"void"},"origin":{"module":"","segment":1,"offset":0}})");
    doc["params"] = Json::array({Json{{"node", "Param"}, {"sym", Json{{"kind", "param"}, {"name", "q"}}}, {"type", ptr(Json{{"kind", "void"}})}}});
    doc["body"] = Json::array({Json{{"node", "Local"}, {"sym", Json{{"kind", "local"}, {"name", "p"}}}, {"type", ptr(Json{{"kind", "i16"}})}},
                               Json{{"node", "ExprStmt"}, {"expr", set_p}}, Json{{"node", "ExprStmt"}, {"expr", set_data}},
                               Json{{"node", "ExprStmt"}, {"expr", call}}});
    const std::string plain = lib->function(doc);
    const std::string moved = lib->function(doc, moved_all());
    CB_CHECK(plain.find("__far") == std::string::npos && plain.find("__near") == std::string::npos);   // (as the decompiler prints it)
    CB_CHECK(moved.find("void __far *q") != std::string::npos);
    CB_CHECK(moved.find("  int2 __far *p;") != std::string::npos);
    CB_CHECK(moved.find("p = (int2 __far *)q;") != std::string::npos);
    // (a data address: DS and it)
    CB_CHECK(moved.find("p = (int2 __far *)MK_FP(codebreaker_ds(), 0x40);") != std::string::npos);
    CB_CHECK(moved.find("(*(code __near *)*(xunknown2 *)0x18)();") != std::string::npos);
    // the notes' far set, when given, rules
    const std::string only_p = lib->function(doc, moved_all(), std::set<std::string>{"p"});
    CB_CHECK(only_p.find("void *q") != std::string::npos);
    // a 32-bit function: no segments, nothing moves
    Json flat = doc;
    flat["origin"] = parse(R"({"module":"","va":4198400})");
    CB_CHECK(lib->function(flat, moved_all()).find("__far") == std::string::npos);
});

CB_TEST("translate.native_l2.facts_come_back", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json doc = function_doc(Json::array({Json{{"node", "Return"}, {"expr", lit(0)}}}));
    const cb::translate::ctree::Given given;
    cb::translate::ctree::Left left;
    const std::string text = lib->function(doc, {}, given, &left);
    CB_CHECK(text.starts_with("int2"));
    CB_CHECK(left.declared.has_value());   // (what it declared the function as)
    // asked for again: the same text
    CB_CHECK_EQ(lib->function(doc, {}, given, nullptr), text);
});

CB_TEST("translate.native_l2.declines_and_errors", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    // a node the back end has no C for is a decline the caller catches, not a failure
    const Json lambda = parse(R"({"node":"Lambda","params":[],"body":{"node":"Lit","value":1}})");
    bool declined = false;
    try {
        (void)lib->expr(lambda);
    } catch (const nl::Declined& e) {
        declined = true;
        CB_CHECK_EQ(e.type(), std::string("Decline"));
    }
    CB_CHECK(declined);
    // a document with no "node": the library's own word for it
    bool failed = false;
    try {
        (void)lib->expr(parse(R"({"line":1})"));
    } catch (const nl::LibraryError& e) {
        failed = true;
        CB_CHECK(!e.type().empty());
    }
    CB_CHECK(failed);
    // a stand-in refuses what it does not answer
    CB_CHECK_THROWS_AS(nl::LibraryError, nl::Library(std::make_shared<nl::StandIn>()).signature(lambda));
});

CB_TEST("translate.native_l2.small_entries", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    // the arguments a 32-bit definition takes (none known for a __cdecl one)
    CB_CHECK_EQ(lib->takes32("int4 CopyLZFile(int4 a1,int4 a2)").value_or(-1), std::int64_t(2));
    CB_CHECK_EQ(lib->takes32("int4 f(void)").value_or(-1), std::int64_t(0));
    CB_CHECK(!lib->takes32("int4 __cdecl LZDone(void)"));
    // the words an argument takes on the stack
    CB_CHECK_EQ(lib->argument_words("(uint4)x", Json::object()).value_or(-1), std::int64_t(2));
    CB_CHECK_EQ(lib->argument_words("&x", Json::object()).value_or(-1), std::int64_t(1));
    // the arguments of a call as written
    const nl::ArgumentList args = lib->arguments_at("*MK_FP(iVar2,piVar1 + 1)", 6);
    CB_CHECK((args.arguments == std::vector<std::string>{"iVar2", "piVar1 + 1"}));
    CB_CHECK_EQ(args.end, std::int64_t(24));
});

CB_TEST("translate.native_l2.round_trip_as_the_typed_tree_does", [] {
    // The library's reader and writer and the typed tree's agree on what a document says: through each, the same document.
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json docs = parse(R"([
      {"node":"MethodDecl","name":"sub_1_0000","kind":"function","origin":{"module":"m.dll","segment":1,"offset":0},
       "sym":{"kind":"function","name":"sub_1_0000","static":true,"type":{"kind":"fn","conv":"stdcall","distance":"far","pops":4,
         "params":[{"name":"a1","type":{"kind":"ptr","space":"far","to":{"kind":"u8"}},"at":{"stack":6}}],
         "result":{"type":{"kind":"i16"},"at":{"reg":"AX"}}}},
       "ret":{"kind":"i16"},"mods":["__stdcall16far"],
       "params":[{"node":"Param","sym":{"kind":"param","name":"a1"},"type":{"kind":"ptr","space":"far","to":{"kind":"u8"}}}],
       "body":[{"node":"Local","sym":{"kind":"local","name":"axStack_c"},"type":{"kind":"array","count":8,"elem":{"kind":"class","name":"xunknown1"}}},
               {"node":"If","cond":{"node":"Binary","op":"==","signed":true,"left":{"node":"Name","sym":{"kind":"param","name":"a1"}},
                 "right":{"node":"Lit","value":0,"text":"0x0"}},"then":{"node":"Goto","label":"LAB_1"}},
               {"node":"Labeled","label":"LAB_1","body":[]},
               {"node":"Return","expr":{"node":"Lit","value":1.5}}],
       "comments":["WARNING: a note"]},
      {"node":"Unit","path":"a.c","lang":"c","types":[{"node":"ClassDecl","name":"S","kind":"struct",
         "layout":{"kind":"record","size":8,"name":"S","fields":[{"name":"a","offset":0,"type":{"kind":"i32"}}]},"members":[]}]},
      {"node":"Module","units":[{"node":"MachineFragment","name":"g","syntax":"wasm","asm":"ret"}]},
      {"node":"Lit","value":"it's \u00e9 \ud83d\ude00"}
    ])");
    for (const Json& doc : docs) {
        const std::string through_library = lib->roundtrip_text(doc);
        cb::Arena arena;
        const Json through_tree = cb::translate::l2::to_json(*cb::translate::l2::from_json(arena, doc));
        CB_CHECK(normalised(Json::parse(through_library)) == normalised(through_tree));
    }
});

// The types of two documents that say the same are one object (a program's functions name the same few types over and over), and two that differ are not.
CB_TEST("translate.l2.documents_share_their_types", [] {
    cb::Arena one, two;
    const auto type = [](cb::Arena& arena, const char* kind) {
        return cb::translate::l2::from_json(arena, parse((std::string(R"({"node":"Lit","value":1,"type":{"kind":"ptr","space":"far","to":{"kind":")") + kind + R"("}}})").c_str()))->type;
    };
    const auto a = type(one, "i32"), b = type(two, "i32"), c = type(two, "u8");
    CB_CHECK(a.get() != nullptr && a.get() == b.get());
    CB_CHECK(!(a == c));
});

CB_TEST("translate.native_l2.schema_check", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::string schema = cb::fs::read_text(cb::testing::data_path("../config/translate/l2.schema.json"));
    const nl::Validation ok = lib->validate(parse(R"({"node":"Return","expr":{"node":"Lit","type":{"kind":"i32"},"value":1}})"), schema);
    CB_CHECK(ok.valid);
    // a node the schema does not know, a slot it does not have, a type of a kind it has not
    CB_CHECK(!lib->validate(parse(R"({"node":"Flux"})"), schema).valid);
    const nl::Validation extra = lib->validate(parse(R"({"node":"Lit","value":1,"junk":true})"), schema);
    CB_CHECK(!extra.valid);
    CB_CHECK(!extra.why.empty());
    CB_CHECK(!lib->validate(parse(R"({"node":"Lit","type":{"kind":"quantum"},"value":1})"), schema).valid);
    // told the schema once, asked again
    CB_CHECK(lib->validate(parse(R"({"node":"Break"})"), schema).valid);
});

CB_TEST("translate.native_l2.module_entries", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    // a Module: its functions as C (one that is still text is a comment saying so), and what stayed assembly
    const Json fn = function_doc(Json::array({Json{{"node", "Return"}, {"expr", lit(0)}}}));
    const Json doc = Json{{"node", "Module"},
                          {"units", Json::array({fn, parse(R"({"node":"MachineFragment","name":"g","syntax":"masm","asm":"mov ax, 1"})"),
                                                 parse(R"({"node":"MethodDecl","name":"h","kind":"function","text":"int h(void) { return 1; }"})")})}};
    const nl::ModuleText module = lib->module(doc, {});
    CB_CHECK(module.text.find("int2 f(void)") != std::string::npos);
    CB_CHECK(module.text.find("  return 0;") != std::string::npos);
    CB_CHECK(module.text.find("/* g: kept as its instructions") != std::string::npos);
    CB_CHECK(module.text.find("/* h: not in L2") != std::string::npos);
    CB_CHECK_EQ(module.assembly.size(), std::size_t(1));
    CB_CHECK_EQ(module.assembly.at("g"), std::string("mov ax, 1"));
    // a fragment as the C of its module holds it
    CB_CHECK_EQ(lib->fragment(parse(R"({"node":"MachineFragment","name":"g","syntax":"masm","asm":"mov ax, 1"})")),
                std::string("/* g: kept as its instructions --  */\n"));
});

// A far address kept in four bytes, stored through with nothing to say what it points to: as wide as what is stored (COMMCTRL's 6:2404 keeps a new item's parent,
// and wrote one byte of its four).
CB_TEST("translate.native_l2.a_store_through_four_bytes_is_as_wide_as_what_is_stored", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const auto stored = [&](const std::string& type) {
        std::string doc = R"({"node":"MethodDecl","name":"f","kind":"function","origin":{"module":"m.dll","segment":1,"offset":0},"mods":["__cdecl16far"],
          "ret":{"kind":"void"},"params":[],"body":[
            {"node":"Local","sym":{"kind":"local","name":"xStack_a"},"type":{"kind":"class","name":"xunknown4"}},
            {"node":"Local","sym":{"kind":"local","name":"xStack_e"},"type":TYPE},
            {"node":"ExprStmt","expr":{"node":"Assign","op":"","target":{"node":"Name","sym":{"kind":"local","name":"xStack_a"},"type":{"kind":"class","name":"xunknown4"}},
              "value":{"node":"Call","target":{"node":"Name","sym":{"kind":"function","name":"g"}},"args":[]}}},
            {"node":"ExprStmt","expr":{"node":"Assign","op":"","target":{"node":"Unary","op":"*","x":{"node":"Name","sym":{"kind":"local","name":"xStack_a"},
              "type":{"kind":"class","name":"xunknown4"}}},"value":{"node":"Name","sym":{"kind":"local","name":"xStack_e"},"type":TYPE}}}]})";
        for (std::size_t at = 0; (at = doc.find("TYPE", at)) != std::string::npos;) doc.replace(at, 4, type);
        cb::translate::ctree::Given given;
        given.lane = cb::translate::ctree::Lane::win16;
        given.selector = 0x1018;
        return lib->function(parse(doc.c_str()), moved_all(), given, nullptr);
    };
    const auto told = [](const std::string& text, std::string_view what) { return text.find(what) != std::string::npos ? std::string() : text; };
    CB_CHECK_EQ(told(stored(R"({"kind":"i32"})"), "int4 __far *"), std::string());
    CB_CHECK_EQ(told(stored(R"({"kind":"i16"})"), "int2 __far *"), std::string());
    CB_CHECK_EQ(told(stored(R"({"kind":"class","name":"xunknown1"})"), "xunknown1 __far *"), std::string());
});

// A near pointer and a segment kept in two globals, stored through: as wide as what the pointer points to (MNMSHCO's 7:6FD2 wrote one byte of four).
CB_TEST("translate.native_l2.a_store_through_a_pointer_in_a_global_is_as_wide_as_it_says", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json fn = parse(R"({"node":"MethodDecl","name":"f","kind":"function","origin":{"module":"m.dll","segment":1,"offset":0},"mods":["__cdecl16far"],
      "ret":{"kind":"void"},"params":[],"body":[
        {"node":"ExprStmt","expr":{"node":"Assign","op":"","target":{"node":"Unary","op":"*","x":{"node":"Call","target":{"node":"Name","sym":{"kind":"function","name":"MK_FP"}},"args":[
          {"node":"Name","sym":{"kind":"global","name":"iRam10b8635c"},"type":{"kind":"i16"}},
          {"node":"Name","sym":{"kind":"global","name":"pxRam10b8635a"},"type":{"kind":"ptr","space":"near","to":{"kind":"class","name":"xunknown4"}}}]}},
          "value":{"node":"Name","sym":{"kind":"global","name":"xRam10b86350"},"type":{"kind":"class","name":"xunknown4"}}}}]})");
    cb::translate::ctree::Given given;
    given.lane = cb::translate::ctree::Lane::win16;
    given.selector = 0x1018;
    const std::string text = lib->function(fn, moved_all(), given, nullptr);
    CB_CHECK_EQ(text.find("*((xunknown4 __far *)MK_FP(") != std::string::npos ? std::string() : text, std::string());
});

// The address of a structure's word and an index from it, read and stored through a segment: a word, as without the index (WDSKMAINT's 4:4126 compared one
// byte with -1).
CB_TEST("translate.native_l2.a_place_counted_from_a_fields_address_is_as_wide_as_the_field", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json word = parse(R"({"kind":"class","name":"xunknown2"})"), number = parse(R"({"kind":"i16"})"), name_word = parse(R"({"kind":"ptr","space":"near","to":{"kind":"class","name":"xunknown2"}})");
    const Json record = parse(R"({"kind":"ptr","space":"near","to":{"kind":"class","name":"s_4126"}})");
    const auto local = [](const char* name, const Json& type) { return Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", name}}}, {"type", type}}; };
    const auto declared = [](const char* name, const Json& type) { return Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", name}}}, {"type", type}}; };
    const Json field = Json{{"node", "Unary"}, {"op", "&"}, {"type", name_word},
                            {"x", {{"node", "Select"}, {"obj", {{"node", "Unary"}, {"op", "*"}, {"type", record.at("to")}, {"x", local("psVar14", record)}}}, {"sym", {{"kind", "field"}, {"name", "f_e"}}}, {"type", word}}}};
    const Json indexed = Json{{"node", "Binary"}, {"op", "+"}, {"type", name_word}, {"left", field}, {"right", local("uVar13", number)}};
    const auto text_of = [&](const Json& offset) {
        const Json call = Json{{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}}}}},
                               {"args", Json::array({local("iStack_1c", number), offset})}};
        const Json place = Json{{"node", "Unary"}, {"op", "*"}, {"type", word}, {"x", call}};
        const Json store = Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"op", ""}, {"target", place}, {"value", {{"node", "Lit"}, {"value", 0}, {"type", number}}}}}};
        const Json fn = Json{{"node", "MethodDecl"}, {"name", "f"}, {"kind", "function"}, {"origin", {{"module", "m.dll"}, {"segment", 4}, {"offset", 0}}},
                             {"mods", Json::array({"__cdecl16far"})}, {"ret", {{"kind", "void"}}}, {"params", Json::array()},
                             {"body", Json::array({declared("psVar14", record), declared("uVar13", number), declared("iStack_1c", number), store})}};
        cb::translate::ctree::Given given;
        given.lane = cb::translate::ctree::Lane::win16;
        given.selector = 0x1018;
        return lib->function(fn, moved_all(), given, nullptr);
    };
    const auto told = [](const std::string& text) { return text.find("*((xunknown2 __far *)MK_FP(") != std::string::npos ? std::string() : text; };
    CB_CHECK_EQ(told(text_of(field)), std::string());
    CB_CHECK_EQ(told(text_of(indexed)), std::string());
});

// A place in a 16-bit function's frame, given with SS after it: the compiler makes the address of a local a far one, and a callee without a prototype got three
// words (NETDI's 23:0000).
CB_TEST("translate.native_l2.a_locals_address_with_its_segment_after_it_is_one_word", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json fn = parse(R"({"node":"MethodDecl","name":"f","kind":"function","origin":{"module":"m.dll","segment":1,"offset":0},"mods":["__cdecl16far"],
      "ret":{"kind":"void"},"params":[],"body":[
        {"node":"Local","sym":{"kind":"local","name":"axStack_12"},"type":{"kind":"array","count":16,"elem":{"kind":"class","name":"xunknown1"}}},
        {"node":"Local","sym":{"kind":"local","name":"iStack_4"},"type":{"kind":"i16"}},
        {"node":"Local","sym":{"kind":"local","name":"unaff_SS"},"type":{"kind":"class","name":"xunknown2"}},
        {"node":"ExprStmt","expr":{"node":"Call","target":{"node":"Name","sym":{"kind":"function","name":"g"}},"args":[
          {"node":"Name","sym":{"kind":"local","name":"axStack_12"},"type":{"kind":"ptr","space":"near","to":{"kind":"class","name":"xunknown1"}}},
          {"node":"Name","sym":{"kind":"local","name":"unaff_SS"}}]}},
        {"node":"ExprStmt","expr":{"node":"Call","target":{"node":"Name","sym":{"kind":"function","name":"g"}},"args":[
          {"node":"Unary","op":"&","x":{"node":"Name","sym":{"kind":"local","name":"iStack_4"},"type":{"kind":"i16"}}},
          {"node":"Lit","value":3}]}},
        {"node":"ExprStmt","expr":{"node":"Call","target":{"node":"Name","sym":{"kind":"function","name":"g"}},"args":[
          {"node":"Unary","op":"&","x":{"node":"Name","sym":{"kind":"local","name":"iStack_4"},"type":{"kind":"i16"}}},
          {"node":"Name","sym":{"kind":"local","name":"unaff_SS"}}]}}]})");
    cb::translate::ctree::Given given;
    given.lane = cb::translate::ctree::Lane::win16;
    given.selector = 0x1018;
    const std::string text = lib->function(fn, moved_all(), given, nullptr);
    const auto has = [&](std::string_view what) { return text.find(what) != std::string::npos; };
    CB_CHECK_EQ(has("g((int2)axStack_12,unaff_SS)") && has("g((int2)&(*(int2 *)") && has("  g(&(*(int2 *)") ? std::string() : text, std::string());
});

// An offset compared with a place's, its segment compared beside it: a near pointer is made a far one of DS, and the two were never the same (NetMeeting's MNMFT).
CB_TEST("translate.native_l2.the_offset_of_a_far_place_is_compared_as_a_number", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const Json fn = parse(R"({"node":"MethodDecl","name":"f","kind":"function","origin":{"module":"m.dll","segment":1,"offset":0},"mods":["__cdecl16far"],
      "ret":{"kind":"void"},
      "params":[{"node":"Param","sym":{"kind":"param","name":"p"},"type":{"kind":"ptr","space":"far","to":{"kind":"class","name":"S"}}}],"body":[
        {"node":"Local","sym":{"kind":"local","name":"puVar3"},"type":{"kind":"ptr","space":"near","to":{"kind":"u16"}}},
        {"node":"If","cond":{"node":"Binary","op":"==","left":{"node":"Name","sym":{"kind":"local","name":"puVar3"},"type":{"kind":"ptr","space":"near","to":{"kind":"u16"}}},
          "right":{"node":"Unary","op":"&","type":{"kind":"ptr","space":"far","to":{"kind":"u16"}},"x":{"node":"Select","type":{"kind":"u16"},"sym":{"kind":"field","name":"f_48"},
            "obj":{"node":"Unary","op":"*","type":{"kind":"class","name":"S"},"x":{"node":"Cast","type":{"kind":"ptr","space":"far","to":{"kind":"class","name":"S"}},
              "x":{"node":"Name","sym":{"kind":"param","name":"p"},"type":{"kind":"ptr","space":"far","to":{"kind":"class","name":"S"}}}}}}}},
          "then":[{"node":"Return","expr":{"node":"Lit","value":1}}]}]})");
    cb::translate::ctree::Given given;
    given.lane = cb::translate::ctree::Lane::win16;
    given.selector = 0x1018;
    const std::string text = lib->function(fn, moved_all(), given, nullptr);
    CB_CHECK_EQ(text.find("((uint2)puVar3 == (uint2)&((S __far *)p)->f_48)") != std::string::npos ? std::string() : text, std::string());
});

// The schema and the typed tree agree on what a lowered bytecode states: documents the writer makes validate, and the schema refuses what
// the reader refuses (an info key it does not list, an intrinsic with no row, a flag it does not name).
CB_TEST("translate.native_l2.schema_accepts_what_a_lowered_bytecode_states", [] {
    const nl::Library* lib = library();
    if (lib == nullptr) return;
    const std::string schema = cb::fs::read_text(cb::testing::data_path("../config/translate/l2.schema.json"));
    cb::Arena arena;
    namespace ir = cb::translate::ir;
    ir::SymP v = ir::make_sym(ir::SymKind::Local, "num", std::nullopt, false, ir::i32_type());
    v->role = ir::VarRole::Temp;
    v->stack = ir::Stack::I4;
    v->index = 2;
    ir::Node* name = ir::make(arena, ir::Name{.sym = v}, ir::i32_type());
    name->stack = ir::Stack::I4;
    ir::set_flag(*name, ir::NodeFlag::Volatile);
    name->origin = std::make_shared<const ir::Origin>(ir::OriginSpan{4, 8});
    ir::Binary add{.op = "+", .left = name, .right = ir::make(arena, ir::Lit{.value = std::int64_t{1}}, ir::i32_type())};
    add.left_stk = ir::Stack::I4;
    add.lift = ir::Lift::CSharp;
    ir::Node* sum = ir::make(arena, std::move(add), ir::i32_type());
    ir::Intrinsic in;
    in.name = "mem.copy";
    in.args = {sum};
    in.argmeta = {ir::ArgMeta{.name = "a", .flags = 1, .type = ir::i32_type()}};
    ir::Node* mem = ir::make(arena, std::move(in), ir::void_type());
    ir::MethodDecl md;
    md.name = "M";
    md.locals = {v};
    md.body = ir::make(arena, ir::Block{.stmts = {ir::make(arena, ir::ExprStmt{.expr = mem}), ir::make(arena, ir::Region{.kind = ir::RegionKind::Loop})}});
    ir::Node* root = ir::make(arena, std::move(md));
    root->info.set("cil.code_size", std::int64_t{9});
    const Json doc = cb::translate::l2::to_json(*root);
    const nl::Validation ok = lib->validate(doc, schema);
    if (!ok.valid) std::cout << "schema refused a document the writer made: " << ok.why << "\n" << doc.dump(1) << "\n";
    CB_CHECK(ok.valid);
    // what the reader refuses, the schema refuses
    CB_CHECK(!lib->validate(parse(R"({"node":"Empty","info":{"cil.invented":1}})"), schema).valid);
    CB_CHECK(!lib->validate(parse(R"({"node":"Intrinsic","name":"cil.invented"})"), schema).valid);
    CB_CHECK(lib->validate(parse(R"({"node":"Intrinsic","name":"cil.ckfinite"})"), schema).valid);
    CB_CHECK(!lib->validate(parse(R"({"node":"Empty","fl":["sticky"]})"), schema).valid);
    CB_CHECK(!lib->validate(parse(R"({"node":"Empty","stk":"i5"})"), schema).valid);
    CB_CHECK(!lib->validate(parse(R"({"node":"Call","form":"sideways"})"), schema).valid);
    CB_CHECK(!lib->validate(parse(R"({"node":"Region","kind":"circle"})"), schema).valid);
    CB_CHECK(!lib->validate(parse(R"({"node":"MethodDecl","info":{"cil.code_size":"3"}})"), schema).valid);
    CB_CHECK(lib->validate(parse(R"({"node":"MethodDecl","info":{"cil.code_size":3}})"), schema).valid);
    CB_CHECK(lib->validate(parse(R"({"node":"Empty","origin":{"start":1,"end":2}})"), schema).valid);
    CB_CHECK(!lib->validate(parse(R"({"node":"Empty","origin":{"start":1}})"), schema).valid);
    // the other lanes' documents, unchanged: a Binary that states nothing of it
    CB_CHECK(lib->validate(parse(R"({"node":"Binary","op":"+","signed":true,"left":{"node":"Name","sym":{"kind":"local","name":"a"}},"right":{"node":"Lit","value":1}})"), schema).valid);
});
