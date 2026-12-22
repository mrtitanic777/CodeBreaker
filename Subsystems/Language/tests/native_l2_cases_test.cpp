// translate/native_l2_cases_test.cpp -- what the C back end writes (the C back end proper, the survival rules of L2, and the
// 16-bit frame rules), asked of the back end over its JSON entry (translate/backends/c/entry.hpp: ctree::call).
//
// testdata/c_backend_cases.json holds, for each case, every call made of the L2 library -- the entry point, the arguments as the library
// reads them (documents whole, nothing held from an earlier call), and the answer. The checked-in answers were reviewed against the
// rules they state (far/near passes, frames through SS, pieces, buffers, selector structures, interrupts, heading rules,
// prototypes, struct fields ...). Each test here asks the library the same questions again and holds its answers to those.
#include <cstdlib>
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
    args[0]["$v"]["body"] = body;
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args.dump());
    CB_CHECK_EQ(status, 0);
    if (status != 0) return;
    const auto has = [&](int v) { return text.find("," + std::to_string(v) + "]") != std::string::npos; };   // (the places found: [node, offset])
    CB_CHECK(has(0x7b8) && has(0x7a2) && has(0x8e6e));
    CB_CHECK(!has(1000));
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
    args.insert(at + 7, "1234");
    const auto [status, text] = cb::translate::ctree::call(found->second[0].fn, args);
    CB_CHECK_EQ(status, 0);
    CB_CHECK(text.find("CONCAT22(FP_") != std::string::npos && text.find(",0x1234)") != std::string::npos);
    if (text.find("CONCAT22(FP_") == std::string::npos) cb::testing::record_failure(__FILE__, __LINE__, text.substr(0, 1200));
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
