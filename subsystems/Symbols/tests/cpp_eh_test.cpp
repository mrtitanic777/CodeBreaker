// Tests of symbols/cpp_eh on decompile/testdata/native_cpp/errors_x86_Od.exe and errors_x86_O2.exe (errors.cpp beside them): main has one
// try block with three handlers -- std::invalid_argument, std::exception and Fault, each by reference -- and nothing else catches.
#include "symbols/cpp_eh.hpp"

#include <algorithm>
#include <set>

#include "core/testing.hpp"

namespace eh = cb::symbols::cpp_eh;

CB_TEST("symbols.cpp_eh.the_try_blocks_and_handlers_of_a_32_bit_program_are_read_from_its_tables", [] {
    for (const char* build : {"errors_x86_Od.exe", "errors_x86_O2.exe"}) {
        const eh::Functions f = eh::x86::find(cb::formats::pe::Image::open(cb::testing::data_path(std::string("decompile/testdata/native_cpp/") + build)));
        CB_CHECK_EQ(f.try_blocks(), std::size_t{1});
        CB_CHECK_EQ(f.handlers(), std::size_t{3});
        const eh::TryBlock* b = nullptr;
        for (const eh::Function& fn : f.functions)
            if (!fn.tries.empty()) b = &fn.tries.front();
        CB_CHECK(b != nullptr);
        if (b == nullptr) continue;
        CB_CHECK_EQ(b->handlers[0].type, std::string("std::invalid_argument"));
        CB_CHECK_EQ(b->handlers[1].type, std::string("std::exception"));
        CB_CHECK_EQ(b->handlers[2].type, std::string("Fault"));
        for (const eh::Handler& h : b->handlers) {
            CB_CHECK((h.adjectives & 8) != 0);   // by reference
            CB_CHECK(h.handler != 0);
        }
    }
});

CB_TEST("symbols.cpp_eh.the_pieces_that_clean_up_after_an_exception_are_the_unwind_maps_actions", [] {
    const cb::formats::pe::Image image = cb::formats::pe::Image::open(cb::testing::data_path("decompile/testdata/native_cpp/errors_x86_Od.exe"));
    const std::set<std::uint64_t> pieces = eh::x86::cleanups(image);
    CB_CHECK(!pieces.empty());
    // none is a handler, and each is in the code
    for (const eh::Function& f : eh::x86::find(image).functions)
        for (const eh::TryBlock& t : f.tries)
            for (const eh::Handler& h : t.handlers) CB_CHECK(!pieces.contains(h.handler));
    for (const std::uint64_t at : pieces) {
        const auto sections = image.sections();
        const std::uint64_t rva = at - image.header().image_base;
        CB_CHECK(std::ranges::any_of(sections, [&](const auto& s) { return s.is_code() && rva >= s.virtual_address && rva < s.virtual_address + s.virtual_size; }));
    }
});

CB_TEST("symbols.cpp_eh.a_clean_up_piece_says_which_destructor_it_jumps_to", [] {
    const cb::formats::pe::Image image = cb::formats::pe::Image::open(cb::testing::data_path("decompile/testdata/native_cpp/errors_x86_Od.exe"));
    const std::set<std::uint64_t> pieces = eh::x86::cleanups(image);
    const std::map<std::uint64_t, std::uint64_t> destructors = eh::x86::destructors(image);
    CB_CHECK(!destructors.empty());
    for (const auto& [piece, to] : destructors) CB_CHECK(pieces.contains(piece) && !pieces.contains(to));
});

CB_TEST("symbols.cpp_eh.a_clean_up_piece_without_optimisation_calls_the_destructor", [] {
    const cb::formats::pe::Image image = cb::formats::pe::Image::open(cb::testing::data_path("decompile/testdata/native_cpp/values_vc4_Od.exe"));
    const std::map<std::uint64_t, std::uint64_t> destructors = eh::x86::destructors(image);
    std::size_t words = 0;
    for (const auto& [piece, to] : destructors) words += to == 0x40107A;   // (~Words)
    CB_CHECK_EQ(words, std::size_t{12});
});

CB_TEST("symbols.cpp_eh.a_program_that_is_not_32_bit_x86_has_none", [] {
    CB_CHECK(eh::x86::cleanups(cb::formats::pe::Image::open(cb::testing::data_path("symbols/testdata/x64_classes/shapes.exe"))).empty());
    CB_CHECK(eh::x86::find(cb::formats::pe::Image::open(cb::testing::data_path("symbols/testdata/x64_classes/shapes.exe"))).functions.empty());
});

CB_TEST("symbols.cpp_eh.the_try_blocks_and_handlers_of_an_x64_program_are_read_from_the_compressed_tables", [] {
    for (const char* build : {"errors_x64_Od.exe", "errors_x64_O2.exe"}) {
        const eh::Functions f = eh::x64::find(cb::formats::pe::Image::open(cb::testing::data_path(std::string("decompile/testdata/native_cpp/") + build)));
        CB_CHECK_EQ(f.try_blocks(), std::size_t{1});
        CB_CHECK_EQ(f.handlers(), std::size_t{3});
        const eh::Function* fn = nullptr;
        for (const eh::Function& x : f.functions)
            if (!x.tries.empty()) fn = &x;
        CB_CHECK(fn != nullptr);
        if (fn == nullptr) continue;
        const eh::TryBlock& b = fn->tries.front();
        CB_CHECK_EQ(b.handlers[0].type, std::string("std::invalid_argument"));
        CB_CHECK_EQ(b.handlers[1].type, std::string("std::exception"));
        CB_CHECK_EQ(b.handlers[2].type, std::string("Fault"));
        for (const eh::Handler& h : b.handlers) {
            CB_CHECK((h.adjectives & 8) != 0);   // by reference
            CB_CHECK(h.handler > fn->end);       // a funclet after the function
            CB_CHECK(h.object > 0);
            CB_CHECK(h.continuation == 0 || (h.continuation >= fn->begin && h.continuation < fn->end));   // (optimised: where main goes on)
        }
        // the states of the code: some address of the function is in the try block's states
        bool in_try = false;
        for (const auto& [ip, state] : fn->ip_states)
            if (state >= b.low && state <= b.high) in_try = true;
        CB_CHECK(in_try);
        CB_CHECK(fn->ip_states.size() >= 2);
    }
});
