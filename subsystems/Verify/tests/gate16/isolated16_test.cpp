// Tests of the isolated 16-bit gate, on a real module (LZEXPAND.DLL: formats/testdata) used as its own rebuild, against the recorded answers of check()
// (testdata/isolated16.golden.json): every function equals itself, and
// beside the next function standing in for its rebuild each is told apart -- the first input and the first thing that differs -- with the callees answered
// or run for real (chained), with the inputs given, and for a name the tables do not know; plus the parts of the comparison (what a difference says), the
// tables as a document, the linker map and the threads the work is shared over.
//
// Design notes:
//   * a difference is worded plainly (`calls: original [a, b], ours [c]`; a byte result `byte 5`): the golden is compared with the quotes taken out;
//   * the scattered inputs and the guessed ones are drawn from our own generator (verify/lanes/win16), so a function that passes is `equivalent` for the same
//     reason and a function that differs is found on the same first input (the fixed ones come first);
//   * the shares of a big check are threads.
#include "verify/gate16/isolated16.hpp"

#include <nlohmann/json.hpp>

#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "knowledge/package.hpp"

using namespace cb;
using namespace cb::store;
using namespace cb::verify;
using namespace cb::verify::gate16;
namespace sfs = std::filesystem;
namespace w16 = cb::emulate::windows16;
using nlohmann::ordered_json;

namespace {

const ordered_json& iso_golden() {
    static const ordered_json g = json::load(testing::data_path("verify/gate16/testdata/isolated16.golden.json"));
    return g;
}

sfs::path iso_module() { return testing::data_path("formats/testdata/lzexpand.dll"); }

struct IsoWorld {
    fs::ScopedTempDir dir{"cb-isolated16"};
    knowledge::Store store{dir.path() / "k.sqlite", knowledge::DataFolders::under(sfs::path(CB_SOURCE_DIR).parent_path())};
    knowledge::Knowledge kb{store};
    std::map<std::string, std::uint32_t> sizes = {{"KERNEL.@15", 6}, {"KERNEL.@84", 8}, {"KERNEL.@82", 8}, {"KERNEL.@17", 2},
                                                  {"KERNEL.@18", 2}, {"KERNEL.@81", 2}, {"KERNEL.@86", 8}, {"KERNEL.@85", 6}};

    Isolated16Spec spec() {
        Isolated16Spec s;
        s.environment = [this](emulate::native_trace::Governor& governor) {
            w16::Environment env;
            env.governor = &governor;
            env.models = w16::models_of(kb);
            env.argument_bytes = [this](std::string_view api) -> std::optional<std::uint32_t> {
                const auto it = sizes.find(std::string(api));
                if (it == sizes.end()) return std::nullopt;
                return it->second;
            };
            return env;
        };
        return s;
    }

    IsolatedTables tables() const {
        IsolatedTables t;
        for (const auto& [name, row] : iso_golden().at("funcs").items()) t.funcs.insert_or_assign(name, IsolatedTables::Function{row.at(0).get<std::int64_t>(), row.at(1).get<bool>()});
        const ordered_json& places = iso_golden().at("places");
        for (std::size_t i = 0; i < places.size(); ++i) t.place["f" + std::to_string(i)] = {places.at(i).at(0).get<std::uint32_t>(), places.at(i).at(1).get<std::uint32_t>()};
        return t;
    }

    // A build folder whose linker map puts f0 ... where `where` says.
    sfs::path folder(const std::string& label, const ordered_json& where) {
        const sfs::path d = dir.path() / label;
        std::string map = "Segment Offset Symbol\n";
        for (std::size_t i = 0; i < where.size(); ++i) map += std::format("{:04x}:{:08x}  _f{}\n", where.at(i).at(0).get<std::uint32_t>(), where.at(i).at(1).get<std::uint32_t>(), i);
        fs::write_text(d / "m.map", map);
        return d;
    }
};

std::string iso_unquoted(std::string s) {
    s.erase(std::remove(s.begin(), s.end(), '\''), s.end());
    return s;
}

void iso_compare(const std::string& label, const std::vector<Isolated16Answer>& got, const ordered_json& want) {
    CB_CHECK_EQ(got.size(), want.size());
    for (std::size_t i = 0; i < got.size() && i < want.size(); ++i) {
        const ordered_json& w = want.at(i);
        testing::count_check();
        if (got[i].name != w.at(0).get<std::string>() || std::string(word(got[i].verdict)) != w.at(1).get<std::string>() ||
            got[i].why != iso_unquoted(w.at(2).get<std::string>())) {
            testing::record_failure(__FILE__, __LINE__, std::format("{} {}: the gate said {} / {} but expected {} / {}", label, got[i].name, word(got[i].verdict), got[i].why,
                                                                   w.at(1).get<std::string>(), iso_unquoted(w.at(2).get<std::string>())));
        }
    }
}

std::vector<std::string> iso_names(std::size_t from, std::size_t to) {
    std::vector<std::string> out;
    for (std::size_t i = from; i < to; ++i) out.push_back("f" + std::to_string(i));
    return out;
}

}  // namespace

CB_TEST("verify.isolated16.every_function_beside_itself_and_beside_another_is_the_recorded_verdict", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const IsolatedTables tables = w.tables();
    const std::size_t n = iso_golden().at("names").size();
    const sfs::path own = w.folder("own", iso_golden().at("places"));
    const sfs::path swapped = w.folder("swapped", iso_golden().at("swapped_places"));
    Isolated16Options options;
    options.image = iso_module();
    options.tables = tables;
    options.workers = 1;
    iso_compare("own", gate.check(iso_module(), own, iso_names(0, n), options), iso_golden().at("cases").at("own"));
    iso_compare("swapped", gate.check(iso_module(), swapped, iso_names(0, n), options), iso_golden().at("cases").at("swapped"));
    Isolated16Options chained = options;
    chained.chain = true;
    iso_compare("own chained", gate.check(iso_module(), own, iso_names(0, 4), chained), iso_golden().at("cases").at("own_chain"));
    iso_compare("swapped chained", gate.check(iso_module(), swapped, iso_names(0, 4), chained), iso_golden().at("cases").at("swapped_chain"));
    Isolated16Options given = options;
    const std::vector<lanes::Vector16> fixed = lanes::win16_vectors();
    given.inputs = std::vector<lanes::Vector16>{fixed[0], fixed[3], fixed[8]};
    iso_compare("swapped, inputs given", gate.check(iso_module(), swapped, iso_names(0, 5), given), iso_golden().at("cases").at("swapped_given"));
    std::vector<std::string> odd = {"nope", "f0"};
    iso_compare("unknown name", gate.check(iso_module(), own, odd, options), iso_golden().at("cases").at("unknown"));
});

// A text of up to 64 characters copied to sixteen bytes of the frame, unless there is none. One with no end runs over the return address: that excuses nothing (NETDI's 36:3148 and
// 5:12A8, whose C had the frame in DS).
CB_TEST("verify.isolated16.a_text_that_overruns_the_frame_excuses_nothing", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    struct Copy {
        bool through_ds = false;   // the frame's bytes written in DS
        bool ends = true;          // it stops at the text's end
        bool once = false;         // it copies one character
    };
    const auto module_of = [&](const std::string& label, const Copy& copy) {
        // enter 10h, 0 / push si / cmp word [bp+8], 0 / jz done / les si, [bp+6] / lea bx, [bp-10h] / mov cx, 40h / again: mov al, es:[si] / mov ss:[bx], al /
        // inc si / inc bx / or al, al / jz done / loop again / done: xor ax, ax / pop si / leave / retf 4
        Bytes code{0xC8, 0x10, 0, 0, 0x56, 0x83, 0x7E, 0x08, 0, 0x74, 0x17, 0xC4, 0x76, 0x06, 0x8D, 0x5E, 0xF0, 0xB9, 0x40, 0, 0x26, 0x8A, 0x04, 0x36, 0x88, 0x07,
                   0x46, 0x43, 0x0A, 0xC0, 0x74, 0x02, 0xE2, 0xF2, 0x33, 0xC0, 0x5E, 0xC9, 0xCA, 0x04, 0};
        if (copy.through_ds) code[23] = 0x3E;
        if (!copy.ends) code[28] = 0x0C, code[29] = 0x01;     // or al, 1
        if (copy.once) code[32] = 0x90, code[33] = 0x90;
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _text\n");
        return file;
    };
    const auto judge = [&](const sfs::path& original, const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("text", IsolatedTables::Function{4, true});
        options.tables->place["text"] = {4, 0x13A};
        return gate.check(original, ours.parent_path(), {"text"}, options).at(0);
    };
    const sfs::path ending = module_of("ending", {}), endless = module_of("endless", {.ends = false});
    CB_CHECK(judge(ending, ending).verdict == store::Verdict::Equivalent);
    CB_CHECK(judge(ending, module_of("ending_ds", {.through_ds = true})).verdict == store::Verdict::Divergent);
    CB_CHECK(judge(endless, module_of("endless_ds", {.through_ds = true, .ends = false})).verdict != store::Verdict::Equivalent);
    // (it returns where there is no text, and goes another way on every text: nothing was seen of that way)
    const Isolated16Answer once = judge(endless, module_of("once", {.ends = false, .once = true}));
    CB_CHECK_EQ(std::string(word(once.verdict)) + " " + once.why.substr(0, 31), "inconclusive not judged: overruns its frame:");
});

// A loop of ours with no end, or one that only takes longer than a run may: the first passed, its run cut off with nothing done differently (SETUPX's 25:0838, where
// Setup of Windows 95 hung).
CB_TEST("verify.isolated16.a_loop_with_no_end_is_not_the_same", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& body) {
        // push bp / mov bp, sp / push si / the body / mov ax, result / pop si / leave / retf 4
        Bytes code{0x55, 0x8B, 0xEC, 0x56};
        code.insert(code.end(), body.begin(), body.end());
        const Bytes leave{0x5E, 0xC9, 0xCA, 0x04, 0x00};
        code.insert(code.end(), leave.begin(), leave.end());
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _text\n");
        return file;
    };
    const sfs::path original = module_of("original", {0xB9, 0x04, 0, 0xE2, 0xFE, 0xB8, 0x07, 0});   // mov cx, 4 / loop $ / mov ax, 7
    const auto beside = [&](const sfs::path& retail, const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("text", IsolatedTables::Function{4, true});
        options.tables->place["text"] = {4, 0x13A};
        return gate.check(retail, ours.parent_path(), {"text"}, options).at(0);
    };
    const auto judge = [&](const sfs::path& ours) { return beside(original, ours); };
    CB_CHECK(judge(original).verdict == store::Verdict::Equivalent);
    const Isolated16Answer endless = judge(module_of("endless", {0xEB, 0xFE, 0x90, 0xB8, 0x07, 0}));   // jmp $
    // (nor where the original faults: mov ax, 1234h / mov es, ax)
    const sfs::path faulting = module_of("faulting", {0xB8, 0x34, 0x12, 0x8E, 0xC0, 0x90});
    CB_CHECK(beside(faulting, w.dir.path() / "endless" / "lz.dll").why.ends_with("ends: original fault, ours never"));
    CB_CHECK(endless.verdict == store::Verdict::Divergent);
    CB_CHECK(endless.why.ends_with("ends: original ret, ours never"));
    CB_CHECK(judge(module_of("longer", {0xB9, 0, 0, 0xE2, 0xFE, 0xB8, 0x07, 0})).verdict == store::Verdict::Equivalent);      // mov cx, 0: 65,536 rounds
    CB_CHECK(judge(module_of("longer_wrong", {0xB9, 0, 0, 0xE2, 0xFE, 0xB8, 0x08, 0})).verdict == store::Verdict::Divergent);
});

// A function that takes a count in AX, and one that never looks at it: each run entered it with the same word there, and the two "agreed" (GDI's 34:134A, whose C
// refused every point: no page was printed).
CB_TEST("verify.isolated16.an_argument_in_a_register_is_more_than_one_value", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const Bytes module = fs::read_file(iso_module());
    const std::size_t at = formats::ne::Module::open(module).segments()[3].file_offset + 0x13A;
    const auto module_of = [&](const std::string& label, const Bytes& test) {
        // the test / jb few / mov ax, 1 / retf 4 / few: mov ax, 0 / retf 4
        Bytes code = test;
        const Bytes rest{0x72, 0x06, 0xB8, 0x01, 0, 0xCA, 0x04, 0, 0xB8, 0, 0, 0xCA, 0x04, 0};
        code.insert(code.end(), rest.begin(), rest.end());
        Bytes bytes = module;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        fs::write_text(w.dir.path() / label / "m.map", "0004:0000013a  _few\n");
        return file;
    };
    const sfs::path original = module_of("counts", {0x3D, 0, 0x01});   // cmp ax, 100h
    const auto judge = [&](const sfs::path& ours) {
        Isolated16Options options;
        options.workers = 1;
        options.image = ours;
        options.tables.emplace();
        options.tables->funcs.insert_or_assign("few", IsolatedTables::Function{4, true});
        options.tables->place["few"] = {4, 0x13A};
        return gate.check(original, ours.parent_path(), {"few"}, options).at(0);
    };
    CB_CHECK(judge(original).verdict == store::Verdict::Equivalent);
    const Isolated16Answer never = judge(module_of("never_few", {0xF8, 0x90, 0x90}));   // clc
    CB_CHECK(never.verdict == store::Verdict::Divergent);
    CB_CHECK(never.why.find("AX=") != std::string::npos);
});

CB_TEST("verify.isolated16.the_work_is_shared_over_threads_and_the_answers_come_in_the_order_asked", [] {
    IsoWorld w;
    const Isolated16 gate(w.spec());
    const std::size_t n = iso_golden().at("names").size();
    const sfs::path swapped = w.folder("swapped", iso_golden().at("swapped_places"));
    Isolated16Options options;
    options.image = iso_module();
    options.tables = w.tables();
    options.workers = 2;   // more names than twice the workers: shared out
    std::vector<std::string> names = iso_names(0, n);
    std::reverse(names.begin(), names.end());
    const std::vector<Isolated16Answer> got = gate.check(iso_module(), swapped, names, options);
    CB_CHECK_EQ(got.size(), n);
    options.workers = 1;
    const std::vector<Isolated16Answer> serial = gate.check(iso_module(), swapped, names, options);
    for (std::size_t i = 0; i < n; ++i) {
        CB_CHECK_EQ(got[i].name, names[i]);
        CB_CHECK(got[i].verdict == serial[i].verdict);
        CB_CHECK_EQ(got[i].why, serial[i].why);
    }
});

CB_TEST("verify.isolated16.the_image_defaults_to_the_file_named_as_the_original_and_the_tables_to_the_spec", [] {
    IsoWorld w;
    Isolated16Spec spec = w.spec();
    bool asked = false;
    spec.tables = [&](const sfs::path&) {
        asked = true;
        return w.tables();
    };
    const Isolated16 gate(spec);
    const sfs::path own = w.folder("own", iso_golden().at("places"));
    sfs::copy_file(iso_module(), own / "LZEXPAND.DLL");   // (the file is found by name, in any case)
    const auto got = gate.check(iso_module(), own, {"f0"});
    CB_CHECK(asked);
    CB_CHECK_EQ(got.size(), std::size_t(1));
    CB_CHECK(got[0].verdict == Verdict::Equivalent);
    // no such file in the folder, no tables to ask: said
    const sfs::path empty = w.folder("empty", ordered_json::array());
    CB_CHECK_THROWS_AS(NotFoundError, (void)gate.check(iso_module(), empty, {"f0"}));
    CB_CHECK_THROWS_AS(UsageError, (void)Isolated16(w.spec()).check(iso_module(), own, {"f0"}));
});

CB_TEST("verify.isolated16.the_linker_map_gives_each_name_its_first_place", [] {
    fs::ScopedTempDir dir("cb-isolated16-map");
    fs::write_text(dir.path() / "m.map",
                   "Address        Symbol\n"
                   "0001:0000049e  _Alpha@8\n"
                   "0002:00000010+ Beta\n"
                   "0003:0010*     _gamma_one\n"
                   "0001:00000000  _Alpha\n"
                   "junk line\n"
                   "0004:zz        _bad\n"
                   "0005:00000020  _delta   \n");
    const auto places = built_places(dir.path());
    CB_CHECK_EQ(places.size(), std::size_t(4));
    CB_CHECK_EQ(places.at("Alpha").seg, 1u);
    CB_CHECK_EQ(places.at("Alpha").off, 0x49eu);   // the first place a name is given
    CB_CHECK_EQ(places.at("Beta").seg, 2u);
    CB_CHECK_EQ(places.at("gamma_one").off, 0x10u);
    CB_CHECK_EQ(places.at("delta").seg, 5u);
    CB_CHECK_THROWS_AS(NotFoundError, (void)built_places(dir.path() / "none"));
});

CB_TEST("verify.isolated16.data_beside_the_code_has_one_name_in_the_original_and_in_the_build", [] {
    fs::ScopedTempDir dir("cb-isolated16-code-data");
    fs::write_text(dir.path() / "m.h",
                   "_Packed struct codebreaker_code_2 {\n  uint1 at_078d[21];\n  uint1 __based(__segname(\"_CODE\")) *at_0900[2];\n  uint1 at_8e6e[4];\n};\n"
                   "_Packed struct codebreaker_code_3 {\n  uint1 at_0010[4];\n};\n");
    const auto places = code_data_places(dir.path(), {{"codebreaker_code_2", {2, 0x5000}}});
    CB_CHECK_EQ(places.original.size(), std::size_t(29));   // (segment 3's are not in the build)
    CB_CHECK_EQ(places.original.at({2, 0x78d}), places.built.at({2, 0x5000}));
    CB_CHECK_EQ(places.original.at({2, 0x8e6f}), places.built.at({2, 0x5000 + 21 + 4 + 1}));
    CB_CHECK(places.original.at({2, 0x8e6e}) != places.original.at({2, 0x78d}));
    CB_CHECK(code_data_places(dir.path() / "none", {}).original.empty());
});

CB_TEST("verify.isolated16.the_tables_are_a_document_and_back", [] {
    IsolatedTables t;
    t.funcs.insert_or_assign("b", IsolatedTables::Function{8, true});
    t.funcs.insert_or_assign("a", IsolatedTables::Function{-1, false});
    t.wide = {"b"};
    t.place["a"] = {2, 0x10};
    t.place["b"] = {3, 0x20};
    const knowledge::Value doc = t.to_value();
    const IsolatedTables back = IsolatedTables::from_value(doc);
    CB_CHECK_EQ(back.funcs.size(), std::size_t(2));
    CB_CHECK(back.funcs.at("b") == t.funcs.at("b"));
    CB_CHECK(back.funcs.at("a") == t.funcs.at("a"));
    CB_CHECK_EQ(back.funcs.begin()->first, "b");   // (in the order given)
    CB_CHECK(back.wide == t.wide);
    CB_CHECK_EQ(back.place.at("b").off, 0x20u);
    CB_CHECK_THROWS_AS(FormatError, (void)IsolatedTables::from_value(knowledge::Value("not a document")));
    CB_CHECK_THROWS_AS(FormatError, (void)IsolatedTables::from_value(knowledge::Value(knowledge::Value::Map{{"funcs", knowledge::Value(knowledge::Value::Map{{"x", knowledge::Value("y")}})},
                                                                                                           {"wide", knowledge::Value(knowledge::Value::List{})},
                                                                                                           {"place", knowledge::Value(knowledge::Value::Map{})}})));
});

// USER's 13:0AA4: an answer halved until it is 0000:D040 looked like the first function of segment 8 in the original, another in the build.
CB_TEST("verify.isolated16.calls_that_differ_in_names_alone", [] {
    CB_CHECK(names_alone_differ({"sub_13_0462(ce12,&sub_8_0000,d040)"}, {"sub_13_0462(ce12,&sub_8_48FA,d040)"}));
    CB_CHECK(names_alone_differ({"sub_9_02EA(14,b03c)"}, {"sub_9_02EA(14,stack)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(14,b03c)"}, {"sub_9_02EA(15,stack)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(&sub_1_0000,1)"}, {"sub_9_02EB(&sub_1_0010,1)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(1)"}, {"sub_9_02EA(1)"}));
    CB_CHECK(!names_alone_differ({"sub_9_02EA(1)"}, {}));
});

CB_TEST("verify.isolated16.what_a_difference_says", [] {
    GatePrint a, b;
    a.exit = b.exit = "ret";
    a.result_kind = b.result_kind = GatePrint::ResultKind::Number;
    a.result = b.result = 5;
    a.pop = b.pop = 8;
    a.kept = b.kept = std::array<bool, 3>{true, true, true};
    CB_CHECK(!gate_difference(a, b).has_value());
    GatePrint c = b;
    c.exit = "fault";
    CB_CHECK_EQ(gate_difference(a, c).value(), "ends: original ret, ours fault");
    c = b;
    // its frame used through DS, by ours alone
    c.frame_through_ds = 0xFE82;
    CB_CHECK_EQ(gate_difference(a, c).value(), "uses its frame through DS: ours at DS:fe82, the original never");
    a.frame_through_ds = 0xFEA0;
    CB_CHECK(!gate_difference(a, c).has_value());
    a.frame_through_ds.reset();
    c = b;
    a.calls = {"x()", "y()", "z()"};
    c.calls = {"x()", "w()"};
    CB_CHECK_EQ(gate_difference(a, c).value(), "calls: original [y(), z()], ours [w()]");
    // a run cut off at the step limit says nothing past where it stopped: the calls up to the shorter run's last are what compares
    c.exit = "truncated";
    c.calls = {"x()", "y()"};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.calls = {"x()", "q()"};
    CB_CHECK_EQ(gate_difference(a, c).value(), "calls: original [y(), z()], ours [q()]");
    // ... nor where the original goes on to a fault (SYSDETMG's 4:5484)
    a.exit = "fault";
    c.calls = {"x()", "y()"};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.calls = {"x()", "q()"};
    CB_CHECK(gate_difference(a, c).has_value());
    a.exit = "ret";
    // a function that leaves its arguments to the caller: the words the original takes off after it are the ones to pass
    c = b;
    a.calls = c.calls = {"api SETUPX.132()"};
    a.open[0] = {2, {"api SETUPX.132()", "api SETUPX.132(1)", "api SETUPX.132(1,2)", "api SETUPX.132(1,2,3)"}};
    c.open[0] = {0, {"api SETUPX.132()", "api SETUPX.132(1)", "api SETUPX.132(1,2)", "api SETUPX.132(1,2,9)"}};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.open[0].as[2] = "api SETUPX.132(1,7)";
    CB_CHECK_EQ(gate_difference(a, c).value(), "calls: original [api SETUPX.132(1,2)], ours [api SETUPX.132(1,7)]");
    a.open.clear();
    a.calls.clear();
    // what it leaves in the data segment and through a far pointer
    c = b;
    a.data = {{4, std::uint8_t{1}}, {6, std::uint8_t{2}}};
    c.data = {{4, std::uint8_t{1}}, {6, std::uint8_t{3}}, {8, std::uint8_t{4}}};
    CB_CHECK_EQ(gate_difference(a, c).value(), "leaves in the data segment: original [0006=2, 0008=none], ours [0006=3, 0008=4]");
    a.data.clear();
    c.data.clear();
    // a far pointer to one of the module's own functions is the function it names (where it sits differs in a rebuild)
    a.code_pointers = {{0x10 * 2, "WNDPROC"}};
    c.code_pointers = {{0x10 * 2, "WNDPROC"}};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.code_pointers = {{0x10 * 2, "OTHER"}};
    CB_CHECK_EQ(gate_difference(a, c).value(), "stores pointers to functions: original [DS:0010=&WNDPROC], ours [DS:0010=&OTHER]");
    a.code_pointers.clear();
    c.code_pointers.clear();
    a.far = {{0x5000, std::uint8_t{7}}};
    CB_CHECK_EQ(gate_difference(a, c).value(), "leaves through a far pointer: original [5000=7], ours [5000=none]");
    a.far_kept = {0x5000};   // (it held 7 already)
    CB_CHECK(!gate_difference(a, c).has_value());
    a.far_kept.clear();
    a.far.clear();
    // the result: a number, a function that sets none matches anything, a byte matches by its low byte
    c.result = 6;
    CB_CHECK_EQ(gate_difference(a, c).value(), "returns: original 5, ours 6");
    a.result_kind = GatePrint::ResultKind::NoResult;
    CB_CHECK(!gate_difference(a, c).has_value());
    a.result_kind = GatePrint::ResultKind::Byte;
    a.result = 0x12;
    c.result = 0x3412;
    c.result_kind = GatePrint::ResultKind::Number;
    CB_CHECK(!gate_difference(a, c).has_value());
    c.result = 0x3413;
    CB_CHECK_EQ(gate_difference(a, c).value(), "returns: original byte 12, ours 3413");
    c.result_kind = GatePrint::ResultKind::DataSelector;
    CB_CHECK(gate_difference(a, c).has_value());
    // (the original's own DS left in AX by its prologue: no result, ours anything)
    a.result_kind = GatePrint::ResultKind::DataSelector;
    c.result_kind = GatePrint::ResultKind::Number;
    c.result = 5;
    CB_CHECK(!gate_difference(a, c).has_value());
    // four bytes whose upper two are DX as it came in: the lower two alone
    a.result_kind = GatePrint::ResultKind::Number;
    a.result = 0x0C54000D;
    c.result = 0xD;
    CB_CHECK(gate_difference(a, c).has_value());
    a.low_word_only = true;
    CB_CHECK(!gate_difference(a, c).has_value());
    c.result = 0xE;
    CB_CHECK(gate_difference(a, c).has_value());
    // the stack and the registers
    a = b;
    c = b;
    c.pop = 10;
    CB_CHECK_EQ(gate_difference(a, c).value(), "removes argument bytes: original 8, ours 10");
    c = b;
    c.kept = std::array<bool, 3>{true, false, true};
    CB_CHECK_EQ(gate_difference(a, c).value(), "keeps SI, DI, DS: original kept/kept/kept, ours kept/changed/kept");
    // an interrupt: the registers the build set are the original's; one it did not set says nothing, but AX it must
    a = b;
    a.calls = {"api INT 31h"};
    a.interrupts[0] = {{"6", "87", "3", "4", "5", "6", "DS", "DS"}, 0xFF};
    c = a;
    c.interrupts[0] = {{"6", "87", "0", "0", "0", "0", "DS", "DS"}, 0x03};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.interrupts[0].registers[1] = "88";
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 31h: original BX = 87, ours 88");
    c.interrupts[0].set = 0x02;
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 31h: ours does not set AX");
    // one it did not set at the first interrupt and hands on at the second as it found it: what each side happened to have there
    a.calls = c.calls = {"api INT 21h", "api INT 21h"};
    a.interrupts[0] = a.interrupts[1] = {{"6", "87", "3", "4", "5", "0", "DS", "DS"}, 0xFF, 0x20};
    c.interrupts[0] = {{"6", "87", "3", "4", "5", "100", "DS", "DS"}, 0x01};
    c.interrupts[1] = {{"6", "87", "3", "4", "5", "100", "DS", "DS"}, 0x21};
    CB_CHECK(!gate_difference(a, c).has_value());
    c.interrupts[1].registers[5] = "101";
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 21h: original DI = 0, ours 101");
    c.interrupts[1].registers[5] = "100";
    a.interrupts[0].entered = 0;   // (the original put it there for the first)
    CB_CHECK_EQ(gate_difference(a, c).value(), "api INT 21h: original DI = 0, ours 100");
});

// BX beside ES is an offset only where the build set ES for the interrupt: left holding the stack's selector, it made BX = 0 a place in the stack.
// A run that writes more than its record keeps: what it left in memory is not all there, on either side (SYSDETMG's 2:23B4).
CB_TEST("verify.isolated16.a_record_that_is_full_says_nothing_of_memory", [] {
    GatePrint a, b;
    a.exit = b.exit = "ret";
    a.result_kind = b.result_kind = GatePrint::ResultKind::Number;
    a.far[0xB067EE] = 230;
    CB_CHECK(gate_difference(a, b).has_value());
    b.writes_lost = true;
    CB_CHECK(!gate_difference(a, b).has_value());
    b.result = 1;   // (its result still does)
    CB_CHECK(gate_difference(a, b).has_value());
});

// A byte written with the value it had is let pass only where the function read it first (`or dword ptr`): COMMCTRL's 6:2404, whose C stored one byte of four.
CB_TEST("verify.isolated16.a_store_over_the_same_value_still_says_its_width", [] {
    const auto print = [](std::uint32_t size, bool reads) {
        auto t = std::make_shared<w16::Trace16>();
        t->observed.mem_writes.push_back({.pc = 0, .addr = 0xB05000, .size = size, .value = 0, .n = 9, .old = 0});
        if (reads) t->observed.mem_reads.push_back({.pc = 0, .addr = 0xB05000, .size = 4, .value = 0, .n = 9});
        emulate::Run run;
        run.writes.push_back({.address = 0xB05000, .size = size, .value = 0, .old = 0});
        run.raw = std::shared_ptr<const w16::Trace16>(t);
        return gate_print(run, false, 0, {});
    };
    CB_CHECK(gate_difference(print(4, false), print(1, false)).has_value());
    CB_CHECK(!gate_difference(print(4, true), print(1, true)).has_value());
    CB_CHECK(!gate_difference(print(4, false), print(4, false)).has_value());
});

CB_TEST("verify.isolated16.an_interrupts_offset_is_told_with_the_segment_it_was_given", [] {
    const auto bx = [](std::uint16_t set) {
        auto t = std::make_shared<w16::Trace16>();
        t->entry_regs.ds = 0x400;
        t->entry_regs.ss = 0x330;
        emulate::ImportHit hit;
        hit.api = "INT 2Fh";
        hit.interrupt = 0x2F;
        hit.registers = {0x4A11, 0, 0, 0, 0, 0, 0x400, 0x330};
        hit.registers_set = set;
        t->imports_hit.push_back(hit);
        emulate::Run run;
        run.raw = std::shared_ptr<const w16::Trace16>(t);
        return gate_print(run, false, 0, {}).interrupts.at(0).registers[1];
    };
    CB_CHECK_EQ(bx(0x03), "0");       // (AX and BX)
    CB_CHECK_EQ(bx(0x83), "stack");   // (and ES)
});

// A place of the frame read through DS is another place in a DLL, and the same one in a program.
CB_TEST("verify.isolated16.a_programs_frame_is_in_its_data_segment", [] {
    auto t = std::make_shared<w16::Trace16>();
    t->entry_regs.ds = 0x400;
    t->entry_regs.ss = 0x330;
    t->layout.data_base = 0x100000;
    t->observed.mem_writes.push_back({.addr = w16::kStackBase + 0xFFC0, .size = 2, .n = 1});
    t->observed.mem_reads.push_back({.addr = 0x100000 + 0xFFDA, .size = 2, .n = 2});
    emulate::Run run;
    run.raw = std::shared_ptr<const w16::Trace16>(t);
    CB_CHECK(gate_print(run, false, 0, {}).frame_through_ds == 0xFFDA);
    CB_CHECK(!gate_print(run, false, 0, {}, true).frame_through_ds.has_value());
});

CB_TEST("verify.isolated16.an_input_as_a_verdict_names_it", [] {
    lanes::Vector16 v;
    v.args = {0x10, 0x20, 0xFFFF, 0x4, 0x99};
    CB_CHECK_EQ(gate_input_text(v), "args 10 20 ffff 4");
    v.guided = true;
    v.stub_ret = 0x1234;
    v.mem.push_back({w16::DataOffset{0x1c}, Bytes{1, 2}});
    v.mem.push_back({std::uint32_t{0xB00010}, Bytes{0xAB}});
    v.mem.push_back({w16::DataOffset{0x99}, Bytes{9}});   // (the first two only)
    CB_CHECK_EQ(gate_input_text(v), "guided args 10 20 ffff 4, DS:001c=0102, b00010=ab, windows returns 1234");
    v.vary = 7;   // (told by its seed, not by the 64 KB behind its pointers)
    CB_CHECK_EQ(gate_input_text(v), "varied 7, args 10 20 ffff 4");
});
