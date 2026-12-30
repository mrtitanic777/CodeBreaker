// recompile/discover's function list (function_list.hpp): XenonRecomp's analysis, ported, on a made-up image that has one of each
// kind of function it finds. That a title's list comes out as XenonRecomp's did is docs/xbox360/recompiler.md's proof (both titles, 0
// differences); these pin each rule.
#include "recompile/discover.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/testing.hpp"

using namespace cb;
namespace dc = cb::recompile::discover;

namespace {

constexpr std::uint32_t kListBase = 0x82000000;

// The memory of a made-up image: .text at +0, .rdata at +0x1000, .pdata at +0x2000.
struct ListImage {
    dc::Memory memory;
    void put(std::uint32_t address, std::uint32_t word) {
        const std::size_t at = address - memory.base;
        memory.bytes[at] = static_cast<std::uint8_t>(word >> 24);
        memory.bytes[at + 1] = static_cast<std::uint8_t>(word >> 16);
        memory.bytes[at + 2] = static_cast<std::uint8_t>(word >> 8);
        memory.bytes[at + 3] = static_cast<std::uint8_t>(word);
    }
    void put(std::uint32_t address, std::initializer_list<std::uint32_t> words) {
        for (const std::uint32_t w : words) {
            put(address, w);
            address += 4;
        }
    }
};

constexpr std::uint32_t kListMflrR12 = 0x7D8802A6, kListBlr = 0x4E800020, kListNop = 0x60000000;
constexpr std::uint32_t call_word(std::uint32_t from, std::uint32_t to) { return 0x48000001u | ((to - from) & 0x3FFFFFC); }
constexpr std::uint32_t li_word(unsigned r, std::uint16_t v) { return 0x38000000u | (r << 21) | v; }

// One of each:
//   +0x00C  a non-zero word (the SEH handler data word) between padding and a function: the gaps make it a function, cut at the next
//   +0x010  a .pdata function with an exception handler, [0x10, 0x40); its scope table (at .rdata +0) names a filter at +0x20
//   +0x020  the filter funclet, inside it: an entry to its end
//   +0x034  a code address only data points at (.rdata +0x20), right after a blr: an entry to its end
//   +0x03C  another, but a switch's case label: no entry
//   +0x100  a function only a call reaches, sized by following its blocks
//   +0x140  a function nothing names, between padding: the gaps find it; it calls +0x180
//   +0x180  a funclet no table names (it builds its frame from r12)
//   +0x1C0  a function the configuration gives
//   +0x1E0  an import thunk (a given symbol): passed over
ListImage list_image() {
    ListImage m;
    m.memory.base = kListBase;
    m.memory.bytes.assign(0x3000, 0);
    m.memory.sections = {{".text", kListBase, 0x200, true}, {".rdata", kListBase + 0x1000, 0x40, false}, {".pdata", kListBase + 0x2000, 0x10, false}};
    const std::uint32_t t = kListBase, r = kListBase + 0x1000;
    m.put(t + 0x0C, r);
    m.put(t + 0x10, {kListMflrR12, call_word(t + 0x14, t + 0x100), kListNop, kListBlr, li_word(3, 1), kListBlr, kListNop, kListNop, kListBlr, li_word(3, 0), kListBlr, kListNop});
    m.put(t + 0x100, {0x2C030000, 0x41820008, li_word(3, 1), kListBlr});   // cmpwi r3,0; beq +8; li r3,1; blr
    m.put(t + 0x140, {call_word(t + 0x140, t + 0x180), kListBlr});
    m.put(t + 0x180, {0x396C0010, kListBlr});                         // addi r11,r12,16
    m.put(t + 0x1C0, {li_word(3, 2), kListBlr});
    m.put(t + 0x1E0, {kListNop, kListNop, kListNop, kListBlr});
    m.put(r, {1, t + 0x10, t + 0x40, t + 0x20, t + 0x30});        // one scope record: begin, end, filter, jump target
    m.put(r + 0x20, {t + 0x34, t + 0x3C, t + 0x100});
    m.put(kListBase + 0x2000, {t + 0x10, 0x80000C01});             // 0x30 bytes, prologue 1, an exception handler; then padding
    return m;
}

dc::ListOptions list_options() {
    dc::ListOptions o;
    o.functions = {{kListBase + 0x1C0, 8}};
    o.case_labels = {kListBase + 0x3C};
    o.decodes = [](std::uint32_t w) { return w != 0xFFFFFFFF; };
    return o;
}

dc::Symbols list_imports() {
    dc::Symbols s;
    s.add(kListBase + 0x1E0, 16, "__imp__Foo");
    return s;
}

}  // namespace

CB_TEST("recompile.function_list.finds_each_kind_of_function_xenonrecomp_did", [] {
    const ListImage m = list_image();
    const dc::FunctionList list = dc::function_list(m.memory, list_imports(), list_options());
    const std::vector<dc::ListedFunction> expected = {{kListBase + 0x0C, 4}, {kListBase + 0x10, 0x30},  {kListBase + 0x20, 0x20}, {kListBase + 0x34, 0x0C},
                                                      {kListBase + 0x100, 0x10}, {kListBase + 0x140, 8}, {kListBase + 0x180, 8}, {kListBase + 0x1C0, 8}};
    CB_CHECK(list.functions == expected);
    // every function is named, and the import stays
    std::vector<std::string> names;
    for (const auto& [address, symbol] : list.symbols) names.push_back(symbol.name);
    CB_CHECK((names == std::vector<std::string>{"sub_8200000C", "sub_82000010", "sub_82000020", "sub_82000034", "sub_82000100", "sub_82000140", "sub_82000180",
                                                "sub_820001C0", "__imp__Foo"}));
    CB_CHECK(list.non_volatile_in_context.empty());   // (not asked for)
});

CB_TEST("recompile.function_list.helpers_are_an_entry_per_register_and_names_take_the_suffixes", [] {
    ListImage m = list_image();
    dc::ListOptions o = list_options();
    o.helpers.savefpr_14 = kListBase + 0x400;
    o.symbol_suffix = "_m";
    o.function_suffix = "_m";
    const dc::FunctionList list = dc::function_list(m.memory, list_imports(), o);
    const dc::Symbols::Symbol* first = list.symbols.find(kListBase + 0x400);
    const dc::Symbols::Symbol* last = list.symbols.find(kListBase + 0x400 + 17 * 4);
    CB_CHECK(first != nullptr && first->name == "__savefpr_14_m" && first->size == 18 * 4 + 4);
    CB_CHECK(last != nullptr && last->name == "__savefpr_31_m" && last->size == 8);
    CB_CHECK(list.symbols.find(kListBase + 0x10) != nullptr && list.symbols.find(kListBase + 0x10)->name == "sub_82000010_m");
    CB_CHECK_EQ(list.functions.size(), 8u + 18u);
});

CB_TEST("recompile.function_list.seh_functions_keep_non_volatile_registers_in_the_context", [] {
    ListImage m = list_image();
    dc::ListOptions o = list_options();
    o.helpers.savegprlr_14 = kListBase + 0x400;
    o.non_volatile_as_local = true;
    const dc::FunctionList list = dc::function_list(m.memory, list_imports(), o);
    std::set<std::uint32_t> expected = {kListBase + 0x10, kListBase + 0x20, kListBase + 0x140, kListBase + 0x180};   // parent, funclets, caller
    for (std::uint32_t i = 0; i < 18; ++i) expected.insert(kListBase + 0x400 + 4 * i);                                // the helpers
    CB_CHECK(list.non_volatile_in_context == expected);
});

CB_TEST("recompile.function_list.a_branch_into_another_function_gives_it_an_entry_there", [] {
    ListImage m = list_image();
    // +0x1C0, as given, is two functions; the second is reached only by the branch at the end of a function the gaps find (+0x160).
    // +0x034, a catch block, goes back to +0x018 of its own function.
    m.put(kListBase + 0x160, {li_word(3, 3), 0x48000000u | (0x1C8 - 0x164)});
    m.put(kListBase + 0x1C8, {li_word(3, 4), kListBlr});
    m.put(kListBase + 0x38, 0x48000000u | ((0x18u - 0x38u) & 0x3FFFFFC));
    dc::ListOptions o = list_options();
    o.functions = {{kListBase + 0x1C0, 0x10}};
    const dc::FunctionList list = dc::function_list(m.memory, list_imports(), o);
    const dc::Symbols::Symbol* tail = list.symbols.find(kListBase + 0x1C8);
    const dc::Symbols::Symbol* back = list.symbols.find(kListBase + 0x18);
    CB_CHECK(tail != nullptr && tail->size == 8 && tail->name == "sub_820001C8");
    CB_CHECK(back != nullptr && back->size == 0x28);   // to its function's end
    std::set<std::uint32_t> bases;
    for (const dc::ListedFunction& f : list.functions) CB_CHECK(bases.insert(f.base).second);   // none twice
});

CB_TEST("recompile.function_list.analyze_follows_blocks_as_xenonanalyse_did", [] {
    ListImage m;
    m.memory.base = kListBase;
    m.memory.bytes.assign(0x100, 0);
    m.memory.sections = {{".text", kListBase, 0x100, true}};
    const auto size_of = [&](std::initializer_list<std::uint32_t> words) {
        m.memory.bytes.assign(0x100, 0);
        m.put(kListBase, words);
        return dc::analyze_size(m.memory, kListBase, 0x100, [](std::uint32_t w) { return w != 0xFFFFFFFF; });
    };
    CB_CHECK_EQ(size_of({li_word(3, 0), 0x48000004}), 8u);                               // a shifted pointer's tail call
    CB_CHECK_EQ(size_of({0x98640000, 0x4E000020, 0x98640001, kListBlr}), 16u);          // stb; bdnzlr goes on; stb; blr
    CB_CHECK_EQ(size_of({0x2C030000, 0x4182FF00, li_word(3, 1), kListBlr}), 16u);            // a beq before the start is a tail call
    CB_CHECK_EQ(size_of({li_word(3, 0), 0xFFFFFFFF, li_word(3, 1), kListBlr}), 8u);               // a word that does not decode ends the block
    CB_CHECK_EQ(size_of({0x48000010, kListNop, kListNop, kListNop, kListBlr}), 4u);                 // b past a hole: the far block is dropped
    CB_CHECK_EQ(size_of({0x2C030000, 0x41820008, li_word(3, 1), kListBlr, li_word(3, 9)}), 16u);  // both sides of a beq, up to its target
});
