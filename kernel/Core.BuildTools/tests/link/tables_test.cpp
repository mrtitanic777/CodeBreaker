// The table of resources, and the map.
#include "small_objects.hpp"

#include "build/link/fault.hpp"
#include "build/link/map_file.hpp"
#include "build/link/resource_table.hpp"
#include "core/testing.hpp"

using namespace small_objects;

// Two of the kind 10 with numbers, one of a kind of its own.
CB_TEST("link.resources.table", [] {
    const Bytes res{0xFF, 10, 0, 0xFF, 1, 0, 0x30, 0, 3, 0, 0, 0, 1, 2, 3,                          //
                    'K', 0, 'N', 0, 0x30, 0, 1, 0, 0, 0, 9,                                          //
                    0xFF, 10, 0, 0xFF, 2, 0, 0x30, 0, 1, 0, 0, 0, 5};
    const linking::ResourceTable t(res);
    CB_CHECK_EQ(t.count(), 3u);
    CB_CHECK_EQ(hex(t.data(4)), "010203000500000009000000");
    const auto table = t.table(0x100, 4);
    CB_CHECK(table.has_value());
    CB_CHECK_EQ(table->size(), t.size());
    CB_CHECK_EQ(hex(*table),
                "02000a8002000000000040000100300001800000000041000100300002800000000038000100000000004200010030003a00000000000000014b014e");
    CB_CHECK(!t.table(0x100000, 4).has_value());        // (the place is a word)
});

CB_TEST("link.resources.a_file_of_wrcs_own_kind_is_refused_by_name", [] {
    const Bytes res{0xD7, 0xC1, 0xD4, 0xC3, 0xCF, 0xCD, 0xD2, 0xC3, 0x62, 4, 0, 0, 9, 0, 2, 0};
    CB_CHECK_THROWS_AS(linking::Fault, (void)linking::ResourceTable(res));
    try {
        (void)linking::ResourceTable(res);
    } catch (const linking::Fault& f) {
        CB_CHECK(std::string(f.what()).find("Open Watcom's own kind") != std::string::npos);
    }
});

CB_TEST("link.map.segments_and_names", [] {
    Object o("a");
    const int code = o.code("_TEXT", Bytes{0x90, 0xCB}), data = o.segment("_DATA", "DATA", 3);
    o.group("DGROUP", {data});
    o.defines("start", code, 1);
    const Linked l = linked("format windows dll ", {o.done()});
    const std::string map = linking::map_file(*l.program, "a.dll", {});
    CB_CHECK(map.find("0002:0000") != std::string::npos);
    CB_CHECK(map.find("\r\nModule: 1.obj(1.obj)\r\n") != std::string::npos);
    CB_CHECK(map.find("\n0001:0001") != std::string::npos);
});
