// The numbers of exports, their table and the list for the import library.
#include "build/link/export_table.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "build/link/output.hpp"
#include "build/link/quick_sort.hpp"
#include "core/testing.hpp"

namespace linking = cb::build::linking;

namespace {

linking::ExportEntry entry(const std::string& name, std::optional<std::uint16_t> ordinal = std::nullopt) {
    linking::ExportEntry e;
    e.name = e.known_as = name;
    e.internal = "_" + name;
    e.ordinal = ordinal;
    e.has_own_number = ordinal.has_value();
    return e;
}
std::string numbers(std::vector<linking::ExportEntry> all, bool is_like_link_32) {
    linking::number_exports(all, is_like_link_32);
    std::string out;
    for (const linking::ExportEntry& e : all) out += e.known_as + "@" + std::to_string(e.ordinal.value_or(0)) + " ";
    return out;
}

}  // namespace

CB_TEST("link.exports.numbers", [] {
    const std::vector<linking::ExportEntry> all = {entry("z"), entry("a", std::uint16_t{4}), entry("b")};
    CB_CHECK_EQ(numbers(all, false), "z@1 a@4 b@2 ");
    CB_CHECK_EQ(numbers(all, true), "a@4 b@5 z@6 ");             // (LINK 2.50 goes by the names, from the first number said on)
});

CB_TEST("link.exports.table_as_link_2_50_has_it", [] {
    constexpr std::uint32_t kAddress = 0x1000, kTime = 0x12345678;
    std::vector<linking::ExportEntry> all = {entry("b"), entry("a")};
    all[0].address = 0x20;
    all[1].address = 0x10;
    linking::number_exports(all, true);
    const cb::Bytes t = linking::export_table(all, "x.dll", kAddress, kTime);
    const auto field = [&](std::size_t at) { return linking::number_at(t, at, 4); };
    CB_CHECK_EQ(field(4), kTime);
    CB_CHECK_EQ(field(16), 1u);
    CB_CHECK_EQ(field(20), 2u);
    CB_CHECK_EQ(field(28), kAddress + 40);
    CB_CHECK_EQ(field(40), 0x10u);
    CB_CHECK_EQ(field(44), 0x20u);
    const std::size_t library = field(12) - kAddress;
    CB_CHECK_EQ(library, 40u + 2 * 4 + 2 * 4 + 2 * 2);
    CB_CHECK_EQ(std::string(cb::as_text(cb::ByteView(t).subspan(library))), std::string("x.dll\0a\0b\0", 10));
});

CB_TEST("link.exports.list_for_the_import_library", [] {
    linking::ExportEntry data = entry("v", std::uint16_t{2}), pascal = entry("w", std::uint16_t{3}), on = entry("s", std::uint16_t{4});
    data.is_data = true;
    data.name.clear();
    pascal.internal = "_w@8";
    pascal.has_own_number = false;
    on.passed_on = "OTHER.t";
    CB_CHECK_EQ(linking::export_list({data, pascal, on}), "2\tv\t_v\t_v\t NUMBER NONAME DATA\n3\tw\t_w@8\t_w@8\t\n4\ts\tOTHER.t\t_s\t NUMBER PASSEDON\n");
});

// (as LINK 2.50 left the functions of KERNEL32.DLL, so many of which a program used)
CB_TEST("link.quick_sort.equal_things", [] {
    const auto sorted = [](int count) {
        std::vector<int> all;
        for (int i = 0; i <= count; ++i) all.push_back(i);          // the last is the end mark, which stands behind the others in the program
        linking::quick_sort(all, [](int, int) { return 0; });
        std::erase(all, count);
        std::string out;
        for (const int i : all) out += std::to_string(i) + " ";
        return out;
    };
    CB_CHECK_EQ(sorted(3), "1 2 0 ");
    CB_CHECK_EQ(sorted(7), "1 2 3 4 5 6 0 ");
    CB_CHECK_EQ(sorted(9), "0 1 2 3 4 5 6 7 8 ");
});

CB_TEST("link.quick_sort.sorts", [] {
    std::vector<int> all;
    for (int i = 0; i < 100; ++i) all.push_back(i * 37 % 41);
    std::vector<int> expected = all;
    std::ranges::sort(expected);
    linking::quick_sort(all, [](int a, int b) { return a - b; });
    CB_CHECK(all == expected);
});
