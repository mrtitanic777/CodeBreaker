// Tests of the Rust written from the decompiler's trees (rust_native): conversions written out, pieces of values, calls, and jumps that do not nest.
#include <string>

#include <nlohmann/json.hpp>

#include "core/json.hpp"
#include "core/testing.hpp"
#include "l2/l2.hpp"
#include "translate/backends/rust_native.hpp"

namespace {

using cb::Json;
namespace native = cb::translate::backends::rust_native;

Json rnt_name(const char* kind, const char* name) { return Json{{"node", "Name"}, {"sym", Json{{"kind", kind}, {"name", name}}}}; }
Json rnt_number(long long v) { return Json{{"node", "Lit"}, {"type", Json{{"kind", "i32"}}}, {"value", v}}; }
Json rnt_binary(const char* op, Json a, Json b) { return Json{{"node", "Binary"}, {"op", op}, {"left", std::move(a)}, {"right", std::move(b)}}; }
Json rnt_assign(Json a, Json b) { return Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Assign"}, {"target", std::move(a)}, {"value", std::move(b)}}}}; }
Json rnt_class(const char* name) { return Json{{"kind", "class"}, {"name", name}}; }
Json rnt_pointer(Json to) { return Json{{"kind", "ptr"}, {"space", "flat"}, {"to", std::move(to)}}; }
Json rnt_variable(const char* node, const char* name, Json type) {
    return Json{{"node", node}, {"sym", Json{{"kind", std::string(node) == "Param" ? "param" : "local"}, {"name", name}}}, {"type", std::move(type)}};
}
Json rnt_call(const char* name, Json args) { return Json{{"node", "Call"}, {"target", rnt_name("function", name)}, {"args", std::move(args)}}; }
Json rnt_function(const char* name, Json params, Json ret, Json body) {
    return Json{{"node", "MethodDecl"}, {"name", name}, {"kind", "function"}, {"params", std::move(params)}, {"ret", std::move(ret)}, {"body", std::move(body)}};
}

native::Crate rnt_write(const std::vector<std::pair<std::string, Json>>& functions, const native::Options& options = {}) {
    static cb::Arena arena;
    std::vector<std::pair<std::string, const cb::translate::ir::Node*>> trees;
    for (const auto& [name, document] : functions) trees.emplace_back(name, cb::translate::l2::from_json(arena, document));
    return native::write(arena, trees, options);
}
bool rnt_has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace

CB_TEST("translate.rust_native.every_conversion_is_written", [] {
    const Json body = Json::array({
        rnt_variable("Local", "n", rnt_class("uint4")),
        rnt_variable("Local", "p", rnt_pointer(Json{{"kind", "u8"}})),
        rnt_assign(rnt_name("local", "p"), rnt_name("param", "a")),                                           // a number as a pointer
        rnt_assign(rnt_name("local", "n"), rnt_call("SUB84", Json::array({rnt_name("param", "a"), rnt_number(4)}))),   // its upper half
        rnt_assign(rnt_name("local", "n"), rnt_binary("+", rnt_name("local", "n"), rnt_number(1))),
        Json{{"node", "If"}, {"cond", rnt_name("local", "p")}, {"then", Json::array({Json{{"node", "Return"}, {"expr", rnt_name("local", "p")}}})}},
        Json{{"node", "Return"}, {"expr", rnt_call("CONCAT44", Json::array({rnt_name("local", "n"), rnt_number(7)}))}},
    });
    const auto crate = rnt_write({{"f", rnt_function("f", Json::array({rnt_variable("Param", "a", Json{{"kind", "u64"}})}), Json{{"kind", "u64"}}, body)}});
    const std::string& t = crate.functions.at(0).text;
    CB_CHECK_EQ(crate.functions.at(0).why, std::string());
    CB_CHECK(rnt_has(t, "pub unsafe extern \"C\" fn f(mut a: u64) -> u64 {"));
    CB_CHECK(rnt_has(t, "let mut n: u32 = 0;"));
    CB_CHECK(rnt_has(t, "p = a as usize as *mut u8;"));
    CB_CHECK(rnt_has(t, "n = (a >> 32) as u32;"));
    CB_CHECK(rnt_has(t, "n = n.wrapping_add(1);"));
    CB_CHECK(rnt_has(t, "if !p.is_null() {"));
    CB_CHECK(rnt_has(t, "return p as u64;"));
    CB_CHECK(rnt_has(t, "return (n as u64) << 32 | 7;"));
});

// A call with other arguments than the function takes goes through a pointer of the call's own type; a function that is not the program's is declared.
CB_TEST("translate.rust_native.a_call_is_made_with_the_types_it_has", [] {
    const Json g = rnt_function("g", Json::array({rnt_variable("Param", "x", Json{{"kind", "i32"}})}), Json{{"kind", "void"}}, Json::array());
    const Json body = Json::array({
        Json{{"node", "ExprStmt"}, {"expr", rnt_call("g", Json::array({rnt_name("param", "a")}))}},
        Json{{"node", "ExprStmt"}, {"expr", rnt_call("g", Json::array())}},
        Json{{"node", "ExprStmt"}, {"expr", rnt_call("GetTickCount", Json::array())}},
    });
    const auto crate = rnt_write({{"f", rnt_function("f", Json::array({rnt_variable("Param", "a", Json{{"kind", "u64"}})}), Json{{"kind", "void"}}, body)}, {"g", g}});
    const std::string& t = crate.functions.at(0).text;
    CB_CHECK(rnt_has(t, "g(a as i32);"));
    CB_CHECK(rnt_has(t, "std::mem::transmute::<*const (), unsafe extern \"C\" fn()>(g as *const ())();"));
    CB_CHECK(rnt_has(crate.shared, "pub fn GetTickCount();"));
});

// A jump into a loop has no form in Rust: the function is written as numbered blocks. What Rust cannot say at all is named.
CB_TEST("translate.rust_native.a_jump_into_a_loop_becomes_blocks", [] {
    const Json loop = Json{{"node", "While"}, {"cond", rnt_binary("<", rnt_name("local", "n"), rnt_number(9))},
                           {"body", Json::array({Json{{"node", "Labeled"}, {"label", "LAB_1"}, {"body", Json::array({rnt_assign(rnt_name("local", "n"), rnt_binary("+", rnt_name("local", "n"), rnt_number(1)))})}}})}};
    const Json body = Json::array({rnt_variable("Local", "n", Json{{"kind", "i32"}}), Json{{"node", "Goto"}, {"label", "LAB_1"}}, loop, Json{{"node", "Return"}, {"expr", rnt_name("local", "n")}}});
    const Json wide = Json::array({rnt_variable("Local", "d", Json{{"kind", "f80"}})});
    const auto crate = rnt_write({{"f", rnt_function("f", Json::array(), Json{{"kind", "i32"}}, body)}, {"w", rnt_function("w", Json::array(), Json{{"kind", "void"}}, wide)}});
    CB_CHECK(crate.functions.at(0).by_blocks);
    CB_CHECK(rnt_has(crate.functions.at(0).text, "match at {"));
    CB_CHECK(crate.functions.at(1).text.empty());
    CB_CHECK_EQ(crate.functions.at(1).why, std::string("an 80-bit floating point number"));
});

// A global starts as the program has it.
CB_TEST("translate.rust_native.a_global_has_the_bytes_of_the_program", [] {
    Json global = rnt_name("global", "uRam0000000140003000");
    global["type"] = Json{{"kind", "u32"}};
    native::Options options;
    options.data = [](std::uint64_t address, std::size_t bytes) -> std::optional<std::string> {
        return address == 0x140003000 && bytes == 4 ? std::optional(std::string("\x10\x20\0\0", 4)) : std::nullopt;
    };
    const auto crate = rnt_write({{"f", rnt_function("f", Json::array(), Json{{"kind", "u32"}}, Json::array({Json{{"node", "Return"}, {"expr", global}}}))}}, options);
    CB_CHECK(rnt_has(crate.shared, "pub static mut uRam0000000140003000: u32 = 0x2010;"));
});

// What has no type or no place of its own in Rust: a null pointer kept as a number, the bits of a number written out.
CB_TEST("translate.rust_native.a_null_pointer_kept_as_a_number_is_zero", [] {
    const Json pointer = rnt_pointer(Json{{"kind", "u8"}}), wide = Json{{"kind", "u64"}};
    const auto cast = [](const Json& to, const Json& x) { return Json{{"node", "Cast"}, {"to", to}, {"x", x}, {"type", to}}; };
    const Json body = Json::array({
        rnt_variable("Local", "n", wide),
        rnt_assign(rnt_name("local", "n"), cast(pointer, rnt_number(0))),
        Json{{"node", "Return"}, {"expr", rnt_name("local", "n")}},
    });
    const auto crate = rnt_write({{"f", rnt_function("f", Json::array(), wide, body)}});
    CB_CHECK_EQ(crate.functions.at(0).why, std::string());
    CB_CHECK(rnt_has(crate.functions.at(0).text, "n = 0;"));
});

// Every part of an expression is written once, however deep it lies: written again at each level, 60 levels would never end.
CB_TEST("translate.rust_native.a_deep_expression_is_written_once", [] {
    const Json wide = Json{{"kind", "u64"}}, word = Json{{"kind", "i32"}};
    const auto cast = [](const Json& to, const char* conv, const Json& x) { return Json{{"node", "Cast"}, {"to", to}, {"conv", conv}, {"x", x}, {"type", to}}; };
    const auto any = [&](Json x, const char* op) {
        for (int k = 0; k < 60; ++k) x = k % 3 == 2 ? cast(wide, "bitcast", x) : rnt_binary(op, x, rnt_name("param", "a"));
        return x;
    };
    Json chosen = rnt_name("param", "a");
    for (int k = 0; k < 40; ++k) chosen = Json{{"node", "Cond"}, {"cond", rnt_name("param", "a")}, {"then", chosen}, {"orelse", rnt_number(k)}};
    Json body = Json::array({rnt_variable("Local", "n", wide), rnt_variable("Local", "p", rnt_pointer(Json{{"kind", "u8"}}))});
    for (const char* op : {"+", "^", "<<", "=="}) body.push_back(rnt_assign(rnt_name("local", "n"), any(rnt_name("param", "a"), op)));
    body.push_back(rnt_assign(rnt_name("local", "n"), chosen));
    body.push_back(rnt_assign(rnt_name("local", "p"), rnt_binary("+", rnt_name("local", "p"), any(rnt_name("param", "a"), "-"))));
    for (const char* name : {"GetTickCount", "CONCAT44", "SUB84", "f"}) {   // (a function that is not the program's, two of the decompiler's own, and the program's)
        Json called = rnt_name("param", "a");
        for (int k = 0; k < 40; ++k) called = rnt_call(name, std::string(name) == "f" ? Json::array({called}) : Json::array({called, rnt_number(4)}));
        body.push_back(rnt_assign(rnt_name("local", "n"), called));
    }
    body.push_back(Json{{"node", "Return"}, {"expr", rnt_name("local", "n")}});
    const auto crate = rnt_write({{"f", rnt_function("f", Json::array({rnt_variable("Param", "a", word)}), wide, body)}});
    CB_CHECK_EQ(crate.functions.at(0).why, std::string());
});

// A structure whose fields lie over each other is declared without the one that does not fit, in every function that has it; the field is read by its place.
CB_TEST("translate.rust_native.a_field_over_another_is_read_by_its_place", [] {
    const Json wide = Json{{"kind", "u64"}};
    const Json twice = Json{{"kind", "record"}, {"size", 16}, {"name", "twice"}, {"fields", Json::array({Json{{"name", "f_0"}, {"offset", 0}, {"type", wide}}, Json{{"name", "f_4"}, {"offset", 4}, {"type", wide}}})}};
    const auto field = [](const Json& of, const char* name) {
        return Json{{"node", "Select"}, {"obj", Json{{"node", "Unary"}, {"op", "*"}, {"x", of}}}, {"sym", Json{{"kind", "field"}, {"name", name}}}};
    };
    const Json params = Json::array({rnt_variable("Param", "a", rnt_pointer(twice))}), a = rnt_name("param", "a");
    const Json body = Json::array({rnt_variable("Local", "n", wide), rnt_assign(rnt_name("local", "n"), field(a, "f_0")),
                                   Json{{"node", "Return"}, {"expr", rnt_binary("+", rnt_name("local", "n"), field(a, "f_4"))}}});
    const Json nowhere = Json{{"node", "Cast"}, {"to", rnt_pointer(twice)}, {"x", rnt_number(0)}, {"type", rnt_pointer(twice)}};
    const auto crate = rnt_write({{"f", rnt_function("f", params, wide, body)}, {"g", rnt_function("g", params, wide, body)},
                                  {"h", rnt_function("h", params, wide, Json::array({Json{{"node", "Return"}, {"expr", field(nowhere, "f_0")}}}))}});
    for (const auto& f : crate.functions) CB_CHECK_EQ(f.why, std::string());
    CB_CHECK(rnt_has(crate.shared, "pub struct twice {\n    pub f_0: u64,\n    pub gap_8: [u8; 8],\n}"));
    for (const int k : {0, 1}) CB_CHECK(rnt_has(crate.functions.at(static_cast<std::size_t>(k)).text, "(*((std::ptr::addr_of_mut!((*a)) as *mut u8).add(4) as *mut u64))"));
    CB_CHECK(rnt_has(crate.functions.at(2).text, "(*std::ptr::null_mut::<twice>()).f_0"));   // (a null pointer used where it stands says what it points to)
});

// The instruction that stops a program is an assignment and a call through what it gave, with or without a cast to the call's type: one line.
CB_TEST("translate.rust_native.a_stop_is_one_line", [] {
    const Json code = rnt_pointer(Json{{"kind", "u8"}}), stop = rnt_name("local", "p");
    for (const Json& through : {stop, Json{{"node", "Cast"}, {"to", code}, {"x", stop}, {"type", code}}}) {
        const Json body = Json::array({rnt_variable("Local", "p", code), rnt_assign(stop, rnt_call("invalidInstructionException", Json::array())),
                                       Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Call"}, {"target", Json{{"node", "Unary"}, {"op", "*"}, {"x", through}}}, {"args", Json::array()}}}}});
        const auto crate = rnt_write({{"f", rnt_function("f", Json::array(), Json{{"kind", "void"}}, body)}});
        CB_CHECK(rnt_has(crate.functions.at(0).text, "unreachable!();"));
        CB_CHECK(!rnt_has(crate.functions.at(0).text, "transmute"));
    }
});
