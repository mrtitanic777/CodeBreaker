// The language of links read into a plan.
#include "small_objects.hpp"

#include "build/link/fault.hpp"
#include "core/testing.hpp"

using namespace small_objects;

namespace {
linking::Plan plan(const std::string& text) {
    return linking::read_directives(text, [](const std::string& name) { return name == "more.lnk" ? std::optional(cb::to_bytes(std::string_view("file c.obj\noption map=m.map\n"))) : std::nullopt; });
}
}  // namespace

CB_TEST("link.directives.files_and_options", [] {
    const linking::Plan p = plan("format windows dll\nname out.dll # a remark\nfile a.obj, 'b c.obj'\nlibrary x.lib libpath l\\w option quiet, heapsize=1K, stack=0x200, alignment=16, nocaseexact\n@more.lnk\n");
    CB_CHECK(p.format == linking::Format::WindowsLibrary);
    CB_CHECK_EQ(p.output, "out.dll");
    CB_CHECK(p.objects == std::vector<std::string>({"a.obj", "b c.obj", "c.obj"}));
    CB_CHECK(p.libraries == std::vector<std::string>{"x.lib"});
    CB_CHECK(p.is_quiet);
    CB_CHECK(!p.is_case_exact);
    CB_CHECK_EQ(p.heap_size.value_or(0), 1024u);
    CB_CHECK_EQ(p.stack_size.value_or(0), 512u);
    CB_CHECK_EQ(p.alignment, 16u);
    CB_CHECK_EQ(p.map.value_or(""), "m.map");
});

CB_TEST("link.directives.exports_imports_and_segments", [] {
    const linking::Plan p = plan("format windows export a.3=b resident, c import d KERNEL.4, e USER.Name segment 'X' preload fixed segment type code shared order clname CODE segment 'Z' clname DATA");
    CB_CHECK_EQ(p.exports.at(0).name + " " + p.exports.at(0).internal, "a b");
    CB_CHECK_EQ(p.exports.at(0).ordinal.value_or(0), 3);
    CB_CHECK(p.exports.at(0).is_resident);
    CB_CHECK_EQ(p.exports.at(1).internal, "c");
    CB_CHECK_EQ(p.imports.at(0).module, "KERNEL");
    CB_CHECK_EQ(p.imports.at(0).ordinal, 4);
    CB_CHECK_EQ(p.imports.at(1).entry, "Name");
    CB_CHECK_EQ(p.segment_rules.at(0).name, "X");
    CB_CHECK(p.segment_rules.at(0).traits.is_moveable == false);
    CB_CHECK(p.segment_rules.at(1).by == linking::SegmentRule::By::Type);
    CB_CHECK_EQ(p.order.at(0).segments.at(0), "Z");
    CB_CHECK_EQ(p.order.at(1).name, "DATA");
});

CB_TEST("link.directives.what_it_does_not_know_is_an_error", [] {
    CB_CHECK_THROWS_AS(linking::Fault, plan("format windows wrongword"));
    CB_CHECK_THROWS_AS(linking::Fault, plan("format windows option wrongoption"));
    CB_CHECK_THROWS_AS(linking::Fault, plan("@none.lnk"));
});

// What stays at its place cannot be thrown away, whatever was said of all code.
CB_TEST("link.directives.fixed_goes_before_discardable", [] {
    linking::SegmentTraits t;
    t.take({.is_moveable = true, .is_discardable = true});
    t.take({.is_moveable = false});
    CB_CHECK(!t.is_discardable.value_or(false));
});
