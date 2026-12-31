// translate/native_l2_cases_test.cpp -- what the C back end writes (the C back end proper, the survival rules of L2, and the
// 16-bit frame rules), asked of the back end over its JSON entry (translate/backends/c/entry.hpp: ctree::call).
//
// testdata/c_backend_cases.json holds, for each case, every call made of the L2 library -- the entry point, the arguments as the library
// reads them (documents whole, nothing held from an earlier call), and the answer. The checked-in answers were reviewed against the
// rules they state (far/near passes, frames through SS, pieces, buffers, selector structures, interrupts, heading rules,
// prototypes, struct fields ...). Each test here asks the library the same questions again and holds its answers to those.
#include <functional>
#include <cstdlib>
#include <format>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>

#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "l2/backends/c/entry.hpp"

namespace {

struct L2caseRecord {
    std::string fn, args, result;
    int status = 0;
};

const std::map<std::string, std::vector<L2caseRecord>>& l2cases_recorded() {
    static const std::map<std::string, std::vector<L2caseRecord>> all = [] {
        std::map<std::string, std::vector<L2caseRecord>> out;
        const cb::Json doc = cb::json::parse(cb::fs::read_text(cb::testing::data_path("translate/testdata/c_backend_cases.json")));
        for (const cb::Json& c : doc) {
            out[c.at("test").get<std::string>()].push_back(
                {c.at("fn").get<std::string>(), c.at("args").get<std::string>(), c.at("result").get<std::string>(), c.at("status").get<int>()});
        }
        return out;
    }();
    return all;
}

// The library asked what the case asked of it; its answers are the recorded ones.
void l2cases_replay(const std::string& case_name) {
    const auto found = l2cases_recorded().find(case_name);
    CB_CHECK(found != l2cases_recorded().end());
    if (found == l2cases_recorded().end()) return;
    int n = 0;
    for (const L2caseRecord& c : found->second) {
        const auto [status, text] = cb::translate::ctree::call(c.fn, c.args);
        CB_CHECK_EQ(status, c.status);
        CB_CHECK(text == c.result);
        if (text != c.result) {
            std::cerr << case_name << " call " << n << " (" << c.fn << "): answered\n" << text.substr(0, 600) << "\nrecorded\n"
                      << c.result.substr(0, 600) << "\n";
        }
        ++n;
    }
}

}  // namespace

CB_TEST("translate.native_l2.cases.c_backend.numbers_in_their_natural_base", [] { l2cases_replay("c_backend/numbers_in_their_natural_base"); });
CB_TEST("translate.native_l2.cases.c_backend.brackets_as_printc_places_them", [] { l2cases_replay("c_backend/brackets_as_printc_places_them"); });
CB_TEST("translate.native_l2.cases.c_backend.joined_conditions", [] { l2cases_replay("c_backend/joined_conditions"); });
CB_TEST("translate.native_l2.cases.c_backend.statements", [] { l2cases_replay("c_backend/statements"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_passes_far_and_near_calls", [] { l2cases_replay("c_backend/moved_passes_far_and_near_calls"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_far_from_stack", [] { l2cases_replay("c_backend/moved_far_from_stack"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_frame_through_ss", [] { l2cases_replay("c_backend/moved_frame_through_ss"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_pieces", [] { l2cases_replay("c_backend/moved_pieces"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_registers_null_and_globals", [] { l2cases_replay("c_backend/moved_registers_null_and_globals"); });
CB_TEST("translate.native_l2.cases.c_backend.a_module_as_one_tree_with_what_stayed_assembly", [] { l2cases_replay("c_backend/a_module_as_one_tree_with_what_stayed_assembly"); });
CB_TEST("translate.native_l2.cases.c_backend.a_32_bit_module_as_one_tree", [] { l2cases_replay("c_backend/a_32_bit_module_as_one_tree"); });
CB_TEST("translate.native_l2.cases.c_backend.comments_where_printc_writes_them", [] { l2cases_replay("c_backend/comments_where_printc_writes_them"); });
CB_TEST("translate.native_l2.cases.c_backend.a_long_line_broken_as_printc_breaks_it", [] { l2cases_replay("c_backend/a_long_line_broken_as_printc_breaks_it"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_passes_that_read_the_module", [] { l2cases_replay("c_backend/moved_passes_that_read_the_module"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_own_segment_calls", [] { l2cases_replay("c_backend/moved_own_segment_calls"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_interrupts", [] { l2cases_replay("c_backend/moved_interrupts"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_selector_structs", [] { l2cases_replay("c_backend/moved_selector_structs"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_old_style_definition", [] { l2cases_replay("c_backend/moved_old_style_definition"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_entry_sp_and_stack_arguments", [] { l2cases_replay("c_backend/moved_entry_sp_and_stack_arguments"); });
CB_TEST("translate.native_l2.cases.c_backend.decompile16_counts_calls_in_l2", [] { l2cases_replay("c_backend/decompile16_counts_calls_in_l2"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_far_addresses", [] { l2cases_replay("c_backend/moved_far_addresses"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_far_casts", [] { l2cases_replay("c_backend/moved_far_casts"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_far_locals", [] { l2cases_replay("c_backend/moved_far_locals"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_far_concat_casts", [] { l2cases_replay("c_backend/moved_far_concat_casts"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_buffer_fields", [] { l2cases_replay("c_backend/moved_buffer_fields"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_far_reads", [] { l2cases_replay("c_backend/moved_far_reads"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_near_to_far", [] { l2cases_replay("c_backend/moved_near_to_far"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_stack_segment_stores", [] { l2cases_replay("c_backend/moved_stack_segment_stores"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_callee_pops", [] { l2cases_replay("c_backend/moved_callee_pops"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_caller_frame_slots", [] { l2cases_replay("c_backend/moved_caller_frame_slots"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_selector_imports", [] { l2cases_replay("c_backend/moved_selector_imports"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_segment_values", [] { l2cases_replay("c_backend/moved_segment_values"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_code_segment_reads", [] { l2cases_replay("c_backend/moved_code_segment_reads"); });
CB_TEST("translate.native_l2.cases.c_backend.names_used_for_the_header", [] { l2cases_replay("c_backend/names_used_for_the_header"); });
CB_TEST("translate.native_l2.cases.c_backend.prototypes_where_the_calls_agree", [] { l2cases_replay("c_backend/prototypes_where_the_calls_agree"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_32bit_heading", [] { l2cases_replay("c_backend/moved_32bit_heading"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_keep_frame", [] { l2cases_replay("c_backend/moved_keep_frame"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_32bit_globals", [] { l2cases_replay("c_backend/moved_32bit_globals"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_fit_calls", [] { l2cases_replay("c_backend/moved_fit_calls"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_powerpc_passes", [] { l2cases_replay("c_backend/moved_powerpc_passes"); });
CB_TEST("translate.native_l2.cases.c_backend.moved_struct_fields", [] { l2cases_replay("c_backend/moved_struct_fields"); });
CB_TEST("translate.native_l2.cases.c_backend.inline_asm_block_and_a_label_ending_a_block", [] { l2cases_replay("c_backend/inline_asm_block_and_a_label_ending_a_block"); });
CB_TEST("translate.native_l2.cases.c_backend.heading_declaration_from_l2", [] { l2cases_replay("c_backend/heading_declaration_from_l2"); });
CB_TEST("translate.native_l2.cases.l2_survives.switch_on_a_pointer_keeps_its_case_labels_cast", [] { l2cases_replay("l2_survives/switch_on_a_pointer_keeps_its_case_labels_cast"); });
CB_TEST("translate.native_l2.cases.l2_survives.switch_on_a_far_pointer_is_written_on_its_four_bytes", [] { l2cases_replay("l2_survives/switch_on_a_far_pointer_is_written_on_its_four_bytes"); });
CB_TEST("translate.native_l2.cases.l2_survives.an_array_index_past_9_is_a_literal", [] { l2cases_replay("l2_survives/an_array_index_past_9_is_a_literal"); });
CB_TEST("translate.native_l2.cases.l2_survives.a_supplied_jump_table_flow_never_reaches_is_dropped", [] { l2cases_replay("l2_survives/a_supplied_jump_table_flow_never_reaches_is_dropped"); });
CB_TEST("translate.native_l2.cases.frame16.inc_is_written_as_plus_plus", [] { l2cases_replay("frame16/inc_is_written_as_plus_plus"); });
CB_TEST("translate.native_l2.cases.frame16.the_pieces_of_a_buffer_are_one_array", [] { l2cases_replay("frame16/the_pieces_of_a_buffer_are_one_array"); });
CB_TEST("translate.native_l2.cases.frame16.the_back_end_writes_postfix_increments", [] { l2cases_replay("frame16/the_back_end_writes_postfix_increments"); });
CB_TEST("translate.native_l2.cases.frame16.a_piece_of_a_buffer_piece_is_read_at_its_place", [] { l2cases_replay("frame16/a_piece_of_a_buffer_piece_is_read_at_its_place"); });
CB_TEST("translate.native_l2.cases.frame16.a_buffer_with_an_array_among_its_pieces_is_left", [] { l2cases_replay("frame16/a_buffer_with_an_array_among_its_pieces_is_left"); });

// A char whose address is passed on, just below a packed array, is the buffer's first byte: it goes into codebreaker_frame at
// its place (SUWIN 6:0664 gave lstrcpyn a char of its own and the copy of a command-line token wrote over the frame).
CB_TEST("translate.native_l2.c_backend.a_passed_scalar_at_a_buffers_start_is_in_the_packed_frame", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    cb::Json args = cb::json::parse(found->second[2].args);   // (two arrays passed on: they are packed)
    const auto name = [](const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}};
    };
    const cb::Json chr = {{"kind", "char"}};
    const cb::Json arr = {{"kind", "array"}, {"elem", chr}, {"count", 3}};
    const cb::Json words = {{"kind", "array"}, {"elem", {{"kind", "i16"}}}, {"count", 2}};
    cb::Json body = cb::Json::array();
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "aiStack_20"}}}, {"type", words}});
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "cStack_8"}}}, {"type", chr}});
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "acStack_7"}}}, {"type", arr}});
    cb::Json call = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}};
    call["args"] = cb::Json::array({name("aiStack_20", words), {{"node", "Unary"}, {"op", "&"}, {"x", name("cStack_8", chr)}}, name("acStack_7", arr)});
    body.push_back({{"node", "ExprStmt"}, {"expr", call}});
    body.push_back({{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "global"}, {"name", "y"}}}}}, {"value", name("cStack_8", chr)}}}});
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    const cb::Json answer = cb::json::parse(text);
    const std::string c = answer["$t"][0].get<std::string>();
    CB_CHECK(c.find("  _Packed struct {\n  int2 aiStack_20 [") != std::string::npos);
    CB_CHECK(c.find("  char cStack_8;\n  char acStack_7 [") != std::string::npos);   // (the array reaches to the frame's top, as before)
    CB_CHECK(c.find("&codebreaker_frame.cStack_8") != std::string::npos);
    CB_CHECK(c.find("y = codebreaker_frame.cStack_8;") != std::string::npos);
});

// A local declared as a number and used as a pointer steps by what it points to (DISK.SYS of Windows NT 4 stored a partition's type at 6, not 18h), one
// taken wider than it is reads the bytes behind it, and a structure of four bytes handed to a function is a number.
CB_TEST("translate.native_l2.c_backend.locals_of_32_bit_code_used_in_more_than_one_way", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_keep_frame");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    cb::Json args = cb::json::parse(found->second[0].args);
    const auto name = [](const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}};
    };
    const auto lit = [](int v) { return cb::Json{{"node", "Lit"}, {"type", {{"kind", "i32"}}}, {"value", v}}; };
    const auto local = [](const std::string& n, const cb::Json& type) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}}; };
    const auto set = [](const cb::Json& to, const cb::Json& value) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", to}, {"value", value}}}};
    };
    const cb::Json whole = {{"kind", "i32"}}, unsigned4 = {{"kind", "u32"}}, unknown4 = {{"kind", "class"}, {"name", "xunknown4"}}, unknown2 = {{"kind", "class"}, {"name", "xunknown2"}};
    const cb::Json numbers = {{"kind", "ptr"}, {"space", "flat"}, {"to", unsigned4}}, pair = {{"kind", "class"}, {"name", "s_pair"}}, pairs = {{"kind", "ptr"}, {"space", "flat"}, {"to", pair}};
    const cb::Json wide = name("xStack_8", numbers);
    const cb::Json bytes4 = {{"kind", "array"}, {"elem", {{"kind", "class"}, {"name", "xunknown1"}}}, {"count", 4}};
    cb::Json body = cb::Json::array({local("iVar1", whole), local("axStack_14", bytes4), local("xStack_10", unknown2), local("xStack_e", unknown2), local("psStack_c", pairs), local("xStack_8", unknown4)});
    body.push_back(set(name("iVar1", whole), {{"node", "Binary"}, {"op", "+"}, {"type", numbers}, {"left", wide}, {"right", lit(6)}}));
    body.push_back(set(name("iVar1", whole), {{"node", "Index"}, {"arr", wide}, {"index", lit(3)}, {"type", unsigned4}}));
    body.push_back(set(name("iVar1", whole), name("_xStack_10", unsigned4)));
    body.push_back(set(name("iVar1", whole), name("stack0xfffffff3", {{"kind", "class"}, {"name", "xunknown1"}})));   // (no local begins 0Dh below the frame's end)
    body.push_back(set(name("dVar2", {{"kind", "class"}, {"name", "float8"}}), {{"node", "Cast"}, {"type", {{"kind", "class"}, {"name", "float8"}}}, {"x", name("xStack_8", unknown4)}}));
    body.push_back(set(name("axStack_14", bytes4), {{"node", "Cast"}, {"type", bytes4}, {"x", lit(5)}}));   // (four bytes set as one number)
    // (a double made of two words, and a double's bytes as a whole number: COMPACT's `fild qword [x]`)
    const cb::Json real = {{"kind", "f64"}}, wide8 = {{"kind", "u64"}};
    const cb::Json made = {{"node", "Call"}, {"type", wide8}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "h"}}}}}, {"args", cb::Json::array()}};
    body.push_back(set(name("dVar2", real), {{"node", "Binary"}, {"op", "+"}, {"type", real}, {"left", {{"node", "Cast"}, {"conv", "bitcast"}, {"type", real}, {"x", made}}}, {"right", name("dVar2", real)}}));
    body.push_back(set(name("lVar4", {{"kind", "i64"}}), {{"node", "Cast"}, {"conv", "bitcast"}, {"type", {{"kind", "i64"}}}, {"x", name("dVar2", real)}}));
    const cb::Json code = {{"kind", "ptr"}, {"space", "flat"}, {"to", {{"kind", "class"}, {"name", "code"}}}};
    body.push_back(set(name("pcVar3", code), {{"node", "Binary"}, {"op", "+"}, {"type", code}, {"left", name("pcVar3", code)}, {"right", lit(2)}}));
    cb::Json call = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}};
    call["args"] = cb::Json::array({{{"node", "Index"}, {"arr", name("psStack_c", pairs)}, {"index", lit(5)}},
                                    {{"node", "Unary"}, {"op", "&"}, {"x", wide}}, {{"node", "Unary"}, {"op", "&"}, {"x", name("xStack_10", unknown2)}}});
    body.push_back({{"node", "ExprStmt"}, {"expr", call}});
    args[0]["$v"]["body"] = body;
    args[3]["called_through"] = {{"$s", cb::Json::array()}};
    args[3]["struct_sizes"] = {{"s_pair", 4}};
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    const std::string c = status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : text;
    for (const char* line : {"iVar1 = (uint4 *)_f.xStack_8 + 6;", "iVar1 = ((uint4 *)_f.xStack_8)[3];", "iVar1 = *(uint4 *)&_f.xStack_10;", "iVar1 = *(xunknown1 *)((char *)&_f + 7);", "*(int4 *)_f.axStack_14 = (int4)(5);", "dVar2 = (float8)(int4)(_f.xStack_8);", "pcVar3 = (char *)pcVar3 + 2;", "dVar2 = codebreaker_float8(h()) + dVar2;", "lVar4 = *(int8 *)&dVar2;", "g(*(int4 *)&_f.psStack_c[5],"}) {
        CB_CHECK(c.find(line) != std::string::npos);
        if (c.find(line) == std::string::npos) std::cerr << "no `" << line << "` in\n" << c << "\n";
    }
});

// A local a loop clears from is as long as the loop goes, and the word before it one record with it (SETUPX's CTLGETLDDPATH: `rep stosw` over 24 bytes, the
// first word set beside it): kept apart, the loop wrote over the other locals and the return address.
CB_TEST("translate.native_l2.c_backend.a_local_a_loop_clears_from_is_as_long_as_the_loop_goes", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    cb::Json args = cb::json::parse(found->second[0].args);
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, near = {{"kind", "ptr"}, {"space", "near"}, {"to", word}};
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto number = [&](int k) { return cb::Json{{"node", "Lit"}, {"type", word}, {"value", k}}; };
    const auto unary = [](const char* op, const cb::Json& x, const cb::Json& t) { return cb::Json{{"node", "Unary"}, {"op", op}, {"x", x}, {"type", t}}; };
    const auto binary = [](const char* op, const cb::Json& l, const cb::Json& r, const cb::Json& t) {
        return cb::Json{{"node", "Binary"}, {"op", op}, {"left", l}, {"right", r}, {"type", t}};
    };
    const auto set = [](const cb::Json& t, const cb::Json& v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", t}, {"value", v}}}}; };
    const auto written = [&](int count) {
        cb::Json loop = {{"node", "For"}};
        loop["init"] = cb::Json::array({set(name("i", word), number(count))});
        loop["cond"] = binary("!=", name("i", word), number(0), word);
        loop["update"] = cb::Json::array({set(name("i", word), binary("+", name("i", word), number(-1), word))});
        loop["body"] = cb::Json::array({set(name("q", near), name("p", near)), set(name("p", near), binary("+", name("p", near), number(1), near)),
                                        set(unary("*", name("q", near), word), number(0))});
        cb::Json call = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}};
        call["args"] = cb::Json::array({unary("&", name("iStack_1c", word), near)});
        args[0]["$v"]["body"] = cb::Json::array({local("q", near), local("i", word), local("p", near), local("iStack_1c", word), local("iStack_1a", word), local("iStack_18", wide),
                                                 set(name("p", near), unary("&", name("iStack_1a", word), near)), loop, set(name("iStack_1c", word), number(26)),
                                                 set(name("iStack_1a", word), number(3)), set(name("iStack_18", wide), number(7)), {{"node", "ExprStmt"}, {"expr", call}}});
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : text;
    };
    const std::string c = written(12);
    CB_CHECK(c.find("  _Packed struct {\n  int2 iStack_1c;\n  int2 aiStack_1a [12];\n  } codebreaker_frame;") != std::string::npos);
    CB_CHECK(c.find("&codebreaker_frame.aiStack_1a[0]") != std::string::npos);
    CB_CHECK(c.find("((uint1 *)codebreaker_frame.aiStack_1a + 0x2)) = 7;") != std::string::npos);
    CB_CHECK(c.find("g(&codebreaker_frame.iStack_1c)") != std::string::npos);
    CB_CHECK(written(1).find("aiStack_1a") == std::string::npos);   // (once round: the word itself)
    // (an array taken for shorter than the loop, and a word before it whose address is kept, not passed itself: SETUPX's 22:00B2)
    written(12);
    cb::Json& body = args[0]["$v"]["body"];
    const cb::Json three = {{"kind", "array"}, {"elem", word}, {"count", 1}};
    body[4] = local("aiStack_1a", three);
    body[6] = set(name("p", near), name("aiStack_1a", three));
    body[9] = set(name("q", near), unary("&", name("iStack_1c", word), near));
    body.erase(body.begin() + 11);
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    const std::string l = status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : text;
    if (l.find("  _Packed struct {\n  int2 iStack_1c;\n  int2 aiStack_1a [12];\n  } codebreaker_frame;") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, l);
});

// A record that says its own size (Windows' `cbSize`) holds all that lies in that many bytes, a field set before the call and read after it too: USER's
// GetMenuString kept the text's length apart, and the routine it calls wrote it over the saved SI.
CB_TEST("translate.native_l2.c_backend.a_record_that_says_its_size_holds_what_lies_in_it", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    cb::Json args = cb::json::parse(found->second[0].args);
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, near = {{"kind", "ptr"}, {"space", "near"}, {"to", word}};
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto number = [&](int k) { return cb::Json{{"node", "Lit"}, {"type", word}, {"value", k}}; };
    const auto set = [](const cb::Json& t, const cb::Json& v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", t}, {"value", v}}}}; };
    const auto written = [&](int size) {
        cb::Json call = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}};
        call["args"] = cb::Json::array({cb::Json{{"node", "Unary"}, {"op", "&"}, {"x", name("iStack_20", wide)}, {"type", near}}});
        args[0]["$v"]["body"] = cb::Json::array({local("iStack_20", wide), local("iStack_6", word), local("iStack_4", word), set(name("iStack_20", wide), number(size)),
                                                 set(name("iStack_4", word), number(3)), {{"node", "ExprStmt"}, {"expr", call}},
                                                 set(name("iStack_6", word), name("iStack_4", word))});
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : text;
    };
    const std::string c = written(0x1e);
    CB_CHECK(c.find("  int4 iStack_20;\n    uint1 codebreaker_gap1 [22];\n  int2 iStack_6;\n  int2 iStack_4;\n  } codebreaker_frame;") != std::string::npos);
    CB_CHECK(c.find("codebreaker_frame.iStack_6 = codebreaker_frame.iStack_4;") != std::string::npos);
    CB_CHECK(written(0x40).find("codebreaker_frame.iStack_4") == std::string::npos);   // (more than the frame has: a number like any other)
});

// A near pointer beside a far one is compared with its offset (SETUPX's 2:5CCE: made far, it had DS for its segment and was never equal); and a far pointer
// in a buffer set as a whole, or written through, gets no DS put after it (2:8348 cleared one and it was never null).
CB_TEST("translate.native_l2.c_backend.a_near_pointer_beside_a_far_one_and_a_far_pointer_cleared", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, near = {{"kind", "ptr"}, {"space", "near"}, {"to", word}};
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto set = [](const cb::Json& t, const cb::Json& v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", t}, {"value", v}}}}; };
    const auto written = [&](cb::Json args) {
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : text;
    };
    cb::Json compare = cb::json::parse(found->second[0].args);
    const cb::Json offset = {{"node", "Cast"}, {"type", near}, {"x", name("a1", near)}};
    const cb::Json unequal = {{"node", "Binary"}, {"op", "!="}, {"left", name("p", near)}, {"right", offset}, {"type", word}};
    compare[0]["$v"]["body"] = cb::Json::array({local("p", near), local("a1", near), local("y", word), set(name("p", near), offset), set(name("y", word), unequal)});
    compare[2] = cb::Json::array({"a1"});
    const std::string c = written(compare);
    CB_CHECK_EQ(c.find("p != (int2 *)(int2)a1") != std::string::npos ? std::string() : c, std::string());
    // (and beside a number: SETUPX's 32:0598, `(int2 *)param_1 != (int2 *)0xffff`)
    const cb::Json number = {{"node", "Cast"}, {"type", near}, {"x", {{"node", "Lit"}, {"type", word}, {"value", 65535}, {"text", "0xffff"}}}};
    compare[0]["$v"]["body"][4] = set(name("y", word), {{"node", "Binary"}, {"op", "!="}, {"left", offset}, {"right", number}, {"type", word}});
    const std::string n = written(compare);
    CB_CHECK_EQ(n.find("y = (int2 *)(int2)a1 != (int2 *)0xffff;") != std::string::npos ? std::string() : n, std::string());

    // (and with the address of a local: a library's stack is not in its data segment, so as pointers they would never be equal -- NETDI's 17:0CB2)
    const cb::Json address = {{"node", "Unary"}, {"op", "&"}, {"x", name("y", word)}, {"type", near}};
    compare[0]["$v"]["body"][4] = set(name("y", word), {{"node", "Binary"}, {"op", "=="}, {"left", name("p", near)}, {"right", address}, {"type", word}});
    compare.back()["stack_apart"] = true;
    const std::string s = written(compare);
    CB_CHECK_EQ(s.find("y = (uint2)p == (uint2)&y;") != std::string::npos ? std::string() : s, std::string());

    cb::Json clear = cb::json::parse(found->second[1].args);   // (an array of four words at 0Ah, handed to g)
    cb::Json& body = clear[0]["$v"]["body"];
    body.push_back(local("iStack_8", wide));
    body.insert(body.begin() + 2, set(name("iStack_8", wide), {{"node", "Lit"}, {"type", wide}, {"value", 0}}));
    clear[3]["ds_stores"] = cb::Json::array({6});
    const std::string kept = written(clear);
    CB_CHECK_EQ(kept.find("codebreaker_ds()") == std::string::npos && kept.find("+ 0x2)) = 0;") != std::string::npos ? std::string() : kept, std::string());
});

// A local used wider than it is, with what is above it (`_iStack_6`, SETUPX's 4:4968; `stack0xfff8`, where none begins, 4:4048), is one place as long as that;
// and a callback passed as a far pointer is called as one (4:55D2). None of them compiled.
CB_TEST("translate.native_l2.c_backend.a_local_used_wider_than_it_is_and_a_far_callback", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, two = {{"kind", "array"}, {"elem", word}, {"count", 2}}, one = {{"kind", "array"}, {"elem", word}, {"count", 1}};
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto set = [](const cb::Json& t, const cb::Json& v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", t}, {"value", v}}}}; };
    const auto call = [](const cb::Json& target, cb::Json args, const cb::Json& t) { return cb::Json{{"node", "Call"}, {"target", target}, {"args", std::move(args)}, {"type", t}}; };
    const auto written = [&](cb::Json body, const cb::Json& ds_stores = cb::Json::array()) {
        cb::Json args = cb::json::parse(found->second[0].args);
        args[0]["$v"]["body"] = std::move(body);
        if (!ds_stores.empty()) args[3]["ds_stores"] = ds_stores;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : text;
    };
    const cb::Json zero = {{"node", "Lit"}, {"type", wide}, {"value", 0}}, g = {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}};
    const std::string a = written(cb::Json::array({local("iStack_6", word), local("iStack_4", word), local("y", word), set(name("_iStack_6", wide), zero), set(name("y", word), name("iStack_4", word))}));
    CB_CHECK_EQ(a.find("int2 aiStack_6 [2];") != std::string::npos && a.find("(*(int4 *)aiStack_6) = 0;") != std::string::npos &&
                        a.find("y = (*(int2 *)((uint1 *)aiStack_6 + 0x2));") != std::string::npos && a.find("iStack_4") == std::string::npos ? std::string() : a, std::string());
    // (set as a whole, the segment with it, before the call it is handed to: no DS is put in it again -- NETDI's 23:07FC passed DS:0 for a null pointer)
    const std::string d = written(cb::Json::array({local("iStack_6", word), local("iStack_4", word), set(name("_iStack_6", wide), zero),
                                                   {{"node", "ExprStmt"}, {"expr", call(g, cb::Json::array({name("_iStack_6", wide)}), word)}}}), cb::Json::array({4}));
    CB_CHECK_EQ(d.find("(*(int4 *)aiStack_6) = 0;") != std::string::npos && d.find("codebreaker_ds()") == std::string::npos ? std::string() : d, std::string());
    const std::string b = written(cb::Json::array({local("aiStack_a", two), local("aiStack_6", one), local("y", wide),
        {{"node", "ExprStmt"}, {"expr", call(g, cb::Json::array({name("aiStack_a", two), name("aiStack_6", one)}), word)}}, set(name("y", wide), name("stack0xfff8", wide))}));
    CB_CHECK_EQ(b.find("int2 aiStack_a [4];") != std::string::npos && b.find("y = (*(int4 *)((uint1 *)aiStack_a + 0x2));") != std::string::npos && b.find("aiStack_6") == std::string::npos ? std::string() : b, std::string());
    const cb::Json through = {{"node", "Unary"}, {"op", "*"}, {"x", name("_a3", wide)}, {"postfix", false}};
    const std::string c = written(cb::Json::array({local("y", wide), local("z", word), set(name("y", wide), call(through, cb::Json::array(), wide)), set(name("z", word), call(through, cb::Json::array(), word))}));
    CB_CHECK_EQ(c.find("y = (*(*(code4 __far * *)&a3))();") != std::string::npos && c.find("z = (*(*(code __far * *)&a3))();") != std::string::npos ? std::string() : c, std::string());
});

// A half of a 4-byte local read through its own address widened to a long is that half (SUWIN's 2:63CE read the selector of
// GetProcAddress's answer through segment 0 so, and faulted).
CB_TEST("translate.native_l2.c_backend.a_half_read_through_the_locals_widened_address_is_the_half", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    cb::Json args = cb::json::parse(found->second[2].args);
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}};
    const cb::Json x = {{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", "xStack_6"}}}, {"type", wide}};
    const auto half = [&](int k) {
        const cb::Json widened = {{"node", "Cast"}, {"type", wide}, {"x", {{"node", "Unary"}, {"op", "&"}, {"x", x}}}};
        const cb::Json sum = {{"node", "Binary"}, {"op", "+"}, {"left", widened}, {"right", {{"node", "Lit"}, {"value", k}, {"text", std::to_string(k)}}}};
        const cb::Json cast = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", word}}}, {"x", sum}};
        return cb::Json{{"node", "Unary"}, {"op", "*"}, {"x", cast}, {"type", word}};
    };
    const auto set = [](const std::string& g, const cb::Json& v) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "global"}, {"name", g}}}}}, {"value", v}}}};
    };
    cb::Json body = cb::Json::array();
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "xStack_6"}}}, {"type", wide}});
    body.push_back(set("hi", half(2)));
    body.push_back(set("lo", half(0)));
    args[0]["$v"]["body"] = body;
    args[1].push_back("halves_through_address");
    const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK(c.find("hi = (int2)((uint4)xStack_6 >> 0x10);") != std::string::npos);
    CB_CHECK(c.find("lo = (int2)xStack_6;") != std::string::npos);
    CB_CHECK(c.find("(int4)&") == std::string::npos);
});

// A scalar whose address is passed on, with the scalars above it in the frame only stored to, is the head of a record the callee
// reads through that address: all are kept in codebreaker_frame at their places (SUWIN 8:0FD4 filled {DWORD; WORD; DWORD} for
// 8:0000, which read its fields at +4 and +6; as three locals the compiler laid them out where it liked).
CB_TEST("translate.native_l2.c_backend.a_record_passed_by_its_first_fields_address_is_in_the_packed_frame", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    cb::Json args = cb::json::parse(found->second[2].args);
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}};
    const auto name = [](const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}};
    };
    const auto set = [&](const std::string& n, const cb::Json& type, int v) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", name(n, type)}, {"value", {{"node", "Lit"}, {"value", v}, {"text", std::to_string(v)}}}}}};
    };
    cb::Json body = cb::Json::array();
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "xStack_c"}}}, {"type", wide}});
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "xStack_8"}}}, {"type", word}});
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "xStack_6"}}}, {"type", wide}});
    body.push_back(set("xStack_c", wide, 0));
    body.push_back(set("xStack_8", word, 1));
    body.push_back(set("xStack_6", wide, 7));
    cb::Json call = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}};
    call["args"] = cb::Json::array({{{"node", "Unary"}, {"op", "&"}, {"x", name("xStack_c", wide)}}});
    body.push_back({{"node", "ExprStmt"}, {"expr", call}});
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    const auto head = c.find("  _Packed struct {\n");
    CB_CHECK(head != std::string::npos);
    const auto a = c.find("xStack_c;"), b = c.find("xStack_8;"), d = c.find("xStack_6;");
    CB_CHECK(a != std::string::npos && b != std::string::npos && d != std::string::npos && head < a && a < b && b < d);
    CB_CHECK(c.find("&codebreaker_frame.xStack_c") != std::string::npos);
    CB_CHECK(c.find("codebreaker_frame.xStack_6 = 7;") != std::string::npos);
});

// A buffer of which only the first words are named, and a local far above it: the room between is the buffer's, and is declared (SYSDETMG's 2:9998 has a
// path of 104h bytes filled at [bp-108h]; declared as the four it names, the path went over the saved registers).
CB_TEST("translate.native_l2.c_backend.the_room_after_a_buffers_named_words_is_the_buffers", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    cb::Json args = cb::json::parse(found->second[2].args);
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, two = {{"kind", "array"}, {"elem", {{"kind", "i8"}}}, {"count", 2}};
    const auto name = [](const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}};
    };
    const auto address = [&](const std::string& n, const cb::Json& type) { return cb::Json{{"node", "Unary"}, {"op", "&"}, {"x", name(n, type)}}; };
    const auto call = [&](const char* callee, cb::Json argument) {
        cb::Json c = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", callee}}}}}};
        c["args"] = cb::Json::array({std::move(argument)});
        return cb::Json{{"node", "ExprStmt"}, {"expr", std::move(c)}};
    };
    cb::Json body = cb::Json::array();
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "acStack_10a"}}}, {"type", two}});
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "xStack_108"}}}, {"type", word}});
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "xStack_6"}}}, {"type", wide}});
    body.push_back(call("h", address("xStack_6", wide)));
    body.push_back(call("g", name("acStack_10a", two)));
    body.push_back({{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", name("xStack_108", word)}, {"value", {{"node", "Lit"}, {"value", 1}, {"text", "1"}}}}}});
    body.push_back(call("g", name("acStack_10a", two)));
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK(c.find("codebreaker_rest [256];") != std::string::npos);
    if (c.find("codebreaker_rest [256];") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, c);
    // (and a local that lies against them is one of the buffer's words: SETUPX's 22:3D64 reads the third of its record's after the callee filled it)
    body.insert(body.begin(), cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iStack_106"}}}, {"type", word}});
    body.push_back({{"node", "Return"}, {"value", name("iStack_106", word)}, {"expr", name("iStack_106", word)}});
    args[0]["$v"]["body"] = body;
    const auto [again, more] = cb::translate::ctree::call(found->second[2].fn, args.dump());
    CB_CHECK_EQ(again, 0);
    if (again != 0) return;
    const std::string with = cb::json::parse(more)["$t"][0].get<std::string>();
    CB_CHECK(with.find("codebreaker_rest [254];") != std::string::npos && with.find("codebreaker_frame.iStack_106") != std::string::npos);
    if (with.find("codebreaker_rest [254];") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, with);
});

// A text whose first bytes are set by themselves and which is then read on from the first is one object, up to its array: kept as locals of their own the
// compiler laid them out where it liked (NETDI's 35:2402, `path[0] = drive; path[1] = ':'; .. strlen(path)`).
CB_TEST("translate.native_l2.c_backend.a_text_walked_from_its_first_byte_is_in_the_packed_frame", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    cb::Json args = cb::json::parse(found->second[2].args);
    const cb::Json one = {{"kind", "class"}, {"name", "xunknown1"}}, near = {{"kind", "ptr"}, {"space", "near"}, {"to", one}};
    const cb::Json many = {{"kind", "array"}, {"elem", one}, {"count", 127}};
    const auto name = [](const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}};
    };
    const auto lit = [](int v) { return cb::Json{{"node", "Lit"}, {"value", v}, {"text", std::to_string(v)}, {"type", {{"kind", "i16"}}}}; };
    const auto set = [&](const cb::Json& to, const cb::Json& value) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", to}, {"value", value}}}};
    };
    const auto address = [&](const cb::Json& x) { return cb::Json{{"node", "Unary"}, {"op", "&"}, {"x", x}, {"type", near}}; };
    cb::Json body = cb::Json::array();
    for (const auto& [n, type] : std::vector<std::pair<std::string, cb::Json>>{{"pcVar8", near}, {"xStack_84", one}, {"xStack_83", one}, {"axStack_82", many}})
        body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}});
    body.push_back(set(name("xStack_84", one), lit(65)));
    body.push_back(set(name("xStack_83", one), lit(58)));
    cb::Json call = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}};
    call["args"] = cb::Json::array({name("axStack_82", many)});
    body.push_back({{"node", "ExprStmt"}, {"expr", call}});
    body.push_back(set(name("pcVar8", near), address(name("xStack_84", one))));
    body.push_back(set(name("pcVar8", near), {{"node", "Binary"}, {"op", "+"}, {"left", name("pcVar8", near)}, {"right", lit(1)}, {"type", near}}));
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    const auto head = c.find("  _Packed struct {\n"), first = c.find("axStack_84 [2];"), rest = c.find("axStack_82 [");
    CB_CHECK(head != std::string::npos && first != std::string::npos && rest != std::string::npos && head < first && first < rest);
});

// Fields set by themselves, with room between them, above a local whose address a pointer keeps are one record with it: USER's 21:17CE makes up the window
// metrics so and reads them through the pointer; as locals of their own Windows started with scroll bars 1736h wide.
CB_TEST("translate.native_l2.c_backend.a_record_kept_in_a_pointer_is_in_the_packed_frame", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    const cb::Json one = {{"kind", "class"}, {"name", "xunknown1"}}, near = {{"kind", "ptr"}, {"space", "near"}, {"to", one}}, word = {{"kind", "i16"}};
    const cb::Json four = {{"kind", "array"}, {"elem", one}, {"count", 4}};
    const auto name = [](const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}};
    };
    const auto set = [&](const cb::Json& to, const cb::Json& value) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", to}, {"value", value}}}};
    };
    const auto written = [&](bool read) {
        cb::Json args = cb::json::parse(found->second[2].args);
        cb::Json body = cb::Json::array();
        for (const auto& [n, type] : std::vector<std::pair<std::string, cb::Json>>{{"pcVar8", near}, {"iVar2", word}, {"axStack_56", four}, {"iStack_52", word}, {"iStack_20", word}})
            body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}});
        const cb::Json seven = {{"node", "Lit"}, {"value", 7}, {"text", "7"}, {"type", word}};
        body.push_back(set(name("iStack_52", word), seven));
        body.push_back(set(name("iStack_20", word), seven));
        body.push_back(set(name("pcVar8", near), name("axStack_56", read ? four : near)));   // (typed as it is used, too)
        body.push_back(set(name("iVar2", word), name("iStack_52", word)));
        if (read) body.push_back(set(name("iVar2", word), name("iStack_20", word)));
        args[0]["$v"]["body"] = body;
        const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : std::string();
    };
    const std::string c = written(false);
    CB_CHECK(c.find("codebreaker_frame.iStack_52 = 7;") != std::string::npos);
    CB_CHECK(c.find("codebreaker_frame.iStack_20 = 7;") != std::string::npos);
    CB_CHECK(c.find("codebreaker_rest [30];") != std::string::npos);
    CB_CHECK(written(true).find("codebreaker_frame") == std::string::npos);   // (nothing here is read through the pointer alone)
});

// Fields of different widths against a scalar whose address is passed on are one record with it (USER's 16:0CDE: a pointer's offset, then its selector and a
// count as one long); not one whose own address is taken.
CB_TEST("translate.native_l2.c_backend.fields_of_other_widths_beside_a_passed_scalar", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}};
    const auto name = [](const std::string& kind, const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", kind}, {"name", n}}}, {"type", type}};
    };
    const auto statement = [](const cb::Json& e) { return cb::Json{{"node", "ExprStmt"}, {"expr", e}}; };
    const auto set = [&](const cb::Json& to, int value) {
        const cb::Json number = {{"node", "Lit"}, {"value", value}, {"text", std::to_string(value)}, {"type", word}};
        return statement({{"node", "Assign"}, {"target", to}, {"value", number}});
    };
    const auto call = [&](const cb::Json& x) {
        const cb::Json at = {{"node", "Unary"}, {"op", "&"}, {"x", x}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", x["type"]}}}};
        return statement({{"node", "Call"}, {"fn", name("func", "sub_4_5708", {{"kind", "func"}, {"ret", word}})}, {"args", cb::Json::array({at})}, {"type", word}});
    };
    const auto written = [&](bool taken) {
        cb::Json args = cb::json::parse(found->second[2].args);
        cb::Json body = cb::Json::array();
        body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iStack_a"}}}, {"type", word}});
        body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iStack_8"}}}, {"type", wide}});
        body.push_back(set(name("local", "iStack_a", word), 1));
        body.push_back(set(name("local", "iStack_8", wide), 2));
        body.push_back(call(name("local", "iStack_a", word)));
        if (taken) body.push_back(call(name("local", "iStack_8", wide)));
        body.push_back(statement({{"node", "Assign"}, {"target", name("local", "iStack_a", word)}, {"value", name("local", "iStack_8", wide)}}));
        args[0]["$v"]["body"] = body;
        const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : std::string();
    };
    CB_CHECK(written(false).find("codebreaker_frame.iStack_8 = 2;") != std::string::npos);
    CB_CHECK(written(true).find("codebreaker_frame") == std::string::npos);
});

// A scalar whose address is passed on and the one against it are one object above a passed record as well, where that record has a field after it and so does not
// grow over them (COMMCTRL's 8:56D8, the headings of a list: its rectangle's right side was 26 bytes from its left one, and no heading was drawn).
CB_TEST("translate.native_l2.c_backend.a_passed_rectangle_above_a_record_that_ends_below_it", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, words = {{"kind", "array"}, {"elem", word}, {"count", 4}};
    const auto name = [](const std::string& kind, const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", kind}, {"name", n}}}, {"type", type}};
    };
    const auto statement = [](const cb::Json& e) { return cb::Json{{"node", "ExprStmt"}, {"expr", e}}; };
    const auto set = [&](const cb::Json& to, int value) {
        const cb::Json number = {{"node", "Lit"}, {"value", value}, {"text", std::to_string(value)}, {"type", word}};
        return statement({{"node", "Assign"}, {"target", to}, {"value", number}});
    };
    const auto call = [&](const cb::Json& x) {
        const cb::Json at = {{"node", "Unary"}, {"op", "&"}, {"x", x}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", x["type"]}}}};
        return statement({{"node", "Call"}, {"fn", name("func", "sub_4_5708", {{"kind", "func"}, {"ret", word}})}, {"args", cb::Json::array({at})}, {"type", word}});
    };
    const auto written = [&](bool field) {
        cb::Json args = cb::json::parse(found->second[2].args);
        cb::Json body = cb::Json::array();
        body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iStack_a"}}}, {"type", word}});
        body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iStack_8"}}}, {"type", wide}});
        body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "aiStack_22"}}}, {"type", words}});
        if (field) body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iStack_1a"}}}, {"type", word}});
        if (field) body.push_back(set(name("local", "iStack_1a", word), 3));
        body.push_back(call({{"node", "Index"}, {"arr", name("local", "aiStack_22", words)}, {"index", {{"node", "Lit"}, {"value", 0}, {"text", "0"}, {"type", word}}}, {"type", word}}));
        body.push_back(set(name("local", "iStack_a", word), 1));
        body.push_back(set(name("local", "iStack_8", wide), 2));
        body.push_back(call(name("local", "iStack_a", word)));
        body.push_back(statement({{"node", "Assign"}, {"target", name("local", "iStack_a", word)}, {"value", name("local", "iStack_8", wide)}}));
        args[0]["$v"]["body"] = body;
        const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status == 0 ? cb::json::parse(text)["$t"][0].get<std::string>() : std::string();
    };
    const std::string c = written(true);
    if (c.find("  int2 iStack_a;\n  int4 iStack_8;\n") == std::string::npos || c.find("codebreaker_frame.iStack_8 = 2;") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, c);
    // (a buffer with no field after it grows up to the frame's top, over them)
    if (written(false).find("int2 aiStack_22 [16];") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, written(false));
});

// A local in the room between two parts of the frame's record is a part of it as well (USER's 7:4D34, a menu item's text pointer).
CB_TEST("translate.native_l2.c_backend.a_local_in_the_room_of_a_record_is_part_of_it", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && found->second.size() == 3);
    if (found == l2cases_recorded().end() || found->second.size() != 3) return;
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, words = {{"kind", "array"}, {"elem", word}, {"count", 4}};
    const auto name = [](const std::string& kind, const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", kind}, {"name", n}}}, {"type", type}};
    };
    const auto statement = [](const cb::Json& e) { return cb::Json{{"node", "ExprStmt"}, {"expr", e}}; };
    const auto call = [&](const cb::Json& x) {
        return statement({{"node", "Call"}, {"fn", name("func", "sub_7_35B2", {{"kind", "func"}, {"ret", word}})}, {"args", cb::Json::array({x})}, {"type", word}});
    };
    cb::Json args = cb::json::parse(found->second[2].args), body = cb::Json::array();
    const std::vector<std::pair<std::string, cb::Json>> locals = {{"iStack_20", word}, {"iStack_1e", wide}, {"iStack_1a", word}, {"iStack_16", wide}, {"aiStack_10", words}};
    for (const auto& [n, type] : locals) body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}});
    for (const auto& [n, type] : locals)
        if (type != words) body.push_back(statement({{"node", "Assign"}, {"target", name("local", n, type)}, {"value", {{"node", "Lit"}, {"value", 2}, {"text", "2"}, {"type", word}}}}));
    body.push_back(call({{"node", "Unary"}, {"op", "&"}, {"x", name("local", "iStack_20", word)}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", word}}}}));
    body.push_back(call(name("local", "aiStack_10", words)));
    body.push_back(call(name("local", "iStack_1a", word)));   // (read as well as set)
    body.push_back(call(name("local", "iStack_16", wide)));
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[2].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string written = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK_EQ(written.find("codebreaker_frame.iStack_16 = 2;") != std::string::npos ? std::string() : written, std::string());
});

// A far pointer's own segment at its offset widened to a number plus k, through a pointer cast on the way, is the bytes k past it:
// SUWIN 8:0000 read the field at +6 of the record it was handed as `(T __far *)((int)(T __far *)p + 6)`, through segment 0.
CB_TEST("translate.native_l2.c_backend.a_far_pointers_own_segment_at_its_offset_plus_k_is_the_bytes_past_it", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_addresses");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    cb::Json args = cb::json::parse(found->second[0].args);
    const cb::Json wide = {{"kind", "i32"}}, word = {{"kind", "i16"}};
    const cb::Json far_ptr = {{"kind", "ptr"}, {"space", "far"}, {"to", wide}}, near_ptr = {{"kind", "ptr"}, {"space", "near"}, {"to", wide}};
    const cb::Json p = {{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", "p"}}}, {"type", far_ptr}};
    const cb::Json high = {{"node", "Cast"}, {"type", {{"kind", "class"}, {"name", "xunknown2"}}},
                           {"x", {{"node", "Binary"}, {"op", ">>"}, {"left", {{"node", "Cast"}, {"type", {{"kind", "u32"}}}, {"x", p}}},
                                  {"right", {{"node", "Lit"}, {"type", wide}, {"value", 16}, {"text", "0x10"}}}}}};
    const cb::Json low = {{"node", "Cast"}, {"type", word}, {"x", {{"node", "Cast"}, {"type", near_ptr}, {"x", p}}}};
    const cb::Json sum = {{"node", "Binary"}, {"op", "+"}, {"left", low}, {"right", {{"node", "Lit"}, {"type", wide}, {"value", 6}, {"text", "6"}}}};
    const cb::Json off = {{"node", "Cast"}, {"type", near_ptr}, {"x", sum}};
    const cb::Json mk = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}}}}}, {"args", cb::Json::array({high, off})}};
    cb::Json body = cb::Json::array();
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "p"}}}, {"type", far_ptr}});
    body.push_back({{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", {{"node", "Name"}, {"type", wide}, {"sym", {{"kind", "local"}, {"name", "a"}}}}},
                                                     {"value", {{"node", "Unary"}, {"op", "*"}, {"x", mk}}}}}});
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK(c.find("(uint1 __far *)p + 6") != std::string::npos);
    CB_CHECK(c.find("(int2)(") == std::string::npos);
});

// `(void *)(BYTE __far *)g`: the cast around a far one is far with it (L2 types it far). Written near, its offset went with DS for a segment: SUWIN's 4:2406
// gave lstrcmp its strings so. A cast L2 types near stays near.
CB_TEST("translate.native_l2.c_backend.a_far_cast_around_a_far_cast_is_written_far", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_addresses");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const auto written = [&](const char* space) {
        cb::Json args = cb::json::parse(found->second[0].args);
        const cb::Json byte = {{"kind", "u8"}}, dword = {{"kind", "u32"}};
        const cb::Json inner = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", byte}}},
                                {"x", {{"node", "Name"}, {"type", dword}, {"sym", {{"kind", "global"}, {"name", "g_2950"}}}}}};
        const cb::Json outer = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", space}, {"to", {{"kind", "void"}}}}}, {"x", inner}};
        const cb::Json call = {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "USER_430"}}}}}, {"args", cb::Json::array({outer})}};
        args[0]["$v"]["body"] = cb::Json::array({{{"node", "ExprStmt"}, {"expr", call}}});
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    CB_CHECK(written("far").find("USER_430((void __far *)(uint1 __far *)g_2950)") != std::string::npos);
    CB_CHECK(written("near").find("USER_430((void *)(uint1 __far *)g_2950)") != std::string::npos);
});

// A call through a pointer whose result is four bytes: the pointer is one to a function that returns a long (`code` returns an int, and the upper half was
// lost: SUWIN 2:8098). A two-byte result is `code`'s.
CB_TEST("translate.native_l2.c_backend.a_call_through_a_pointer_keeps_a_long_result", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_callee_pops");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const auto written = [&](const char* result) {
        cb::Json args = cb::json::parse(found->second[0].args);
        const cb::Json type = {{"kind", result}};
        const cb::Json pointer = {{"node", "Cast"}, {"type", {{"kind", "fnptr"}, {"space", "far"}, {"fn", {{"kind", "fn"}}}}},
                                  {"x", {{"node", "Name"}, {"type", {{"kind", "u32"}}}, {"sym", {{"kind", "global"}, {"name", "g_0f86"}}}}}};
        const cb::Json call = {{"node", "Call"}, {"type", type}, {"target", {{"node", "Unary"}, {"op", "*"}, {"x", pointer}}}, {"args", cb::Json::array()}};
        args[0]["$v"]["body"] = cb::Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "v"}}}, {"type", type}},
                                                 {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", {{"node", "Name"}, {"type", type}, {"sym", {{"kind", "local"}, {"name", "v"}}}}}, {"value", call}}}}});
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    // pcVar2 = (code *)g: declared as what is stored in it (SETUPX's 2:81E2, "Type mismatch")
    {
        cb::Json args = cb::json::parse(found->second[0].args);
        const cb::Json pointer = {{"kind", "fnptr"}, {"space", "far"}, {"fn", {{"kind", "fn"}}}};
        const cb::Json variable = {{"node", "Name"}, {"type", pointer}, {"sym", {{"kind", "local"}, {"name", "pcVar2"}}}};
        const cb::Json value = {{"node", "Cast"}, {"type", pointer}, {"x", {{"node", "Name"}, {"type", {{"kind", "u32"}}}, {"sym", {{"kind", "global"}, {"name", "g_0f86"}}}}}};
        args[0]["$v"]["body"] = cb::Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "pcVar2"}}}, {"type", pointer}},
                                                 {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", variable}, {"value", value}}}}});
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        const std::string c = status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
        CB_CHECK_EQ(c.find("code_callee_pops __far *pcVar2;") != std::string::npos ? std::string() : c, std::string());
    }
    const std::string wide = written("i32"), narrow = written("i16");
    CB_CHECK(wide.find("(*(code4") != std::string::npos);
    CB_CHECK(narrow.find("code4") == std::string::npos && narrow.find("code") != std::string::npos);
    if (wide.find("(*(code4") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, wide);
});

// The place of a message, given to a call with CS: a negative number is one in the upper half of the segment (SYSDETMG 2:9032), and one put in a
// variable that holds other values elsewhere is one where its assignment reaches only such arguments (2:0594).
CB_TEST("translate.native_l2.c_backend.a_place_in_the_code_segment_is_found_through_a_variable", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_code_segment_reads");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}};
    const auto name = [&](const char* n) { return cb::Json{{"node", "Name"}, {"type", word}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto lit = [&](int v, const char* text) { return cb::Json{{"node", "Lit"}, {"type", word}, {"value", v}, {"text", text}}; };
    const auto call = [&](const char* f, cb::Json args) {
        return cb::Json{{"node", "Call"}, {"type", word}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", f}}}}}, {"args", std::move(args)}};
    };
    const auto stmt = [](cb::Json e) { return cb::Json{{"node", "ExprStmt"}, {"expr", std::move(e)}}; };
    const auto set = [&](cb::Json value) { return stmt({{"node", "Assign"}, {"target", name("iVar4")}, {"value", std::move(value)}}); };
    const auto local = [&](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    cb::Json args = cb::json::parse(found->second[0].args);
    cb::Json body = cb::Json::array();
    body.push_back(local("iVar4", word));
    body.push_back(local("unaff_CS", {{"kind", "class"}, {"name", "xunknown2"}}));
    body.push_back(set(call("KERNEL_90", cb::Json::array())));
    body.push_back(set(lit(1000, "0x3e8")));   // (a count, passed on as one)
    body.push_back(stmt(call("sub_3_6154", cb::Json::array({name("iVar4")}))));
    body.push_back({{"node", "If"}, {"cond", call("KERNEL_15", cb::Json::array())}, {"then", cb::Json::array({set(lit(0x7b8, "0x7b8"))})},
                    {"orelse", cb::Json::array({set(lit(0x7a2, "0x7a2"))})}});
    body.push_back(stmt(call("_CATMSG", cb::Json::array({name("iVar4"), name("unaff_CS")}))));
    body.push_back(stmt(call("_CATMSG", cb::Json::array({lit(-0x7192, "-0x7192"), name("unaff_CS")}))));
    // (a far pointer's halves compared with one: SYSDETMG 5:7FDA; and a count compared with a number, 1001, which is none)
    for (const char* n : {"iVar5", "iVar6", "iVar7"}) {
        body.push_back(local(n, word));
        body.push_back(stmt({{"node", "Assign"}, {"target", name(n)}, {"value", call("KERNEL_90", cb::Json::array())}}));
    }
    const auto same = [&](cb::Json a, cb::Json b) { return cb::Json{{"node", "Binary"}, {"type", word}, {"op", "=="}, {"left", std::move(a)}, {"right", std::move(b)}}; };
    const auto sum = cb::Json{{"node", "Binary"}, {"type", word}, {"op", "+"}, {"left", name("iVar5")}, {"right", name("iVar6")}};
    const auto when = [&](cb::Json cond) {
        return cb::Json{{"node", "If"}, {"cond", std::move(cond)}, {"then", cb::Json::array({stmt(call("KERNEL_15", cb::Json::array()))})}, {"orelse", cb::Json::array()}};
    };
    body.push_back(when(same(name("iVar5"), lit(-0x7c64, "-0x7c64"))));
    body.push_back(when(same(name("unaff_CS"), sum)));
    body.push_back(when(same(name("iVar7"), lit(1001, "0x3e9"))));
    // (one made a word at a time in two variables, passed side by side: SYSDETMG 3:63D6)
    for (const char* n : {"iVar8", "iVar9"}) body.push_back(local(n, word));
    const auto put = [&](const char* n, cb::Json value) { return stmt({{"node", "Assign"}, {"target", name(n)}, {"value", std::move(value)}}); };
    body.push_back(put("iVar8", lit(0x612c, "0x612c")));
    body.push_back(put("iVar9", name("unaff_CS")));
    body.push_back(stmt(call("sub_3_62FC", cb::Json::array({name("iVar8"), name("iVar9")}))));
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const auto has = [&](int v) { return text.find("," + std::to_string(v) + "]") != std::string::npos; };   // (the places found: [node, offset])
    CB_CHECK(has(0x7b8) && has(0x7a2) && has(0x8e6e));
    CB_CHECK(!has(1000));
    CB_CHECK(has(0x839c) && !has(1001));
    CB_CHECK(has(0x612c));
    if (!has(0x7b8) || !has(0x8e6e)) cb::testing::record_failure(__FILE__, __LINE__, text.substr(0, 1500));
});

// A far pointer's whole value whose selector is one Windows exports (KERNEL's __F000H) names that selector: SYSDETMG 4:51A8 starts at 0xd0050000.
CB_TEST("translate.native_l2.c_backend.a_far_constant_names_its_imported_selector", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_selector_imports");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    std::string args = found->second[0].args;
    const std::size_t at = args.find("\"0xd0");
    CB_CHECK(at != std::string::npos);
    if (at == std::string::npos) return;
    // the same selector as a signed argument gives it: 0xd0nn is -0x2fxx (SYSDETMG 4:3924)
    {
        const int value = std::stoi(args.substr(at + 1, 6), nullptr, 16);
        std::string below = args;
        below.replace(at + 1, 6, std::format("-0x{:x}", 0x10000 - value));
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, below);
        CB_CHECK_EQ(status, 0);
        CB_CHECK_EQ(text.find("(&") != std::string::npos && text.find("-0x2f") == std::string::npos ? std::string() : text.substr(0, 1200), std::string());
    }
    // (the first of them, 0xD000, is -0x3000, and two make one long: NETDI's 36:03D4, SETUPX's 2:8348)
    {
        const std::string one = args.substr(at + 1, 6);
        const auto written = [&](const std::string& value, const std::string& as) {
            std::string other = args;
            other.replace(at + 1, 6, as);
            for (std::size_t p; !value.empty() && (p = other.find(one)) != std::string::npos;) other.replace(p, 6, value);
            return cb::translate::ctree::call(found->second[0].fn, other).second;
        };
        const std::string twice = std::format("-0x{:x}", 0x100000000 - (std::stoll(one, nullptr, 16) << 16 | std::stoll(one, nullptr, 16)));
        const std::string text = written("", twice);
        CB_CHECK(text.find("CONCAT22(FP_") != std::string::npos && text.find(",FP_") != std::string::npos);
    }
    args.insert(at + 7, "1234");
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args);
    CB_CHECK_EQ(status, 0);
    CB_CHECK(text.find("CONCAT22(FP_") != std::string::npos && text.find(",0x1234)") != std::string::npos);
    if (text.find("CONCAT22(FP_") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, text.substr(0, 1200));
});

// A near pointer kept in the frame that walks a table in the frame reads it through ss: in a library (SYSDETMG's 4:232A); one that is set to something else too,
// and one in a program, whose SS is its DS, are read as they were.
CB_TEST("translate.native_l2.c_backend.a_near_pointer_into_the_frame_is_read_through_ss", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, table = {{"kind", "array"}, {"elem", word}, {"count", 4}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto stmt = [](cb::Json t, cb::Json v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    const cb::Json w = name("w", word);
    const cb::Json one = {{"node", "Lit"}, {"type", word}, {"value", 1}, {"text", "1"}};
    const auto written = [&](bool library, bool elsewhere, bool passed = false) {
        // (what L2 says of a pointer that is one into the stack here and one into the data there)
        const cb::Json near_word = {{"kind", "ptr"}, {"space", "near"}, {"seg", elsewhere ? "unknown" : "ss"}, {"to", word}}, p = name("puStack_8", near_word);
        const cb::Json place = {{"node", "Cast"}, {"type", near_word}, {"x", {{"node", "Lit"}, {"type", word}, {"value", 0x200}, {"text", "0x200"}}}};
        cb::Json args = cb::json::parse(found->second[0].args);
        cb::Json body = cb::Json::array({local("auStack_1c", table), local("puStack_8", near_word), local("w", word), stmt(p, name("auStack_1c", table)),
                                         stmt(w, {{"node", "Unary"}, {"access", {{"bytes", 2}, {"space", "near"}, {"segment", "ss"}}}, {"op", "*"}, {"type", word}, {"x", p}}),
                                         stmt(p, {{"node", "Binary"}, {"op", "+"}, {"type", near_word}, {"left", p}, {"right", one}})});
        if (elsewhere) body.push_back(stmt(p, place));
        const cb::Json far_word = {{"kind", "ptr"}, {"space", "far"}, {"to", word}};
        body.insert(body.begin(), local("puVar1", far_word));
        body.push_back(stmt(name("puVar1", far_word), p));
        if (passed) body.push_back({{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"type", word}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}},
                                                                    {"args", cb::Json::array({name("auStack_1c", table)})}}}});
        args[0]["$v"]["body"] = body;
        args.back()["stack_apart"] = library;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const std::string c = written(true, false);
    CB_CHECK_EQ(c.find("__based(__segname(\"_STACK\")) *)puStack_8)") != std::string::npos ? std::string() : c, std::string());
    // (set to a place in the data after that: through SS before, through DS from there on -- NETDI's 36:3148)
    const std::string both = written(true, true);
    CB_CHECK_EQ(both.find("w = *((uint2 __based(__segname(\"_STACK\")) *)puStack_8)") != std::string::npos ? std::string() : both, std::string());
    // (the table handed on, a buffer the pointer's own place is part of: NETDI's 8:1034)
    const std::string part = written(true, false, true);
    CB_CHECK_EQ(part.find("w = *((uint2 __based(__segname(\"_STACK\")) *)(*(uint2 * *)(") != std::string::npos ? std::string() : part, std::string());
    CB_CHECK(written(false, false).find("_STACK") == std::string::npos);
    // (and made far, it has SS for its segment: NETDI's 35:0D48)
    CB_CHECK_EQ(c.find("puVar1 = ((uint2 __far *)MK_FP(codebreaker_ss(), puStack_8));") != std::string::npos ? std::string() : c, std::string());
    CB_CHECK_EQ(part.find("puVar1 = ((uint2 __far *)MK_FP(codebreaker_ss(), (*(uint2 * *)(") != std::string::npos ? std::string() : part, std::string());
    CB_CHECK(written(true, true).find("codebreaker_ss()") == std::string::npos);
});

// A byte in a word whose upper half is AH as the function was entered is the byte (SYSDETMG 5:D882, a char function); where in_AX is read whole it stays.
CB_TEST("translate.native_l2.c_backend.the_upper_half_of_a_byte_in_ax_is_not_the_callers", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_addresses");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, byte = {{"kind", "u8"}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto stmt = [](cb::Json t, cb::Json v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    const cb::Json high = {{"node", "Cast"}, {"type", {{"kind", "char"}}},
                           {"x", {{"node", "Binary"}, {"op", ">>"}, {"type", word}, {"left", {{"node", "Cast"}, {"type", word}, {"x", name("in_AX", word)}}},
                                  {"right", {{"node", "Lit"}, {"type", word}, {"value", 8}, {"text", "8"}}}}}};
    const cb::Json joined = {{"node", "Call"}, {"type", word}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "CONCAT11"}}}}},
                             {"args", cb::Json::array({high, name("b", byte)})}};
    const auto written = [&](bool whole) {
        cb::Json args = cb::json::parse(found->second[0].args);
        cb::Json body = cb::Json::array({local("in_AX", word), local("b", byte), local("w", word), stmt(name("w", word), joined)});
        if (whole) body.push_back(stmt(name("w", word), name("in_AX", word)));
        args[0]["$v"]["body"] = body;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const std::string alone = written(false), read = written(true);
    CB_CHECK(alone.find("CONCAT11") == std::string::npos && alone.find("w = ((uint2)(uint1)(b));") != std::string::npos);
    CB_CHECK(read.find("CONCAT11") != std::string::npos);
    if (alone.find("CONCAT11") != std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, alone);
});

// ((a || b) && c) as the right half of a condition: its brackets stay, or && takes b (SYSDETMG's DMSREGHW refused every device given no key).
CB_TEST("translate.native_l2.c_backend.an_or_before_an_and_keeps_its_brackets", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_addresses");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, truth = {{"kind", "bool"}};
    const auto name = [&](const char* n) { return cb::Json{{"node", "Name"}, {"type", word}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto two = [&](const char* op, cb::Json l, cb::Json r) {
        return cb::Json{{"node", "Binary"}, {"op", op}, {"type", truth}, {"left", std::move(l)}, {"right", std::move(r)}};
    };
    const auto in = [](cb::Json x) { return cb::Json{{"node", "Paren"}, {"x", std::move(x)}}; };
    const auto written = [&](const char* inner, const char* join) {
        const cb::Json pair = two(inner, name("wa"), name("wb"));
        const cb::Json test = two("||", in(name("wd")), in(two(join, in(pair), in(name("wc")))));
        cb::Json args = cb::json::parse(found->second[0].args);
        cb::Json body = cb::Json::array();
        for (const char* n : {"wa", "wb", "wc", "wd"}) body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", word}});
        body.push_back({{"node", "If"}, {"cond", test}, {"then", cb::Json::array({{{"node", "Return"}}})}});
        args[0]["$v"]["body"] = body;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const std::string mixed = written("||", "&&");
    CB_CHECK(mixed.find("((wa || wb) && (wc))") != std::string::npos);
    if (mixed.find("((wa || wb) && (wc))") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, mixed);
    CB_CHECK(written("&&", "||").find("(wa && wb || (wc))") != std::string::npos);   // (&& binds first there: as before)
});

// ... and where L2 says which segment the instruction read, that is the answer, whatever the pointer was set to: here to what a call gives, which no text tells.
CB_TEST("translate.native_l2.c_backend.a_near_read_is_in_the_segment_l2_states", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, near_word = {{"kind", "ptr"}, {"space", "near"}, {"to", word}}, table = {{"kind", "array"}, {"elem", word}, {"count", 4}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto stmt = [](cb::Json t, cb::Json v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    const cb::Json one = {{"node", "Unary"}, {"op", "*"}, {"type", word}, {"x", name("puStack_8", near_word)}};
    const auto written = [&](const char* segment, bool of_the_frame, cb::Json read) {
        cb::Json args = cb::json::parse(found->second[0].args);
        if (segment != nullptr) read["access"] = {{"bytes", 2}, {"space", "near"}, {"segment", segment}};
        const cb::Json given = {{"node", "Call"}, {"type", near_word}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}, {"args", cb::Json::array()}};
        args[0]["$v"]["body"] = cb::Json::array({local("auStack_1c", table), local("puStack_8", near_word), local("w", word),
                                                 stmt(name("puStack_8", near_word), of_the_frame ? name("auStack_1c", table) : given), stmt(name("w", word), read)});
        args.back()["stack_apart"] = true;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const auto through_ss = [](const std::string& c) { return c.find("w = *((uint2 __based(__segname(\"_STACK\")) *)puStack_8)") != std::string::npos; };
    CB_CHECK(through_ss(written("ss", false, one)));
    CB_CHECK(!through_ss(written("ds", true, one)));
    CB_CHECK(!through_ss(written(nullptr, true, one)));   // (nothing stated: nothing guessed from what the pointer was set to)
    // An element, through a cast whose type has the core's four bytes (the loop of MNMSHCO's 7:68C8 compares `((char *)p)[2]`, `[1]` and `*(char *)p`).
    const cb::Json cast = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", word}}}, {"x", name("puStack_8", near_word)}};
    const cb::Json second = {{"node", "Index"}, {"type", word}, {"arr", cast}, {"index", {{"node", "Lit"}, {"type", word}, {"value", 2}}}};
    CB_CHECK(written("ss", false, second).find("__based(__segname(\"_STACK\")) *)(uint2 *)puStack_8)") != std::string::npos);
    CB_CHECK(written("ds", true, second).find("_STACK") == std::string::npos);
    // An element from the address of a local on, `(&x)[2]`: the compiler takes that address for one in DS (SETUPX's 3:4482).
    const cb::Json from = {{"node", "Paren"}, {"x", {{"node", "Unary"}, {"op", "&"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", word}}}, {"x", name("w", word)}}}};
    const cb::Json element = {{"node", "Index"}, {"type", word}, {"arr", from}, {"index", {{"node", "Lit"}, {"type", word}, {"value", 2}}}};
    CB_CHECK(written("ss", false, element).find("_STACK") != std::string::npos);
});

// What a function reads of its caller's frame is still told by where it is once L2 says it is in SS (GDI's 4:03E6 gives its results that way).
CB_TEST("translate.native_l2.c_backend.a_callers_frame_is_told_when_its_segment_is_stated", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_caller_frame_slots");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end()) return;
    int told = 0;
    for (const auto& one : found->second) {
        const std::string before = cb::translate::ctree::call(one.fn, one.args).second;
        if (before.find("*frame_") == std::string::npos) continue;
        cb::Json args = cb::json::parse(one.args);
        const std::function<void(cb::Json&)> state = [&](cb::Json& n) {
            if (n.is_object() && n.contains("node") && n["node"] == "Unary" && n.contains("op") && n["op"] == "*") n["access"] = {{"bytes", 2}, {"space", "near"}, {"segment", "ss"}};
            if (n.is_structured())
                for (auto& [key, kid] : n.items()) state(kid);
        };
        state(args);
        args.back()["stack_apart"] = true;
        const std::string after = cb::translate::ctree::call(one.fn, args.dump()).second;
        CB_CHECK(after.find("*frame_") != std::string::npos);
        ++told;
    }
    CB_CHECK(told > 0);
});

// ... and so is a place between the fields of the record it points at, which is written as so many bytes past it (SYSDETMG's sub_5_8EFA: `mov ss:[si+8], 3FFh`).
CB_TEST("translate.native_l2.c_backend.an_unnamed_field_of_a_record_in_the_frame_is_read_through_ss", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, dword = {{"kind", "u32"}}, bytes = {{"kind", "ptr"}, {"space", "near"}, {"to", {{"kind", "u8"}}}};
    const cb::Json table = {{"kind", "array"}, {"elem", word}, {"count", 16}}, record = {{"kind", "ptr"}, {"space", "near"}, {"to", word}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto stmt = [](cb::Json t, cb::Json v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    const cb::Json field = {{"node", "Select"}, {"obj", {{"node", "Unary"}, {"op", "*"}, {"x", name("puStack_8", record)}}}, {"sym", {{"kind", "field"}, {"name", "field_0x8"}}}, {"type", {{"kind", "u8"}}}};
    const cb::Json place = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", dword}}}, {"x", {{"node", "Unary"}, {"op", "&"}, {"x", field}, {"type", bytes}}}};
    cb::Json args = cb::json::parse(found->second[0].args);
    args[0]["$v"]["body"] = cb::Json::array({local("auStack_62", table), local("puStack_8", record), stmt(name("puStack_8", record), name("auStack_62", table)),
                                             stmt({{"node", "Unary"}, {"access", {{"bytes", 4}, {"space", "near"}, {"segment", "ss"}}}, {"op", "*"}, {"type", dword}, {"x", place}}, {{"node", "Lit"}, {"type", dword}, {"value", 0x3ff}, {"text", "0x3ff"}})});
    args.back()["stack_apart"] = true;
    args.back()["selector_structs"] = true;
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK_EQ(c.find("*((uint4 __based(__segname(\"_STACK\")) *)") != std::string::npos ? std::string() : c, std::string());
});

// ... and a pointer set to such a place of a record that is a local holds a place in the frame: copied to a far one, it has SS (NETDI's 36:15F8).
CB_TEST("translate.native_l2.c_backend.a_place_between_the_fields_of_a_local_is_in_the_frame", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, near = {{"kind", "ptr"}, {"space", "near"}, {"seg", "ss"}, {"to", word}}, far = {{"kind", "ptr"}, {"space", "far"}, {"to", word}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto stmt = [](cb::Json t, cb::Json v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    const cb::Json field = {{"node", "Select"}, {"obj", name("xStack_80", word)}, {"sym", {{"kind", "field"}, {"name", "field_0x8"}}}, {"type", {{"kind", "u8"}}}};
    const cb::Json place = {{"node", "Cast"}, {"type", near}, {"x", {{"node", "Unary"}, {"op", "&"}, {"x", field}, {"type", near}}}};
    cb::Json args = cb::json::parse(found->second[0].args);
    args[0]["$v"]["body"] = cb::Json::array({local("xStack_80", word), local("puVar4", near), local("puVar1", far), stmt(name("puVar4", near), place), stmt(name("puVar1", far), name("puVar4", near)),
                                             stmt({{"node", "Unary"}, {"op", "*"}, {"type", word}, {"x", name("puVar1", far)}}, {{"node", "Lit"}, {"type", word}, {"value", 0}, {"text", "0"}})});
    args.back()["stack_apart"] = true;
    args.back()["selector_structs"] = true;
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK_EQ(c.find("puVar1 = ((uint2 __far *)MK_FP(codebreaker_ss(), puVar4));") != std::string::npos ? std::string() : c, std::string());
});

// ... and one stepped in a near pointer between two uses of a far one, which holds places in the frame alone, has SS when it is put back (NETDI's 39:24C2);
// where the far one is also set from elsewhere, nothing is known of its segment.
CB_TEST("translate.native_l2.c_backend.a_far_pointer_into_the_frame_stepped_as_a_near_one", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, into_frame = {{"kind", "ptr"}, {"space", "near"}, {"seg", "ss"}, {"to", word}}, far = {{"kind", "ptr"}, {"space", "far"}, {"to", word}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto stmt = [](cb::Json t, cb::Json v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    const cb::Json one = {{"node", "Lit"}, {"type", word}, {"value", 1}, {"text", "1"}};
    const cb::Json place = {{"node", "Unary"}, {"op", "&"}, {"x", name("xStack_80", word)}, {"type", into_frame}};
    const auto made = [&](bool elsewhere) {
        cb::Json near = into_frame;
        if (elsewhere) near["seg"] = "unknown";   // (what L2 says of one that is made from either)
        cb::Json args = cb::json::parse(found->second[0].args);
        cb::Json body = cb::Json::array({local("xStack_80", word), local("puVar8", near), local("puVar7", far), local("puVar9", far), stmt(name("puVar7", far), place)});
        if (elsewhere) body.push_back(stmt(name("puVar7", far), name("puVar9", far)));
        body.push_back(stmt(name("puVar8", near), {{"node", "Binary"}, {"op", "+"}, {"type", far}, {"left", name("puVar7", far)}, {"right", one}}));
        body.push_back(stmt(name("puVar7", far), {{"node", "Cast"}, {"type", far}, {"x", name("puVar8", near)}}));
        body.push_back(stmt({{"node", "Unary"}, {"op", "*"}, {"type", word}, {"x", name("puVar7", far)}}, one));
        body.push_back(stmt(name("puVar7", far), {{"node", "Binary"}, {"op", "+"}, {"type", near}, {"left", name("puVar7", far)}, {"right", name("xStack_80", word)}}));
        args[0]["$v"]["body"] = std::move(body);
        args.back()["stack_apart"] = true;
        args.back()["selector_structs"] = true;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const std::string c = made(false), other = made(true);
    CB_CHECK_EQ(c.find("puVar7 = ((uint2 __far *)MK_FP(codebreaker_ss(), puVar8));") != std::string::npos ? std::string() : c, std::string());
    CB_CHECK_EQ(c.find("puVar7 = puVar7 + xStack_80;") != std::string::npos ? std::string() : c, std::string());   // (it keeps its own)
    CB_CHECK_EQ(other.find("codebreaker_ss()") == std::string::npos ? std::string() : other, std::string());
});

// Read through a far pointer, a cast is a far one also where it points at far pointers (SYSDETMG's sub_2_2B90: `*(WORD __far * *)((int __far *)MK_FP(s, p + 2))`
// is a near pointer, and read the word at p + 4 of DS).
CB_TEST("translate.native_l2.c_backend.a_far_pointer_read_through_a_far_pointer", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_reads");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "i16"}};
    const auto ptr = [](const char* space, const cb::Json& to) { return cb::Json{{"kind", "ptr"}, {"space", space}, {"to", to}}; };
    const auto name = [&](const char* n, const cb::Json& type) { return cb::Json{{"node", "Name"}, {"type", type}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const cb::Json made = {{"node", "Call"},
                           {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "MK_FP"}}}}},
                           {"args", cb::Json::array({name("s", word), name("o", word)})}};
    const auto written = [&](const cb::Json& place, bool times = false) {
        const cb::Json far_pointer = ptr("far", word);
        cb::Json read = {{"node", "Unary"}, {"op", "*"}, {"x", {{"node", "Cast"}, {"type", ptr("far", times ? word : far_pointer)}, {"x", place}}}};
        if (times) read = {{"node", "Binary"}, {"op", "*"}, {"left", name("b", word)}, {"right", {{"node", "Cast"}, {"type", {{"kind", "i32"}}}, {"x", {{"node", "Cast"}, {"type", word}, {"x", read}}}}}};
        cb::Json args = cb::json::parse(found->second[0].args);
        args[0]["$v"]["body"] = cb::Json::array({{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", name("q", far_pointer)}, {"value", read}}}}});
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const auto holds = [&](const std::string& text, const char* what) {
        CB_CHECK(text.find(what) != std::string::npos);
        if (text.find(what) == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, text);
    };
    holds(written(made), "__far * __far *)");
    // (what a number is multiplied by, through two casts, `b * (long)(int)*(int *)far`: near once, so the word came from DS)
    holds(written(made, true), "*(int2 __far *)(");
});

// A byte argument pushed in a word whose upper half a call left (mov al, x / push ax after one) is the byte; where that half is read elsewhere it stays.
CB_TEST("translate.native_l2.c_backend.a_byte_argument_is_not_given_what_a_call_left_in_ah", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_addresses");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, byte = {{"kind", "u8"}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto call = [&](const char* n, cb::Json args) {
        return cb::Json{{"node", "Call"}, {"type", word}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", n}}}}}, {"args", std::move(args)}};
    };
    const auto written = [&](bool elsewhere) {
        cb::Json args = cb::json::parse(found->second[0].args);
        const cb::Json joined = call("CONCAT11", cb::Json::array({name("extraout_AH", byte), name("b", byte)}));
        cb::Json body = cb::Json::array({local("extraout_AH", byte), local("b", byte), {{"node", "ExprStmt"}, {"expr", call("sub_5_2A70", cb::Json::array({joined}))}}});
        if (elsewhere) body.push_back({{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", name("b", byte)}, {"value", name("extraout_AH", byte)}}}});
        args[0]["$v"]["body"] = body;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const auto body_as = [&](cb::Json body) {
        cb::Json args = cb::json::parse(found->second[0].args);
        args[0]["$v"]["body"] = std::move(body);
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const auto lit = [](int v, const cb::Json& t) { return cb::Json{{"node", "Lit"}, {"type", t}, {"value", v}}; };
    const auto set = [](const cb::Json& t, const cb::Json& v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", t}, {"value", v}}}}; };
    // xVar2 = 0; xVar2 = extraout_AH; f(CONCAT11(xVar2, b)): the half is only ever handed on
    const std::string phi = body_as(cb::Json::array({local("extraout_AH", byte), local("xVar2", byte), local("b", byte), set(name("xVar2", byte), lit(0, byte)),
        set(name("xVar2", byte), name("extraout_AH", byte)),
        {{"node", "ExprStmt"}, {"expr", call("sub_5_2A70", cb::Json::array({call("CONCAT11", cb::Json::array({name("xVar2", byte), name("b", byte)}))}))}}}));
    CB_CHECK_EQ(phi.find("= extraout_AH") == std::string::npos ? std::string() : phi, std::string());
    // int21(CONCAT11(0x19, in_AL)): DOS takes no AL there; read elsewhere too, it is somebody's
    const auto dos = [&](bool elsewhere) {
        cb::Json body = cb::Json::array({local("in_AL", byte), local("b", byte),
            {{"node", "ExprStmt"}, {"expr", call("int21", cb::Json::array({call("CONCAT11", cb::Json::array({lit(0x19, byte), name("in_AL", byte)}))}))}}});
        if (elsewhere) body.push_back(set(name("b", byte), name("in_AL", byte)));
        return body_as(body);
    };
    CB_CHECK_EQ(dos(false).find("in_AL)") == std::string::npos ? std::string() : dos(false), std::string());
    CB_CHECK(dos(true).find("in_AL)") != std::string::npos);
    // iStack_2 = unaff_BP + 1: a far prologue's save, which nothing reads; read, it stays
    const auto saves = [&](bool elsewhere) {
        const cb::Json odd = {{"node", "Binary"}, {"op", "+"}, {"type", word}, {"left", name("unaff_BP", word)}, {"right", lit(1, word)}};
        cb::Json body = cb::Json::array({local("unaff_BP", word), local("iStack_2", word), local("w", word), set(name("iStack_2", word), odd)});
        if (elsewhere) body.push_back(set(name("w", word), name("iStack_2", word)));
        return body_as(body);
    };
    CB_CHECK_EQ(saves(false).find("unaff_BP + ") == std::string::npos ? std::string() : saves(false), std::string());
    CB_CHECK(saves(true).find("unaff_BP + ") != std::string::npos);
    // xStack_a == (char *)0xffffffff, xStack_a a number of four bytes
    {
        const cb::Json four = {{"kind", "u32"}}, text = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "char"}}}};
        const cb::Json minus = {{"node", "Cast"}, {"type", text}, {"x", {{"node", "Lit"}, {"type", four}, {"value", 0xFFFFFFFFu}, {"text", "0xffffffff"}}}};
        const auto whole = l2cases_recorded().find("c_backend/moved_buffer_fields");
        CB_CHECK(whole != l2cases_recorded().end() && !whole->second.empty());
        if (whole == l2cases_recorded().end() || whole->second.empty()) return;
        cb::Json args = cb::json::parse(whole->second[0].args);
        args[0]["$v"]["body"] = cb::Json::array({local("xStack_a", four), local("w", word),
            set(name("w", word), {{"node", "Binary"}, {"op", "=="}, {"type", word}, {"left", name("xStack_a", four)}, {"right", minus}})});
        const auto [status, out] = cb::translate::ctree::call(whole->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        const std::string c = status != 0 ? std::string() : cb::json::parse(out)["$t"][0].get<std::string>();
        CB_CHECK_EQ(c.find("xStack_a == (uint4)0xffffffff") != std::string::npos ? std::string() : c, std::string());
        // (declared a far pointer by the time it is written: 33:0000)
        args[0]["$v"]["body"] = cb::Json::array({local("xStack_a", {{"kind", "class"}, {"name", "xunknown4"}}), local("w", word), set(name("xStack_a", text), name("p", text)),
            set(name("w", word), {{"node", "Unary"}, {"op", "*"}, {"type", {{"kind", "char"}}}, {"x", name("xStack_a", text)}}),
            set(name("w", word), {{"node", "Binary"}, {"op", "=="}, {"type", word}, {"left", name("xStack_a", text)}, {"right", minus}})});
        const auto [again, far] = cb::translate::ctree::call(whole->second[0].fn, args.dump());
        CB_CHECK_EQ(again, 0);
        const std::string f = again != 0 ? std::string() : cb::json::parse(far)["$t"][0].get<std::string>();
        CB_CHECK_EQ((f.find("__far *xStack_a;") != std::string::npos) == (f.find("xStack_a == (void __far *)0xffffffff") != std::string::npos) ? std::string() : f, std::string());
    }
    const std::string alone = written(false), read = written(true);
    CB_CHECK(alone.find("sub_5_2A70(((uint2)(uint1)(b)))") != std::string::npos);
    CB_CHECK(read.find("CONCAT11(extraout_AH") != std::string::npos);
    if (alone.find("CONCAT11") != std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, alone);
});

// p = array on the stack; *p: in a library, whose stack is not in DS, p is far (SYSDETMG's 3:D29E read its table of ports from the data segment).
CB_TEST("translate.native_l2.c_backend.a_pointer_into_the_frame_is_far_where_the_stack_is_apart", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_addresses");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json word = {{"kind", "u16"}}, pointer = {{"kind", "ptr"}, {"space", "near"}, {"to", word}}, array = {{"kind", "array"}, {"elem", word}, {"count", 6}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto stmt = [](cb::Json t, cb::Json v) { return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; };
    const auto written = [&](bool apart, bool elsewhere) {
        cb::Json args = cb::json::parse(found->second[0].args);
        cb::Json body = cb::Json::array({local("auStack_20", array), local("puVar5", pointer), local("w", word), stmt(name("puVar5", pointer), name("auStack_20", array)),
                                         stmt(name("w", word), {{"node", "Unary"}, {"op", "*"}, {"type", word}, {"x", name("puVar5", pointer)}})});
        if (elsewhere) body.push_back(stmt(name("puVar5", pointer), {{"node", "Cast"}, {"type", pointer}, {"x", {{"node", "Lit"}, {"type", word}, {"value", 0x50}, {"text", "0x50"}}}}));
        args[0]["$v"]["body"] = body;
        args.back()["stack_apart"] = apart;
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const std::string far = written(true, false);
    CB_CHECK(far.find("__far *puVar5") != std::string::npos);
    CB_CHECK(written(false, false).find("__far *puVar5") == std::string::npos);
    CB_CHECK(written(true, true).find("__far *puVar5") == std::string::npos);   // (also set to a place in the data segment: near)
});

// `*(int **)a1` with a1 a far pointer reads through a1's segment, as `*(int *)a1` does: SYSDETMG 2:830A read the head of its list through DS.
CB_TEST("translate.native_l2.c_backend.a_far_parameter_cast_to_a_pointer_to_a_pointer_stays_far", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_far_addresses");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    cb::Json args = cb::json::parse(found->second[0].args);
    const cb::Json near_int = {{"kind", "ptr"}, {"space", "near"}, {"to", {{"kind", "i16"}}}};
    const cb::Json far_void = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "void"}}}};
    const auto name = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
    const cb::Json read = {{"node", "Unary"}, {"op", "*"}, {"type", near_int},
                           {"x", {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", near_int}}}, {"x", name("p", far_void)}}}};
    args[0]["$v"]["body"] = cb::Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "p"}}}, {"type", far_void}},
                                             {{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "q"}}}, {"type", near_int}},
                                             {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", name("q", near_int)}, {"value", read}}}}});
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK(c.find("(int2 * __far *)p") != std::string::npos);
    if (c.find("(int2 * __far *)p") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, c);
});

// What the 16-bit back end writes for a body of its own: `locals` with their types, then `body`.
namespace {
std::string sixteen_bit_body(const std::vector<std::pair<const char*, cb::Json>>& locals, const cb::Json& body, const char* with = "c_backend/moved_far_addresses",
                             const cb::Json& facts = cb::Json::object()) {
    const auto found = l2cases_recorded().find(with);
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return {};
    cb::Json args = cb::json::parse(found->second[0].args), all = cb::Json::array();
    for (const auto& [key, value] : facts.items()) args.back()[key] = value;
    for (const auto& [n, t] : locals) all.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}});
    for (const auto& s : body) all.push_back(s);
    args[0]["$v"]["body"] = all;
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    if (status != 0) cb::testing::record_failure(__FILE__, __LINE__, text);
    return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
}
cb::Json local_name(const char* n, const cb::Json& t) { return {{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; }
cb::Json assigned(cb::Json t, cb::Json v) { return {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", std::move(t)}, {"value", std::move(v)}}}}; }
void has(const std::string& c, const std::string& part) {
    if (c.find(part) == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, "no " + part + " in: " + c);
}
}  // namespace

// char buf[8] = "": the first byte set, the others cleared from the second on, and the address of the first handed over -- one buffer (NETDI's 35:0D48).
CB_TEST("translate.native_l2.c_backend.a_buffers_first_byte_and_its_others_are_one", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json byte = {{"kind", "char"}}, near_byte = {{"kind", "ptr"}, {"space", "near"}, {"to", byte}}, rest = {{"kind", "array"}, {"elem", byte}, {"count", 7}};
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    cb::Json args = cb::json::parse(found->second[0].args);
    const cb::Json zero = {{"node", "Lit"}, {"type", byte}, {"value", 0}, {"text", "0"}};
    const cb::Json first = {{"node", "Unary"}, {"op", "&"}, {"type", near_byte}, {"x", local_name("cStack_a", byte)}};
    args[0]["$v"]["body"] = cb::Json::array({local("cStack_a", byte), local("acStack_9", rest), local("p", near_byte), assigned(local_name("cStack_a", byte), zero),
        assigned(local_name("p", near_byte), local_name("acStack_9", rest)),
        {{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"type", byte}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}, {"args", cb::Json::array({first})}}}}});
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    const std::string c = status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    has(c, "_Packed struct {");
    has(c, "codebreaker_frame.cStack_a = 0;");
    has(c, "codebreaker_frame.acStack_9;");
    // (and with a word of it set by itself between the two: SETUPX's 22:38A4)
    const cb::Json two = {{"kind", "i16"}}, five = {{"kind", "array"}, {"elem", byte}, {"count", 5}};
    cb::Json& body = args[0]["$v"]["body"];
    body[1] = local("acStack_7", five);
    body.insert(body.begin(), local("iStack_9", two));
    body[5] = assigned(local_name("iStack_9", two), zero);
    const auto [again, more] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(again, 0);
    const std::string m = again != 0 ? std::string() : cb::json::parse(more)["$t"][0].get<std::string>();
    has(m, "codebreaker_frame.cStack_a = 0;");
    has(m, "codebreaker_frame.iStack_9 = 0;");
});

// A far pointer to a buffer of the frame, stored whole in the frame: SS is stored with it, and not before the first call given the buffer too, which the
// pointer's old segment may still be read by (SETUPX's 4:8094).
CB_TEST("translate.native_l2.c_backend.a_far_pointer_stored_whole_has_its_segment", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_stack_segment_stores");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json byte = {{"kind", "char"}}, word = {{"kind", "i16"}}, far_byte = {{"kind", "ptr"}, {"space", "far"}, {"to", byte}}, near_byte = {{"kind", "ptr"}, {"space", "near"}, {"to", byte}};
    const cb::Json ten = {{"kind", "array"}, {"elem", byte}, {"count", 22}};
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    const auto call = [&](const char* n, const cb::Json& a) {
        return cb::Json{{"node", "Call"}, {"type", {{"kind", "u32"}}}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", n}}}}}, {"args", a}};
    };
    const cb::Json ss = local_name("unaff_SS", word), buffer = local_name("acStack_18", ten), at = local_name("_pcStack_a", far_byte);
    cb::Json args = cb::json::parse(found->second[0].args);
    args[3]["ss_stores"] = cb::Json::array({8});
    args[0]["$v"]["body"] = cb::Json::array({local("unaff_SS", word), local("acStack_18", ten), local("pcStack_a", near_byte),
        {{"node", "ExprStmt"}, {"expr", call("g", cb::Json::array({buffer, ss, at}))}},
        assigned(at, {{"node", "Cast"}, {"type", far_byte}, {"x", call("CONCAT22", cb::Json::array({ss, buffer}))}})});
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    const std::string c = status != 0 ? text : cb::json::parse(text)["$t"][0].get<std::string>();
    has(c, "CONCAT22(unaff_SS,");
    if (c.find("0x10)) = unaff_SS;") != std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, c);
});

// A local of a type not known, which is an unsigned number, that the original compares and divides as a signed one (SETUPX's 2:3ECC: a progress bar's
// lengths, asked `-1 < xStack_a`) is declared signed; one with other uses, and a selector, stay as they are.
CB_TEST("translate.native_l2.c_backend.a_local_used_as_a_signed_number_is_declared_as_one", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_buffer_fields");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const cb::Json unknown = {{"kind", "class"}, {"name", "xunknown4"}}, number = {{"kind", "i32"}}, plain = {{"kind", "u32"}}, half = {{"kind", "i16"}};
    const cb::Json unknown2 = {{"kind", "class"}, {"name", "xunknown2"}};
    const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", t}}; };
    cb::Json args = cb::json::parse(found->second[0].args);
    args[0]["$v"]["body"] = cb::Json::array({local("xVar1", unknown), local("xVar2", unknown), local("iVar3", number), local("unaff_CS", unknown2), local("iVar4", half),
        assigned(local_name("iVar3", number), local_name("xVar1", number)), assigned(local_name("iVar4", half), local_name("xVar1", half)),
        assigned(local_name("iVar3", number), local_name("xVar2", number)), assigned(local_name("xVar2", plain), local_name("iVar3", number)),
        assigned(local_name("iVar4", half), local_name("unaff_CS", half))});
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    const std::string c = status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    has(c, "  int4 xVar1;");
    has(c, "  xunknown4 xVar2;");
    CB_CHECK(c.find("int2 unaff_CS") == std::string::npos);
});

// Three bytes of a long are read and written through the long: SYSDETMG 5:9CDE lost the top one of a size it moved up a byte.
CB_TEST("translate.native_l2.c_backend.three_bytes_of_a_long_keep_the_top_one", [] {
    const cb::Json wide = {{"kind", "u32"}};
    const auto piece = [&](const char* of, const char* which) { return cb::Json{{"node", "Select"}, {"obj", local_name(of, wide)}, {"sym", {{"kind", "field"}, {"name", which}}}}; };
    const std::string c = sixteen_bit_body({{"x", wide}, {"y", wide}}, cb::Json::array({assigned(piece("x", "_1_3_"), local_name("y", wide)), assigned(local_name("y", wide), piece("x", "_0_3_")),
                                                                                         assigned(local_name("y", wide), piece("x", "_1_3_"))}));
    has(c, "& 0xff) | ((uint4)(y) << 8)");
    has(c, "& 0xffffff)");
    has(c, " >> 8)");
});

// A pointer kept far, read through a far pointer, is read whole: `les di, es:[bx]` was the offset alone (SYSDETMG 3:573E, 3:A85E).
CB_TEST("translate.native_l2.c_backend.a_far_pointer_read_through_a_far_pointer_is_four_bytes", [] {
    const cb::Json word = {{"kind", "i16"}}, far_word = {{"kind", "ptr"}, {"space", "far"}, {"to", word}}, far_void = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "void"}}}};
    const cb::Json cast = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "far"}, {"to", far_word}}}, {"x", local_name("p", far_void)}};
    has(sixteen_bit_body({{"p", far_void}, {"q", far_word}}, cb::Json::array({assigned(local_name("q", far_word), {{"node", "Unary"}, {"op", "*"}, {"type", far_word}, {"x", cast}})})),
        "(int2 __far * __far *)p");
});

// A null far pointer handed to a function is two words: `0` was one, and the arguments after it moved down (NETDI 35:06A4). A word stays as it is, and what
// is made of two words too.
CB_TEST("translate.native_l2.c_backend.a_number_of_four_bytes_is_passed_as_four", [] {
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}};
    const auto lit = [](const cb::Json& t, int v, const char* text) { return cb::Json{{"node", "Lit"}, {"type", t}, {"value", v}, {"text", text}}; };
    const auto call = [&](const char* n, cb::Json args) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", n}}}}}, {"args", std::move(args)}}}};
    };
    const std::string c = sixteen_bit_body({}, cb::Json::array({call("sub_9_0010", cb::Json::array({lit(word, 1, "1"), lit(wide, 0, "0"), lit(wide, 0x9000, "0x9000")})), call("MK_FP", cb::Json::array({lit(wide, 2, "2"), lit(wide, 3, "3")}))}));
    has(c, "sub_9_0010(1,(int4)0,(int4)0x9000L)");
    has(c, "MK_FP(2, 3)");
});

// A record in the frame is as long as the decompiler found it, whatever digit its name ends in: with the buffer right after it, it is one with that (SYSDETMG's
// 4:51A8 has 58 bytes filled from the first of them on).
CB_TEST("translate.native_l2.c_backend.a_record_in_the_frame_is_as_long_as_it_was_found", [] {
    const cb::Json word = {{"kind", "u16"}};
    const cb::Json record = {{"kind", "record"}, {"name", "s_sub_4_51A8_puStack_20"}, {"size", 4},
                             {"fields", cb::Json::array({{{"name", "f_0"}, {"offset", 0}, {"type", word}}, {{"name", "f_2"}, {"offset", 2}, {"type", word}}})}};
    const cb::Json near = {{"kind", "ptr"}, {"space", "near"}, {"to", record}};
    const auto address = [](const cb::Json& x, const cb::Json& t) { return cb::Json{{"node", "Unary"}, {"op", "&"}, {"type", t}, {"x", x}}; };
    const cb::Json call = {{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "sub_9_0010"}}}}},
                                                           {"args", cb::Json::array({address(local_name("sStack_5a", record), near)})}}}};
    const std::string c = sixteen_bit_body({{"sStack_5a", record}, {"auStack_56", {{"kind", "array"}, {"elem", word}, {"count", 25}}}},
                                           cb::Json::array({call, assigned(cb::Json{{"node", "Index"}, {"type", word}, {"arr", local_name("auStack_56", {{"kind", "array"}, {"elem", word}, {"count", 25}})},
                                                                                    {"index", {{"node", "Lit"}, {"type", word}, {"value", 3}, {"text", "3"}}}}, {{"node", "Lit"}, {"type", word}, {"value", 1}, {"text", "1"}})}));
    has(c, "sStack_5a;\n  uint2 auStack_56 [42];\n  } codebreaker_frame;");
});

// A far pointer handed on, or read through, as another far pointer keeps its segment, whatever its local is declared as (NETDI 47:00D6, SYSDETMG 2:33C8).
CB_TEST("translate.native_l2.c_backend.a_far_pointer_argument_cast_to_another_stays_far", [] {
    const cb::Json far_word = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "i16"}}}}, far_byte = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "u8"}}}};
    const cb::Json cast = {{"node", "Cast"}, {"type", far_byte}, {"x", local_name("xStack_208", far_word)}};
    const cb::Json call = {{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "sub_9_0010"}}}}}, {"args", cb::Json::array({cast})}}}};
    has(sixteen_bit_body({{"xStack_208", {{"kind", "u32"}}}}, cb::Json::array({call})), "sub_9_0010((uint1 __far *)xStack_208)");
    cb::Json global = call;   // (a global's address: NETDI 14:0000)
    global["expr"]["args"][0]["x"] = {{"node", "Unary"}, {"op", "&"}, {"type", far_word}, {"x", local_name("iRam11c01506", {{"kind", "i16"}})}};
    has(sixteen_bit_body({}, cb::Json::array({global})), "sub_9_0010((uint1 __far *)&iRam11c01506)");
    // (... of the data segment: a number made far, which has segment 0 unless it is given one)
    has(sixteen_bit_body({}, cb::Json::array({global}), "c_backend/moved_far_addresses", {{"segment_values", {{"0x11c0:", "codebreaker_ds()"}}}}),
        "sub_9_0010((uint1 __far *)CONCAT22(codebreaker_ds(),(uint2)&iRam11c01506))");
    // a four-byte number made a pointer (SETUPX's 35:0000 stores FFFF:FFFF); one of two bytes stays as it is
    cb::Json none = global;
    none["expr"]["args"][0]["x"] = {{"node", "Lit"}, {"type", far_word}, {"value", 0xFFFFFFFFll}, {"text", "0xffffffff"}};
    has(sixteen_bit_body({}, cb::Json::array({none})), "sub_9_0010((uint1 __far *)0xffffffff)");
    const cb::Json wide = {{"kind", "u32"}}, far_wide = {{"kind", "ptr"}, {"space", "far"}, {"to", wide}}, far_far = {{"kind", "ptr"}, {"space", "far"}, {"to", far_word}};
    const auto through = [&](const cb::Json& t, const cb::Json& to) {
        return cb::Json{{"node", "Unary"}, {"op", "*"}, {"type", to}, {"postfix", false}, {"x", {{"node", "Cast"}, {"type", t}, {"x", local_name("xStack_10", far_word)}}}};
    };
    const std::string c = sixteen_bit_body({{"xStack_10", wide}, {"p", far_word}, {"y", wide}},
                                           cb::Json::array({assigned(local_name("y", wide), through(far_wide, wide)), assigned(local_name("p", far_word), through(far_far, far_word))}));
    has(c, "y = *(uint4 __far *)xStack_10;");
    has(c, "p = *(int2 __far * __far *)xStack_10;");
});

// A far pointer compared with FFFF:FFFF has it as a far one: near, it was DS:FFFF and never equal (SETUPX 33:0642).
CB_TEST("translate.native_l2.c_backend.a_far_pointer_beside_all_ones", [] {
    const cb::Json far_byte = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "u8"}}}}, word = {{"kind", "i16"}};
    const cb::Json ones = {{"node", "Cast"}, {"type", far_byte}, {"x", {{"node", "Lit"}, {"type", far_byte}, {"value", 0xFFFFFFFFu}, {"text", "0xffffffff"}}}};
    const cb::Json same = {{"node", "Binary"}, {"op", "=="}, {"type", {{"kind", "bool"}}}, {"left", local_name("pxStack_6", far_byte)}, {"right", ones}};
    has(sixteen_bit_body({{"pxStack_6", far_byte}, {"y", word}}, cb::Json::array({assigned(local_name("y", word), same)})), "pxStack_6 == (void __far *)0xffffffff");
});

// Four bytes added to a far pointer reach its segment, and a field's address through one stays far (SETUPX's heap, 33:1C02 and 35:1712).
CB_TEST("translate.native_l2.c_backend.a_far_pointer_moved_by_four_bytes", [] {
    const cb::Json byte = {{"kind", "class"}, {"name", "uint1"}}, far_byte = {{"kind", "ptr"}, {"space", "far"}, {"to", byte}}, wide = {{"kind", "class"}, {"name", "xunknown4"}};
    const cb::Json sum = {{"node", "Binary"}, {"op", "+"}, {"type", far_byte}, {"left", local_name("p", far_byte)}, {"right", local_name("n", wide)}};
    has(sixteen_bit_body({{"p", far_byte}, {"q", far_byte}, {"n", wide}}, cb::Json::array({assigned(local_name("q", far_byte), sum)})), "((uint1 __far *)((int4)(p) + n))");
    const cb::Json element = {{"node", "Index"}, {"type", byte}, {"arr", local_name("p", far_byte)}, {"index", {{"node", "Lit"}, {"type", {{"kind", "i16"}}}, {"value", 3}, {"text", "3"}}}};
    const cb::Json address = {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", byte}}}, {"x", {{"node", "Unary"}, {"op", "&"}, {"postfix", false}, {"type", far_byte}, {"x", element}}}};
    has(sixteen_bit_body({{"p", far_byte}, {"n", wide}}, cb::Json::array({assigned(local_name("n", wide), address)})), "n = (uint1 __far *)&p[3];");
});

// Two far pointers made in the frame, offset and DS each, and read by an index: each has its segment, and the read goes through ss (SYSDETMG's 4:3096).
CB_TEST("translate.native_l2.c_backend.a_table_of_far_pointers_in_the_frame", [] {
    const cb::Json word = {{"kind", "i16"}}, near_word = {{"kind", "ptr"}, {"space", "near"}, {"to", word}}, wide = {{"kind", "u32"}};
    const auto lit = [&](int v, const char* text) { return cb::Json{{"node", "Lit"}, {"type", word}, {"value", v}, {"text", text}}; };
    const cb::Json first = local_name("xStack_16", word), index = local_name("iVar4", word);
    const cb::Json place = {{"node", "Binary"}, {"op", "+"}, {"type", near_word}, {"left", {{"node", "Unary"}, {"op", "&"}, {"type", near_word}, {"x", first}}},
                            {"right", {{"node", "Binary"}, {"op", "*"}, {"type", word}, {"left", index}, {"right", lit(2, "2")}}}};
    const cb::Json read = {{"node", "Unary"}, {"access", {{"bytes", 4}, {"space", "near"}, {"segment", "ss"}}}, {"op", "*"}, {"type", wide}, {"postfix", false}, {"x", {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", wide}}}, {"x", place}}}};
    const std::string c = sixteen_bit_body({{"xVar1", wide}, {"iVar4", word}, {"xStack_16", word}, {"xStack_12", word}},
                                           cb::Json::array({assigned(first, lit(0x2a5b, "0x2a5b")), assigned(local_name("xStack_12", word), lit(0x2a6d, "0x2a6d")), assigned(local_name("xVar1", wide), read)}),
                                           "c_backend/moved_buffer_fields", {{"stack_apart", true}, {"ds_stores", {0x14, 0x10}}});
    has(c, "codebreaker_far_16.codebreaker_ds2 = codebreaker_ds();");
    has(c, "xStack_12;\n    int2 codebreaker_ds2;");
    has(c, "__based(__segname(\"_STACK\")) *)");
});

// An array a loop clears is as long as the loop goes, though it was taken for shorter: the locals in the rest of it are part of it (SETUPX's 22:00B2).
CB_TEST("translate.native_l2.c_backend.an_array_is_as_long_as_the_loop_that_clears_it", [] {
    const cb::Json word = {{"kind", "class"}, {"name", "xunknown2"}}, near_word = {{"kind", "ptr"}, {"space", "near"}, {"to", word}}, count = {{"kind", "i16"}};
    const cb::Json ten = {{"kind", "array"}, {"elem", word}, {"count", 10}};
    const auto lit = [&](int v, const char* text) { return cb::Json{{"node", "Lit"}, {"type", count}, {"value", v}, {"text", text}}; };
    const auto two = [&](const char* op, cb::Json l, cb::Json r, const cb::Json& t) { return cb::Json{{"node", "Binary"}, {"op", op}, {"type", t}, {"left", std::move(l)}, {"right", std::move(r)}}; };
    const cb::Json i = local_name("iVar2", count), p = local_name("pxVar3", near_word), q = local_name("pxVar1", near_word);
    const cb::Json loop = {{"node", "For"},
                           {"init", assigned(i, lit(13, "0xd"))["expr"]},
                           {"cond", two("!=", i, lit(0, "0"), count)},
                           {"update", assigned(i, two("+", i, lit(-1, "-1"), count))["expr"]},
                           {"body", cb::Json::array({assigned(q, p), assigned(p, two("+", p, lit(1, "1"), near_word)),
                                                     assigned({{"node", "Unary"}, {"op", "*"}, {"type", word}, {"postfix", false}, {"x", q}}, lit(0, "0"))})}};
    const cb::Json address = {{"node", "Unary"}, {"op", "&"}, {"type", near_word}, {"x", local_name("xStack_3e", word)}};
    const std::string c = sixteen_bit_body({{"pxVar1", near_word}, {"iVar2", count}, {"pxVar3", near_word}, {"xStack_3e", word}, {"axStack_3c", ten}, {"xStack_24", word}, {"pxStack_a", near_word}},
                                           cb::Json::array({assigned(p, local_name("axStack_3c", ten)), loop, assigned(local_name("xStack_24", word), lit(0x200, "0x200")),
                                                            assigned(local_name("pxStack_a", near_word), address)}),
                                           "c_backend/moved_buffer_fields");
    has(c, "axStack_3c [29];");   // (to the top of the frame, as a buffer handed on is)
    has(c, "codebreaker_frame.axStack_3c + 0x18)) = 0x200;");
});

// A far pointer stored whole with a segment that is SS on one path only has its segment: SS stored in it again before a call made the caller's text a
// place in the stack (SYSDETMG's 5:3302).
CB_TEST("translate.native_l2.c_backend.a_pointer_stored_with_a_segment_of_two_paths", [] {
    const cb::Json word = {{"kind", "i16"}}, byte = {{"kind", "char"}}, wide = {{"kind", "i32"}}, bytes = {{"kind", "array"}, {"elem", byte}, {"count", 38}};
    const cb::Json near_byte = {{"kind", "ptr"}, {"space", "near"}, {"to", byte}};
    const cb::Json segment = local_name("iVar3", word), ss = local_name("unaff_SS", word), whole = local_name("iStack_6", wide);
    const auto call = [&](const char* n, cb::Json args) { return cb::Json{{"node", "Call"}, {"type", wide}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", n}}}}}, {"args", std::move(args)}}; };
    const std::string c = sixteen_bit_body({{"iVar3", word}, {"unaff_SS", word}, {"acStack_28", bytes}, {"iStack_6", wide}},
                                           cb::Json::array({assigned(segment, ss), assigned(whole, call("CONCAT22", cb::Json::array({segment, local_name("iVar3", word)}))),
                                                            {{"node", "ExprStmt"}, {"expr", call("g", cb::Json::array({local_name("acStack_28", bytes), whole}))}}}),
                                           "c_backend/moved_buffer_fields", {{"ss_stores", {4}}});
    has(c, "CONCAT22(iVar3,iVar3);");
    if (c.find("= unaff_SS;") != c.rfind("= unaff_SS;")) cb::testing::record_failure(__FILE__, __LINE__, c);
});

// SS stored in so many words is stored once, there: another before the first call given the buffer took the place of the caller's segment (SYSDETMG's 5:3302).
CB_TEST("translate.native_l2.c_backend.a_segment_stored_by_the_c_is_not_stored_again", [] {
    const cb::Json word = {{"kind", "i16"}}, bytes = {{"kind", "array"}, {"elem", {{"kind", "char"}}}, {"count", 38}};
    const cb::Json ss = local_name("unaff_SS", word), high = local_name("iStack_4", word);
    const cb::Json call = {{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}},
                                                           {"args", cb::Json::array({local_name("acStack_28", bytes), high})}}}};
    const std::string c = sixteen_bit_body({{"unaff_SS", word}, {"acStack_28", bytes}, {"iStack_4", word}}, cb::Json::array({assigned(high, ss), call}),
                                           "c_backend/moved_buffer_fields", {{"ss_stores", {4}}});
    has(c, "= unaff_SS;");
    if (c.find("= unaff_SS;") != c.rfind("= unaff_SS;")) cb::testing::record_failure(__FILE__, __LINE__, c);
});

// A local whose address is passed on, with room after it nothing names, is the start of a buffer as long as the room (NETDI's 5:045E: 40h bytes, six of them
// named); and an array that begins inside another is part of it (SYSDETMG's 4:3EDE).
CB_TEST("translate.native_l2.c_backend.a_buffer_has_its_room_in_the_frame", [] {
    const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, two = {{"kind", "array"}, {"elem", word}, {"count", 2}};
    const cb::Json thirty = {{"kind", "array"}, {"elem", word}, {"count", 30}}, three = {{"kind", "array"}, {"elem", wide}, {"count", 3}};
    const auto call = [](cb::Json args) {
        return cb::Json{{"node", "ExprStmt"}, {"expr", {{"node", "Call"}, {"target", {{"node", "Name"}, {"sym", {{"kind", "function"}, {"name", "g"}}}}}, {"args", std::move(args)}}}};
    };
    const auto address = [&](const cb::Json& x) { return cb::Json{{"node", "Unary"}, {"op", "&"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", x["type"]}}}, {"x", x}}; };
    const std::string c = sixteen_bit_body({{"iStack_4c", wide}, {"iStack_48", word}, {"aiStack_c", two}},
                                           cb::Json::array({call(cb::Json::array({address(local_name("iStack_4c", wide)), local_name("aiStack_c", two)})),
                                                            assigned(local_name("iStack_48", word), {{"node", "Lit"}, {"type", word}, {"value", 1}, {"text", "1"}})}),
                                           "c_backend/moved_buffer_fields");
    has(c, "iStack_4c;\n  int2 iStack_48;\n    uint1 codebreaker_gap2 [58];\n  int2 aiStack_c [");
    const std::string whole = sixteen_bit_body({{"iStack_1e", wide}, {"iStack_6", word}, {"iStack_4", word}},
                                               cb::Json::array({call(cb::Json::array({address(local_name("iStack_1e", wide)), local_name("iStack_6", word), local_name("iStack_4", word)}))}),
                                               "c_backend/moved_buffer_fields");
    has(whole, "[20];\n  int2 iStack_6;\n  int2 iStack_4;\n");
    const cb::Json couple = {{"kind", "array"}, {"elem", wide}, {"count", 2}};
    // VER's VerQueryValue: a record of 18h bytes whose first four and three later fields have names, the word at 0Ah in it where it was
    const std::string ver = sixteen_bit_body({{"aiStack_1a", couple}, {"iStack_10", word}, {"iStack_e", word}, {"iStack_6", wide}},
                                             cb::Json::array({call(cb::Json::array({local_name("aiStack_1a", couple), address(local_name("iStack_10", word))})),
                                                              call(cb::Json::array({local_name("iStack_10", word), local_name("iStack_e", word), local_name("iStack_6", wide)}))}),
                                             "c_backend/moved_buffer_fields");
    has(ver, "[2];\n    uint1 codebreaker_gap0b [2];\n  int2 aiStack_10 [");
    const std::string near = sixteen_bit_body({{"iStack_10", wide}, {"iStack_a", word}}, cb::Json::array({assigned(local_name("iStack_a", word), {{"node", "Lit"}, {"type", word}, {"value", 1}, {"text", "1"}}),
                                                               call(cb::Json::array({address(local_name("iStack_10", wide)), local_name("iStack_a", word)}))}),
                                              "c_backend/moved_buffer_fields");
    if (near.find("codebreaker_gap") != std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, near);   // (two bytes the compiler left)
    // (a record stored here for the callee, below a buffer handed on too: SYSDETMG's 5:AB04)
    const cb::Json one = {{"node", "Lit"}, {"type", word}, {"value", 1}, {"text", "1"}};
    const std::string record = sixteen_bit_body({{"iStack_16", wide}, {"iStack_12", word}, {"iStack_10", word}, {"aiStack_c", two}},
                                                cb::Json::array({assigned(local_name("iStack_12", word), one), assigned(local_name("iStack_10", word), one),
                                                                 call(cb::Json::array({address(local_name("iStack_16", wide)), local_name("aiStack_c", two)}))}),
                                                "c_backend/moved_buffer_fields");
    has(record, "iStack_16;\n  int2 iStack_12;\n  int2 iStack_10;\n");
    has(record, "&codebreaker_frame.iStack_16");
    const std::string table = sixteen_bit_body({{"aiStack_68", thirty}, {"aiStack_60", three}}, cb::Json::array({call(cb::Json::array({local_name("aiStack_68", thirty), local_name("aiStack_60", three)}))}),
                                               "c_backend/moved_buffer_fields");
    has(table, "((int4 *)((uint1 *)aiStack_68 + 0x8))");
});

// Bytes on from a far pointer, its offset a number, are read in its segment (SYSDETMG's 5:D0DC); and a structure's field through four bytes a cast makes a far
// pointer to it (its 2:31B8, which did not compile).
CB_TEST("translate.native_l2.c_backend.bytes_on_from_a_far_pointer_are_in_its_segment", [] {
    const cb::Json word = {{"kind", "i16"}}, far_word = {{"kind", "ptr"}, {"space", "far"}, {"to", word}}, near_word = {{"kind", "ptr"}, {"space", "near"}, {"to", word}};
    const cb::Json two = {{"node", "Lit"}, {"type", word}, {"value", 2}, {"text", "2"}}, offset = {{"node", "Cast"}, {"type", word}, {"x", local_name("p", far_word)}};
    const cb::Json sum = {{"node", "Binary"}, {"op", "+"}, {"type", word}, {"left", offset}, {"right", two}};
    const cb::Json read = {{"node", "Unary"}, {"op", "*"}, {"type", word}, {"postfix", false}, {"x", {{"node", "Cast"}, {"type", near_word}, {"x", sum}}}};
    has(sixteen_bit_body({{"p", far_word}, {"y", word}}, cb::Json::array({assigned(local_name("y", word), read)})), "y = *(int2 __far *)((uint1 __far *)p + 2);");
    // (and on from the pointer itself, read as another type: its 4:C0F8)
    const cb::Json far_byte = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "u8"}}}};
    cb::Json on = read;
    on["x"]["x"] = {{"node", "Binary"}, {"op", "+"}, {"type", far_byte}, {"left", local_name("q", far_byte)}, {"right", two}};
    has(sixteen_bit_body({{"q", far_byte}, {"y", word}}, cb::Json::array({assigned(local_name("y", word), on)})), "y = *(int2 __far *)(q + 2);");
});

// The upper half of a register as it was on entry is nothing: `mov dl, [bp+6] / int 21h` has DH of the caller's. One read whole as well is an argument.
CB_TEST("translate.native_l2.c_backend.the_upper_half_a_caller_left_is_zero", [] {
    const cb::Json word = {{"kind", "i16"}}, byte = {{"kind", "char"}}, wide = {{"kind", "i32"}};
    const cb::Json dx = local_name("in_DX", word), high = local_name("cVar3", byte);
    const cb::Json upper = {{"node", "Cast"}, {"type", byte}, {"x", {{"node", "Binary"}, {"op", ">>"}, {"type", word}, {"left", dx},
                                                                    {"right", {{"node", "Lit"}, {"type", word}, {"value", 8}, {"text", "8"}}}}}};
    const std::string left = sixteen_bit_body({{"in_DX", word}, {"cVar3", byte}, {"iVar4", word}}, cb::Json::array({assigned(high, upper)}), "c_backend/moved_buffer_fields");
    has(left, "cVar3 = 0;");
    const std::string taken = sixteen_bit_body({{"in_DX", word}, {"cVar3", byte}, {"iVar4", word}},
                                               cb::Json::array({assigned(high, upper), assigned(local_name("iVar4", word), dx)}), "c_backend/moved_buffer_fields");
    has(taken, ">> 8");
});

// A frame array read through a cast at an index worked out is in the stack segment: SUWIN 3:261A reads a table of far pointers in its frame through ss:, and
// `*(DWORD *)(axStack_14 + i * 4 + -0x10)` read it through ds:. At a number alone it stays the frame's own place.
CB_TEST("translate.native_l2.c_backend.a_frame_array_at_an_index_worked_out_is_read_through_ss", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_frame_through_ss");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    const auto written = [&](bool indexed) {
        cb::Json args = cb::json::parse(found->second[0].args);
        const cb::Json word = {{"kind", "i16"}}, wide = {{"kind", "i32"}}, dword = {{"kind", "u32"}}, byte = {{"kind", "u8"}};
        const cb::Json bytes = {{"kind", "array"}, {"elem", byte}, {"count", 8}}, near_byte = {{"kind", "ptr"}, {"space", "near"}, {"to", byte}};
        const auto local = [](const char* n, const cb::Json& t) { return cb::Json{{"node", "Name"}, {"type", t}, {"sym", {{"kind", "local"}, {"name", n}}}}; };
        const auto lit = [&](int v, const char* text) { return cb::Json{{"node", "Lit"}, {"type", wide}, {"value", v}, {"text", text}}; };
        const auto add = [&](cb::Json l, cb::Json r) { return cb::Json{{"node", "Binary"}, {"op", "+"}, {"type", near_byte}, {"left", std::move(l)}, {"right", std::move(r)}}; };
        cb::Json at = local("axStack_14", bytes);
        if (indexed) at = add(at, {{"node", "Binary"}, {"op", "*"}, {"type", word}, {"left", local("iVar3", word)}, {"right", lit(4, "4")}});
        at = add(at, lit(-16, "-0x10"));
        const cb::Json read = {{"node", "Unary"}, {"op", "*"}, {"type", dword}, {"x", {{"node", "Cast"}, {"type", {{"kind", "ptr"}, {"space", "near"}, {"to", dword}}}, {"x", at}}}};
        args[0]["$v"]["body"] = cb::Json::array({{{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "axStack_14"}}}, {"type", bytes}},
                                                 {{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "iVar3"}}}, {"type", word}},
                                                 {{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", local("iVar3", word)}, {"value", read}}}}});
        const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
        CB_CHECK_EQ(status, 0);
        return status != 0 ? std::string() : cb::json::parse(text)["$t"][0].get<std::string>();
    };
    const std::string through_ss = written(true), plain = written(false);
    CB_CHECK(through_ss.find("codebreaker_ss()") != std::string::npos && through_ss.find("iVar3 * 4") != std::string::npos);
    CB_CHECK(plain.find("codebreaker_ss()") == std::string::npos);
    if (through_ss.find("codebreaker_ss()") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, through_ss);
});

// `&p->field_0x0 + n` of a far pointer, a place its structure does not name: the bytes on from the pointer, its segment kept. Cast to a near pointer
// first, DS stood in the segment's place (SETUPX's heap, 33:20F2: Setup faulted after its Choose Directory page).
CB_TEST("translate.native_l2.c_backend.an_unnamed_field_of_a_far_pointer_keeps_its_segment", [] {
    const auto found = l2cases_recorded().find("c_backend/moved_selector_structs");
    CB_CHECK(found != l2cases_recorded().end() && !found->second.empty());
    if (found == l2cases_recorded().end() || found->second.empty()) return;
    cb::Json args = cb::json::parse(found->second[0].args);
    const cb::Json record = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "class"}, {"name", "s_f_p"}}}};
    const cb::Json bytes = {{"kind", "ptr"}, {"space", "far"}, {"to", {{"kind", "u8"}}}};
    const auto local = [](const std::string& n, const cb::Json& type) {
        return cb::Json{{"node", "Name"}, {"sym", {{"kind", "local"}, {"name", n}}}, {"type", type}};
    };
    const cb::Json field = {{"node", "Select"}, {"obj", {{"node", "Unary"}, {"op", "*"}, {"x", local("p", record)}}}, {"sym", {{"kind", "field"}, {"name", "field_0x0"}}}, {"type", {{"kind", "u8"}}}};
    const cb::Json place = {{"node", "Unary"}, {"op", "&"}, {"x", field}, {"type", bytes}};
    const cb::Json sum = {{"node", "Binary"}, {"op", "+"}, {"left", place}, {"right", local("n", {{"kind", "i16"}})}, {"type", bytes}};
    cb::Json body = cb::Json::array();
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "p"}}}, {"type", record}});
    body.push_back({{"node", "Local"}, {"sym", {{"kind", "local"}, {"name", "q"}}}, {"type", bytes}});
    body.push_back({{"node", "ExprStmt"}, {"expr", {{"node", "Assign"}, {"target", local("q", bytes)}, {"value", sum}}}});
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    const std::string c = cb::json::parse(text)["$t"][0].get<std::string>();
    CB_CHECK(c.find("(uint1 __far *)(p) + 0x0") != std::string::npos);
    CB_CHECK(c.find("(uint1 *)") == std::string::npos);
    if (c.find("(uint1 __far *)(p) + 0x0") == std::string::npos) std::cerr << c << "\n";
});
