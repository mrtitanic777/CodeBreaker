// Tests of the check for reads and writes L2 leaves open (l2/memory.hpp): each kind it names, what it must not name, and the statement's
// way through JSON.
#include "l2/memory.hpp"

#include "core/arena.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "l2/l2.hpp"

namespace {

using cb::Arena;
namespace ir = cb::translate::ir;
namespace l2 = cb::translate::l2;

const std::string kNear = R"({"node":"Name","sym":{"kind":"param","name":"p"},"type":{"kind":"ptr","space":"near","seg":"ds","to":{"kind":"i16"}}})";
std::string mem_read(const std::string& access, const std::string& type = R"({"kind":"i16"})") {
    return R"({"node":"Unary","op":"*","type":)" + type + (access.empty() ? "" : R"(,"access":)" + access) + R"(,"x":)" + kNear + "}";
}
std::vector<l2::Open> mem_open(const std::string& text, std::size_t reads = 1, std::size_t writes = 0) {
    Arena arena;
    const ir::Node* n = l2::from_json(arena, cb::json::parse(text));
    const cb::Json written = l2::to_json(*n);
    CB_CHECK(l2::to_json(*l2::from_json(arena, written)) == written);
    const l2::MemoryFacts facts = l2::memory_facts(n);
    CB_CHECK_EQ(facts.reads, reads);
    CB_CHECK_EQ(facts.writes, writes);
    std::vector<l2::Open> out;
    for (const l2::OpenAccess& o : facts.open) out.push_back(o.open);
    return out;
}

}  // namespace

CB_TEST("translate.l2.memory.a_read_that_is_stated_leaves_nothing_open", [] {
    CB_CHECK(mem_open(mem_read(R"({"bytes":2,"space":"near","segment":"ds"})")).empty());
});

CB_TEST("translate.l2.memory.each_thing_left_open_is_named", [] {
    CB_CHECK(mem_open(mem_read(""), 0) == std::vector{l2::Open::NoAccess});
    CB_CHECK(mem_open(mem_read(R"({"bytes":2,"space":"near","segment":"unknown"})")) == std::vector{l2::Open::NoSegment});
    CB_CHECK(mem_open(mem_read(R"({"bytes":2,"space":"near","segment":"ss"})")) == std::vector{l2::Open::OtherSegment});
    CB_CHECK(mem_open(mem_read(R"({"bytes":1,"space":"near","segment":"ds"})")) == std::vector{l2::Open::OtherSize});
    CB_CHECK(mem_open(mem_read(R"({"bytes":1,"space":"near","segment":"ds"})", R"({"kind":"class","name":"xunknown2"})")) ==
             std::vector{l2::Open::OtherSize});
});

CB_TEST("translate.l2.memory.a_store_is_a_write_and_what_it_stores_is_read", [] {
    const std::string stated = mem_read(R"({"bytes":2,"space":"near","segment":"ds"})");
    CB_CHECK(mem_open(R"({"node":"Assign","target":)" + stated + R"(,"value":)" + stated + "}", 1, 1).empty());
});

CB_TEST("translate.l2.memory.an_address_and_a_variable_are_not_reads", [] {
    CB_CHECK(mem_open(R"({"node":"Unary","op":"&","x":)" + mem_read("") + "}", 0).empty());
    CB_CHECK(mem_open(R"({"node":"Select","obj":{"node":"Name","sym":{"kind":"local","name":"v"}},"sym":{"kind":"field","name":"f"}})", 0).empty());
    // (a part of a place: the read is of the whole expression, and stated once)
    CB_CHECK(mem_open(R"({"node":"Select","access":{"bytes":2,"space":"near","segment":"ds"},"obj":)" + mem_read("") +
                      R"(,"sym":{"kind":"field","name":"f"}})").empty());
});

CB_TEST("translate.l2.memory.a_part_of_what_was_read_and_a_call_are_not_reads", [] {
    // (`(*p).f`, a half of the four bytes the instruction read)
    CB_CHECK(mem_open(R"({"node":"Select","obj":)" + mem_read(R"({"bytes":2,"space":"near","segment":"ds"})") + R"(,"sym":{"kind":"field","name":"f"}})").empty());
    CB_CHECK(mem_open(R"({"node":"Call","target":)" + mem_read("") + R"(,"args":[]})", 0).empty());
});

CB_TEST("translate.l2.memory.a_place_in_ds_is_no_far_pointer", [] {
    const auto read = [](const std::string& pointer) {
        return R"({"node":"Unary","op":"*","type":{"kind":"i16"},"access":{"bytes":2,"space":"near","segment":"ds"},"x":{"node":"Cast","type":)" + pointer +
               R"(,"x":{"node":"Lit","type":{"kind":"i16"},"value":664}}})";
    };
    CB_CHECK(mem_open(read(R"({"kind":"ptr","space":"near","seg":"ds","to":{"kind":"i16"}})")).empty());
    CB_CHECK(mem_open(read(R"({"kind":"ptr","space":"far","to":{"kind":"i16"}})")) == std::vector{l2::Open::OtherSegment});
});
