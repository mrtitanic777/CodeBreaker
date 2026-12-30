// Libraries of objects.
#include "small_objects.hpp"

#include "core/testing.hpp"

using namespace small_objects;

namespace {
Bytes module(std::string_view name) {
    Object o(name);
    o.defines(name, o.code("_TEXT", Bytes{0xC3}), 0);
    return o.done();
}
}  // namespace

CB_TEST("link.library.modules_by_name", [] {
    const linking::Library l("c.lib", library({module("one"), module("Two")}), true);
    CB_CHECK_EQ(l.find("one").value_or(9), 0u);
    CB_CHECK_EQ(l.find("Two").value_or(9), 1u);
    CB_CHECK(!l.find("two"));
    CB_CHECK_EQ(l.module(1).called(), "c.lib(Two)");
    CB_CHECK_EQ(linking::Library("c.lib", library({module("one"), module("Two")}), false).find("two").value_or(9), 1u);
});

CB_TEST("link.library.each_is_there_once", [] {
    linking::Libraries all([](const std::string& name) { return name == "none.lib" ? std::nullopt : std::optional(library({module("one")})); }, {}, true);
    CB_CHECK(all.add("a.lib"));
    CB_CHECK(all.add("a.lib"));
    CB_CHECK(!all.add("none.lib"));
    CB_CHECK_EQ(all.all().size(), 1u);
});
