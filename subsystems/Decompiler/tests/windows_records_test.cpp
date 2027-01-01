// The structures a program hands to the system (windows_records.cpp): their sizes are the headers', and a parameter's type names them.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "core/testing.hpp"
#include "decompile/windows_records.hpp"

namespace records = cb::decompile::windows_records;

CB_TEST("decompile.windows_records.the_sizes_are_the_headers", [] {
    const auto size = [](const char* name) { return records::named(name) != nullptr ? records::named(name)->size : std::uint32_t{0}; };
    CB_CHECK_EQ(size("RECT"), std::uint32_t{16});
    CB_CHECK_EQ(size("MSG"), std::uint32_t{28});
    CB_CHECK_EQ(size("PAINTSTRUCT"), std::uint32_t{64});
    CB_CHECK_EQ(size("TEXTMETRICA"), std::uint32_t{56});
    CB_CHECK_EQ(size("BITMAP"), std::uint32_t{24});
    CB_CHECK_EQ(size("LOGFONTA"), std::uint32_t{60});
    CB_CHECK_EQ(size("WNDCLASSA"), std::uint32_t{40});
    CB_CHECK_EQ(size("WINDOWPLACEMENT"), std::uint32_t{44});
    CB_CHECK_EQ(size("SYSTEMTIME"), std::uint32_t{16});
    CB_CHECK_EQ(size("STARTUPINFOA"), std::uint32_t{68});
    CB_CHECK_EQ(size("SYSTEM_INFO"), std::uint32_t{36});
    CB_CHECK_EQ(size("OSVERSIONINFOA"), std::uint32_t{148});
    CB_CHECK_EQ(size("WIN32_FIND_DATAA"), std::uint32_t{320});
    const records::Field* planes = records::named("BITMAP")->at(16, 2);
    CB_CHECK(planes != nullptr && planes->name == "bmPlanes");
    CB_CHECK(records::named("BITMAP")->at(16, 4) == nullptr);
});

CB_TEST("decompile.windows_records.a_parameter_names_its_structure", [] {
    const auto of = [](const char* type) { return records::pointed_to(type) != nullptr ? records::pointed_to(type)->name : std::string(); };
    CB_CHECK_EQ(of("LPRECT"), std::string("RECT"));
    CB_CHECK_EQ(of("LPCRECT"), std::string("RECT"));
    CB_CHECK_EQ(of("const RECT *"), std::string("RECT"));
    CB_CHECK_EQ(of("struct tagMSG *"), std::string("MSG"));
    CB_CHECK_EQ(of("RECT"), std::string());
    CB_CHECK_EQ(of("RECT **"), std::string());
    CB_CHECK_EQ(of("HWND"), std::string());
    const auto given = [](const char* function, std::size_t index, const char* type, std::int64_t number) {
        const records::Record* r = records::given(function, index, type, [&](std::size_t) { return std::optional<std::int64_t>(number); });
        return r != nullptr ? r->name : std::string();
    };
    CB_CHECK_EQ(given("GetObjectA", 2, "LPVOID", 24), std::string("BITMAP"));
    CB_CHECK_EQ(given("GetObjectA", 2, "LPVOID", 5), std::string());
    CB_CHECK_EQ(given("LPtoDP", 1, "LPPOINT", 2), std::string("RECT"));
    CB_CHECK_EQ(given("LPtoDP", 1, "LPPOINT", 7), std::string());
    CB_CHECK_EQ(given("ClientToScreen", 1, "LPPOINT", 7), std::string("POINT"));
});
