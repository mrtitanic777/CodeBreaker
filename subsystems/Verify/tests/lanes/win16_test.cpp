// Tests of the 16-bit Windows lane, on a real module (LZEXPAND.DLL: formats/testdata) against the recorded answers
// (testdata/win16_lane.golden.json): the fixed inputs, the fingerprint of every exported function on the first ten
// of them, the spans of the functions, the directed inputs, the places of a caller-frame helper, and the verdict of every exported function beside
// itself and beside another function of the module standing in for its rebuild; plus the kind interface (prepare, build) over stand-in compile and link
// steps, and the pieces a build is made of (the code images, the rebuild's own data, the names of code segments).
//
// Design notes:
//   * the four scattered inputs are drawn from a SplitMix64 generator seeded with 0x16, so those words differ (they are
//     deterministic: every word a different even offset below 0x7F00, odd words the safe selector in every second input);
//     the golden is compared on the ten fixed inputs only;
//   * the guessing explorer (the lane has no lifters here) draws from the same generator, so the inputs it finds differ and a
//     `coverage=NN` limit may differ by a few points: verdicts, reasons and details are compared exactly, limits other than coverage exactly, coverage
//     within ten points;
//   * the original's runs are kept within one judgement only;
//   * the profile is made over our own text.
#include "verify/lanes/win16.hpp"

#include <nlohmann/json.hpp>

#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "knowledge/package.hpp"

using namespace cb;
using namespace cb::store;
using namespace cb::verify;
using namespace cb::verify::lanes;
namespace sfs = std::filesystem;
namespace w16 = cb::emulate::windows16;
using nlohmann::ordered_json;

namespace {

const ordered_json& w16_golden() {
    static const ordered_json g = json::load(testing::data_path("verify/lanes/testdata/win16_lane.golden.json"));
    return g;
}

sfs::path w16_module() { return testing::data_path("formats/testdata/lzexpand.dll"); }

struct Win16World {
    fs::ScopedTempDir dir{"cb-win16-lane"};
    knowledge::Store store{dir.path() / "k.sqlite", knowledge::DataFolders::under(sfs::path(CB_SOURCE_DIR).parent_path())};
    knowledge::Knowledge kb{store};
    std::map<std::string, std::uint32_t> sizes = [] {
        std::map<std::string, std::uint32_t> s;
        for (const auto& [api, bytes] : w16_golden().at("sizes").items()) s[api] = bytes.get<std::uint32_t>();
        return s;
    }();

    w16::Environment environment(emulate::native_trace::Governor& governor) {
        w16::Environment env;
        env.governor = &governor;
        env.models = w16::models_of(kb);
        env.argument_bytes = [this](std::string_view api) -> std::optional<std::uint32_t> {
            const auto it = sizes.find(std::string(api));
            if (it == sizes.end()) return std::nullopt;
            return it->second;
        };
        return env;
    }

    Win16LaneSpec spec() {
        Win16LaneSpec s;
        s.environment = [this](emulate::native_trace::Governor& g, const sfs::path&) { return environment(g); };
        s.compiler_options = "-ml -ecd";
        return s;
    }
};

std::vector<std::pair<std::uint32_t, std::uint32_t>> w16_places() {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
    for (const ordered_json& p : w16_golden().at("places")) out.emplace_back(p.at(0).get<std::uint32_t>(), p.at(1).get<std::uint32_t>());
    return out;
}

std::string w16_name(std::uint32_t seg, std::uint32_t off) { return std::format("{}:{:x}", seg, off); }

std::vector<std::int64_t> w16_words(const ordered_json& j) { return j.get<std::vector<std::int64_t>>(); }

}  // namespace

CB_TEST("verify.win16.the_fixed_inputs_are_the_recorded_ones", [] {
    const std::vector<Vector16> v = win16_vectors();
    CB_CHECK_EQ(v.size(), w16_golden().at("n_vectors").get<std::size_t>());
    for (std::size_t i = 0; i < 10; ++i) CB_CHECK(v[i].args == w16_words(w16_golden().at("vectors").at(i)));
    // the scattered four: every word an even offset, the odd ones of every second input the safe selector; the same on every run
    CB_CHECK(win16_vectors()[11].args == v[11].args);
    for (std::size_t i = 10; i < 14; ++i) {
        CB_CHECK_EQ(v[i].args.size(), std::size_t(8));
        for (std::size_t k = 0; k < 8; ++k) {
            const bool selector = (i - 10) % 2 != 0 && k % 2 != 0;
            if (selector) CB_CHECK_EQ(v[i].args[k], w16::kSafeSelector);
            else CB_CHECK(v[i].args[k] % 2 == 0 && v[i].args[k] >= 0x100 && v[i].args[k] < 0x7F00);
        }
    }
    CB_CHECK(v[10].args != v[11].args);
    CB_CHECK_EQ(v[0].words().size(), std::size_t(8));
});

CB_TEST("verify.win16.a_fingerprint_is_the_recorded_one", [] {
    Win16World w;
    emulate::native_trace::Governor governor;
    w16::Environment recorded = w.environment(governor);
    recorded.module_slot = 300;   // (as the golden was recorded: its selectors are in the writes' checksums)
    w16::Runner runner(std::move(recorded));
    const formats::ne::Module nef = formats::ne::Module::open_file(w16_module());
    std::map<std::uint64_t, core16::SegOff> where;
    const auto places = w16_places();
    for (std::size_t i = 0; i < places.size(); ++i) where[i] = {places[i].first, places[i].second};
    const auto spans = Win16Lane::spans(nef, where);
    // the spans and instruction counts
    for (const auto& [i, want] : w16_golden().at("spans").items()) {
        const auto at = spans.find(std::stoull(i));
        CB_CHECK(at != spans.end());
        if (at == spans.end()) continue;
        CB_CHECK_EQ(at->second.first.start, want.at(0).at(0).get<std::uint32_t>());
        CB_CHECK_EQ(at->second.first.end, want.at(0).at(1).get<std::uint32_t>());
        CB_CHECK_EQ(at->second.second, want.at(1).get<std::int64_t>());
    }
    const std::vector<Vector16> vectors = win16_vectors();
    std::size_t compared = 0;
    for (std::size_t f = 0; f < places.size(); ++f) {
        const auto& [seg, off] = places[f];
        const auto span = spans.at(f).first;
        // the code of the segment, for the path of the function's own jumps
        const std::vector<formats::ne::Segment> segments = nef.segments();
        const formats::ne::Segment& s = segments[seg - 1];
        JumpTable jumps(Bytes(nef.data().begin() + s.file_offset, nef.data().begin() + s.file_offset + s.length), seg);
        Win16Target target{w16_module(), seg, off, false, false, span};
        Win16Side side;
        side.jumps = &jumps;
        const ordered_json& rows = w16_golden().at("fingerprints").at(w16_name(seg, off));
        for (std::size_t k = 0; k < 10; ++k) {
            const ordered_json& want = rows.at(k);
            const Win16Print got = win16_fingerprint(runner, win16_judge_base(), target, vectors[k], side);
            const std::string what = std::format("{} input {}", w16_name(seg, off), k);
            CB_CHECK(!got.fp.err);
            CB_CHECK_EQ(got.fp.exit, want.at("exit").get<std::string>());
            CB_CHECK_EQ(got.fp.ret.value_or(-1), want.at("ret").is_null() ? -1 : want.at("ret").get<std::int64_t>());
            CB_CHECK(got.fp.deps == want.at("deps").get<std::vector<std::string>>());
            CB_CHECK_EQ(got.fp.writes.value_or("?"), want.at("writes").get<std::string>());
            CB_CHECK_EQ(got.fp.pop.value_or(-1), want.at("pop").is_null() ? -1 : want.at("pop").get<std::int64_t>());
            CB_CHECK_EQ(got.fp.saved.value_or(false), want.at("saved").is_null() ? false : want.at("saved").get<bool>());   // (null: a run that did not return)
            CB_CHECK(got.fp.cov == want.at("cov").get<std::vector<std::int64_t>>());
            std::vector<std::pair<std::int64_t, bool>> trail, want_trail;
            for (const concolic::Step& t : got.trail) trail.emplace_back(t.site, t.taken);
            for (const ordered_json& t : want.at("trail")) want_trail.emplace_back(t.at(0).get<std::int64_t>(), t.at(1).get<bool>());
            CB_CHECK(trail == want_trail);
            ++compared;
        }
    }
    CB_CHECK(compared >= 200);
});

// A switch whose table lies from 8000h on, which the decoder writes as a distance below zero: what it leads to is the function's too (DSKMAINT's 4:BC80).
CB_TEST("verify.win16.a_switch_table_in_the_upper_half_of_a_segment_is_read", [] {
    constexpr std::uint32_t kStart = 0x8000, kCall = 0x8010, kEnd = 0x8016;
    for (const int by : {0xA7, 0xA4, 0xA5}) {   // (bx, si, di)
        Bytes code(kStart, 0x90);
        // cmp bx, 1 / ja 8015h / shl bx, 1 / jmp cs:[bx+800Ch] / 800C: two places / 8010: call [20h] / ret / 8015: ret
        for (const int b : {0x83, 0xFB, 1, 0x77, 0x10, 0xD1, 0xE3, 0x2E, 0xFF, by, 0x0C, 0x80, 0x10, 0x80, 0x15, 0x80, 0xFF, 0x16, 0x20, 0, 0xC3, 0xC3})
            code.push_back(static_cast<std::uint8_t>(b));
        JumpTable jumps(code, 1);
        const std::vector<JumpTable::Table> tables = jumps.tables({kStart, kEnd});
        CB_CHECK_EQ(tables.size(), std::size_t{1});
        if (tables.empty()) continue;
        CB_CHECK_EQ(tables[0].at, 0x800Cu);
        CB_CHECK(tables[0].cases == (std::vector<std::uint32_t>{kCall, 0x8015}));
        const JumpTable::Reach none = jumps.reach({kStart, kEnd}, {});
        CB_CHECK_EQ(none.instructions, std::size_t{7});
        CB_CHECK(none.calls_not_run == std::vector<std::uint32_t>{kCall});
        CB_CHECK(none.pointer_calls_run.empty());
        CB_CHECK(jumps.reach({kStart, kEnd}, {w16::segment_base(1) + kCall}).pointer_calls_run == std::vector<std::uint32_t>{kCall});
    }
});

// The locals a call is to fill: a structure as far as it is read, a far pointer, a text never looked into -- and none past a local the function sets itself.
CB_TEST("verify.win16.the_locals_a_function_hands_out_are_read_from_its_code", [] {
    using Output = w16::Setup::Output;
    const Bytes code{0xC8, 0x60, 0, 0,          // enter 60h, 0
                     0xC7, 0x46, 0xF8, 1, 0,    // mov word [bp-8], 1
                     0x8D, 0x46, 0xF0, 0x50,    // lea ax, [bp-10h] / push ax
                     0x8D, 0x46, 0xE0, 0x50,    // lea ax, [bp-20h] / push ax
                     0x8D, 0x46, 0xA8, 0x50,    // lea ax, [bp-58h] / push ax
                     0x8B, 0x46, 0xF4,          // mov ax, [bp-0Ch]
                     0xC4, 0x5E, 0xE2,          // les bx, [bp-1Eh]
                     0x8B, 0x46, 0xF8,          // mov ax, [bp-8]
                     0xC9, 0xC3};               // leave / ret
    const JumpTable::Outputs got = JumpTable(code, 1).outputs({0, static_cast<std::uint32_t>(code.size())}, {});
    CB_CHECK_EQ(got.size(), std::size_t{3});
    CB_CHECK((got.at(0x10) == std::vector<Output>{Output::Number, Output::Number, Output::Number}));
    CB_CHECK((got.at(0x20) == std::vector<Output>{Output::Number, Output::Offset, Output::Selector}));
    CB_CHECK((got.at(0x58) == std::vector<Output>{Output::Letters, Output::Letters}));
    // enter 20h, 0 / mov word [bp-0Ah], 1 / lea ax, [bp-14h] / push ax / mov al, [bp+si-14h] / leave / ret: an array, as far as the next local
    const Bytes walked{0xC8, 0x20, 0, 0, 0xC7, 0x46, 0xF6, 1, 0, 0x8D, 0x46, 0xEC, 0x50, 0x8A, 0x42, 0xEC, 0xC9, 0xC3};
    const JumpTable::Outputs array = JumpTable(walked, 1).outputs({0, static_cast<std::uint32_t>(walked.size())}, {});
    CB_CHECK((array.at(0x14) == std::vector<Output>(5, Output::Number)));
});

CB_TEST("verify.win16.the_inputs_aimed_at_what_the_code_tests_are_the_recorded_ones", [] {
    const formats::ne::Module nef = formats::ne::Module::open_file(w16_module());
    std::map<std::uint64_t, core16::SegOff> where;
    const auto places = w16_places();
    for (std::size_t i = 0; i < places.size(); ++i) where[i] = {places[i].first, places[i].second};
    const auto spans = Win16Lane::spans(nef, where);
    for (std::size_t f = 0; f < 6; ++f) {
        const auto& [seg, off] = places[f];
        const std::vector<Vector16> got = win16_directed(nef, seg, spans.at(f).first);
        const ordered_json& want = w16_golden().at("directed").at(w16_name(seg, off));
        CB_CHECK_EQ(got.size(), want.size());
        for (std::size_t i = 0; i < got.size() && i < want.size(); ++i) CB_CHECK(got[i].args == w16_words(want.at(i)));
    }
});

CB_TEST("verify.win16.a_caller_frame_helpers_places_are_read_from_its_c", [] {
    const std::string c = w16_golden().at("frames").at(0).at(0).get<std::string>();
    (void)c;
    const std::string text = "void sub_9_0A62(frame_4,frame_6)\nint2 __far *frame_4;\nint1 __far *frame_6;\n{\n}\n";
    const auto slots = win16_frame_slots(text, "sub_9_0A62");
    CB_CHECK(slots.has_value());
    if (slots) {
        CB_CHECK_EQ(slots->size(), std::size_t(2));
        CB_CHECK_EQ((*slots)[0].first, 4u);
        CB_CHECK_EQ((*slots)[0].second, 2u);
        CB_CHECK_EQ((*slots)[1].first, 6u);
        CB_CHECK_EQ((*slots)[1].second, 1u);
    }
    // a function that takes no frame places, an unknown type, a name that is not the function's
    CB_CHECK(!win16_frame_slots("void f(int a)\n{\n}", "f").has_value());
    CB_CHECK(!win16_frame_slots("void f(frame_4)\n{\n}", "f").has_value());
    CB_CHECK(!win16_frame_slots(text, "other").has_value());
    CB_CHECK(!win16_frame_slots(text, "A62").has_value());
    // the helper's places as the arguments a run is entered with: a far pointer to each, the last parameter deepest
    CB_CHECK(w16_golden().at("frames").at(1).at(2).is_null());
});

CB_TEST("verify.win16.each_exported_function_is_judged_as_recorded", [] {
    Win16World w;
    const Win16Lane lane(w.spec());
    const formats::ne::Module nef = formats::ne::Module::open_file(w16_module());
    std::map<std::uint64_t, core16::SegOff> where;
    const auto places = w16_places();
    for (std::size_t i = 0; i < places.size(); ++i) where[i] = {places[i].first, places[i].second};
    const auto spans = Win16Lane::spans(nef, where);
    std::size_t judged = 0, divergent = 0;
    for (std::size_t f = 0; f < places.size(); ++f) {
        const auto& [seg, off] = places[f];
        for (const char* what : {"self", "other"}) {
            const auto [bseg, boff] = std::string(what) == "self" ? places[f] : places[(f + 1) % places.size()];
            Win16Lane::Item item;
            item.key = Win16Lane::key(seg, off);
            item.segment = seg;
            item.offset = off;
            item.wide = false;
            item.span = spans.at(f).first;
            item.insns = spans.at(f).second;
            item.built_segment = bseg;
            item.built_offset = boff;
            Win16Lane::Context context;
            context.module = w16_module();
            context.dll = w16_module();
            context.order = {{seg, seg}, {bseg, bseg}};
            const Judgement got = lane.judge_function(context, item);
            const ordered_json& want = w16_golden().at("judge").at(item.key + " " + what);
            const std::string name = item.key + " " + what;
            ++judged;
            if (got.verdict == Verdict::Divergent) ++divergent;
            testing::count_check();
            if (std::string(word(got.verdict)) != want.at(0).get<std::string>() || got.reason != want.at(1).get<std::string>() || got.detail != want.at(3).get<std::string>()) {
                testing::record_failure(__FILE__, __LINE__, std::format("{}: the judge said {} / {} / {} but expected {} / {} / {}", name, word(got.verdict), got.reason, got.detail,
                                                                       want.at(0).get<std::string>(), want.at(1).get<std::string>(), want.at(3).get<std::string>()));
            }
            // the limits: all but the coverage exactly, the coverage within ten points (the guessed inputs differ)
            std::vector<std::string> mine, theirs;
            int mine_cov = -1, their_cov = -1;
            for (const std::string& l : got.limits) {
                if (l.starts_with("coverage=")) mine_cov = std::stoi(l.substr(9));
                else mine.push_back(l);
            }
            for (const ordered_json& l : want.at(2)) {
                const std::string text = l.get<std::string>();
                if (text.starts_with("coverage=")) their_cov = std::stoi(text.substr(9));
                else theirs.push_back(text);
            }
            // (low-coverage follows the coverage: it may come or go with it)
            const auto strip = [](std::vector<std::string>& v) { v.erase(std::remove(v.begin(), v.end(), "low-coverage"), v.end()); };
            if (std::abs(mine_cov - their_cov) > 10) {
                testing::count_check();
                testing::record_failure(__FILE__, __LINE__, std::format("{}: coverage {} but expected {}", name, mine_cov, their_cov));
            }
            strip(mine);
            strip(theirs);
            CB_CHECK(mine == theirs);
        }
    }
    CB_CHECK_EQ(judged, std::size_t(60));
    CB_CHECK_EQ(divergent, std::size_t(30));   // every stand-in that does something else is told apart; every function equals itself
});

CB_TEST("verify.win16.the_keys_the_profile_and_the_names_of_segments", [] {
    Win16World w;
    CB_CHECK_EQ(Win16Lane::key(4, 0x15c), "4:015c");
    const Win16Lane lane(w.spec());
    CB_CHECK_EQ(lane.name(), "ne");
    const Profile a = lane.profile({}), b = lane.profile({});
    CB_CHECK_EQ(a.digest, b.digest);
    CB_CHECK_EQ(a.digest.size(), std::size_t(12));
    Win16LaneSpec other = w.spec();
    other.compiler_options = "-ml -ecd -j";
    CB_CHECK(Win16Lane(other).profile({}).digest != a.digest);
    CB_CHECK(!lane.concolic_ready());   // no lifters given: the inputs are guessed
    // a rebuild's code segments are named by the original's they hold; the selector of module segment n is GDT index 300 + n - 1
    const auto own = Win16Lane::named_segments({1, 2});
    CB_CHECK_EQ(own.at(w16::selector(w16::kModuleSlot)), "seg1");
    CB_CHECK_EQ(own.at(w16::selector(w16::kModuleSlot + 1)), "seg2");
    const std::map<std::uint32_t, std::uint32_t> order = {{1, 3}, {2, 3}};
    const auto rebuilt = Win16Lane::named_segments({}, &order);
    CB_CHECK_EQ(rebuilt.at(w16::selector(w16::kModuleSlot)), "seg3");
    CB_CHECK_EQ(rebuilt.size(), std::size_t(2));
});

namespace {

// A module as the lane's compile step would hand it: the exports of LZEXPAND as functions f0 ... of a header and their texts.
std::shared_ptr<decompile::c_text::Module16> fake_module(std::size_t count) {
    auto m = std::make_shared<decompile::c_text::Module16>();
    OrderedMap<std::string, std::string> texts;
    OrderedMap<std::uint64_t, std::string> by_va;
    const auto places = w16_places();
    std::vector<std::string> order;
    for (std::size_t i = 0; i < count; ++i) {
        const std::string name = "f" + std::to_string(i);
        texts[name] = "int " + name + "(void)\n{\n    return " + std::to_string(i) + ";\n}\n";
        by_va[0x1000 + i] = name;
        order.push_back(name);
        m->where[0x1000 + static_cast<std::int64_t>(i)] = {places[i].first, places[i].second};
    }
    m->made = translate::l2::Made::of("lzexpand", "/* header */\n", texts, order, by_va);
    m->wide.insert("f1");
    m->near.insert("f2");
    m->novalue.insert("f3");
    return m;
}

}  // namespace

CB_TEST("verify.win16.prepare_and_build_make_the_functions_the_units_judged", [] {
    Win16World w;
    Win16LaneSpec spec = w.spec();
    int built_with = 0;
    spec.compilable = [](const sfs::path&, const sfs::path&) { return fake_module(5); };
    spec.build_dll = [&](const decompile::c_text::Module16&, const sfs::path&, const std::map<int, Bytes>& images) {
        ++built_with;
        CB_CHECK(images.empty());
        Win16LaneSpec::Rebuilt r;
        r.dll = w16_module();   // (the module itself stands in for the rebuild)
        const auto places = w16_places();
        for (std::size_t i = 0; i < 4; ++i) r.where["f" + std::to_string(i)] = {static_cast<std::uint16_t>(places[i].first), places[i].second};
        r.dropped["f4"] = "the compiler rejected it";
        return r;
    };
    const Win16Lane lane(spec);
    fs::ScopedTempDir work("cb-win16-lane-prepare");
    const std::unique_ptr<Prepared> prepared = lane.prepare(w16_module(), work.path());
    CB_CHECK_EQ(prepared->header, "/* header */\n");
    CB_CHECK_EQ(text::join(prepared->order, " "), "f0 f1 f2 f3 f4");
    const auto places = w16_places();
    CB_CHECK_EQ(prepared->key.at("f1"), Win16Lane::key(places[1].first, places[1].second));
    CB_CHECK_EQ(prepared->all_keys.size(), std::size_t(5));
    CB_CHECK(std::is_sorted(prepared->all_keys.begin(), prepared->all_keys.end()));
    CB_CHECK_EQ(prepared->sig.size(), std::size_t(40));
    CB_CHECK(prepared->texts.at("f0").find("return 0;") != std::string::npos);

    const Built built = lane.build(*prepared, w16_module(), work.path());
    CB_CHECK_EQ(built_with, 1);
    CB_CHECK_EQ(text::join(built.items, " "), "f0 f1 f2 f3");
    CB_CHECK_EQ(built.missing.size(), std::size_t(1));
    CB_CHECK_EQ(built.missing.at("f4"), "the compiler rejected it");
    // the build's judge is the lane's: a function beside itself is equivalent (the far one and a near one; one returning a value, one that returns none)
    const Judgement j = built.judge("f1");
    CB_CHECK(j.verdict == Verdict::Equivalent);
    CB_CHECK(built.judge("f3").verdict == Verdict::Equivalent);
    // the lane needs what makes a module compilable, and what builds it
    CB_CHECK_THROWS_AS(UsageError, (void)Win16Lane(w.spec()).prepare(w16_module(), work.path()));
    Win16LaneSpec no_build = w.spec();
    no_build.compilable = spec.compilable;
    CB_CHECK_THROWS_AS(UsageError, (void)Win16Lane(no_build).build(*prepared, w16_module(), work.path()));
});

CB_TEST("verify.win16.the_pointers_in_the_data_are_the_rebuilds", [] {
    // LZEXPAND's data segment as a rebuild gets it: each pointer to a function that was built names it where the build put it, one to anything else
    // keeps its offset, and all other bytes are the file's
    const formats::ne::Module nef = formats::ne::Module::open_file(w16_module());
    const unsigned data = nef.header().autodata_segment;
    const formats::ne::Segment s = nef.segments()[data - 1];
    const auto pointers = nef.internal_places(s);
    std::map<core16::SegOff, build::functions::SegmentOffset> built;
    for (const auto& p : pointers)
        if (p.segment != data && p.offset != 0) built[{p.segment, p.offset}] = {7, p.offset + 0x100};
    const std::map<std::uint32_t, std::uint32_t> order = {{7, 1}};
    const Bytes got = Win16Lane::rebuilt_data(nef, built, order, 9);
    CB_CHECK_EQ(got.size(), static_cast<std::size_t>(s.length));
    const auto word = [&](std::size_t at) { return static_cast<std::uint32_t>(got[at] | got[at + 1] << 8); };
    std::set<std::size_t> written;
    for (const auto& p : pointers) {
        for (std::size_t k = 0; k < (p.source == 5 ? 2u : 4u); ++k) written.insert(p.site + k);
        const bool function = built.contains({p.segment, p.offset});
        CB_CHECK_EQ(word(p.site), function ? p.offset + 0x100 : p.offset);
        if (p.source != 5 && function) CB_CHECK_EQ(word(p.site + 2), std::uint32_t{w16::selector(w16::kModuleSlot + 6)});
        if (p.source != 5 && p.segment == data) CB_CHECK_EQ(word(p.site + 2), std::uint32_t{w16::selector(w16::kModuleSlot + 8)});
    }
    for (std::size_t i = 0; i < got.size(); ++i)
        if (!written.contains(i) && got[i] != nef.data()[s.file_offset + i]) CB_CHECK_EQ(i, std::size_t(0));
});

CB_TEST("verify.win16.code_segments_the_c_still_reads_are_given_to_the_build", [] {
    const formats::ne::Module nef = formats::ne::Module::open_file(w16_module());
    auto m = fake_module(3);
    decompile::c_text::CodeSegmentReport left;
    left.read = 4;
    left.left = {"an offset from a register"};
    decompile::c_text::CodeSegmentReport clean;
    clean.read = 2;
    clean.named = 2;
    m->code_reads[2] = left;
    m->code_reads[4] = clean;
    m->code_reads[99] = left;   // a segment the module has not
    const auto images = Win16Lane::code_images(*m, nef);
    CB_CHECK_EQ(images.size(), std::size_t(1));
    const formats::ne::Segment s = nef.segments()[1];
    CB_CHECK_EQ(images.at(2).size(), static_cast<std::size_t>(s.length));
    CB_CHECK(images.at(2)[0] == nef.data()[s.file_offset]);
});

namespace {

// LZEXPAND with other code at 4:013A, as a program or as the library it is; beside it another, standing in for its rebuild.
struct Patched16 {
    Win16World w;
    bool program = false;
    std::uint8_t import_at_19c = 0;   // KERNEL's function the relocation at 4:19C names, when it is to be another

    sfs::path module_of(const std::string& label, const Bytes& code) const {
        Bytes bytes = fs::read_file(w16_module());
        const std::size_t at = formats::ne::Module::open(bytes).segments()[3].file_offset + 0x13A;
        std::copy(code.begin(), code.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at));
        if (program) {
            const std::size_t header = bytes[0x3C] | bytes[0x3D] << 8;
            bytes[header + 0x0D] &= 0x7F;   // (the flag of a library)
        }
        if (import_at_19c != 0) {
            const formats::ne::Segment s = formats::ne::Module::open(bytes).segments()[3];
            constexpr std::size_t kCount = 2, kRecord = 8;
            const std::size_t table = s.file_offset + s.length;
            for (std::size_t record = table + kCount; record < table + kCount + kRecord * bytes[table]; record += kRecord)
                if (bytes[record + 2] == 0x9C && bytes[record + 3] == 1) bytes[record + 6] = import_at_19c;
        }
        const sfs::path file = w.dir.path() / label / "lz.dll";
        fs::write_file(file, bytes);
        return file;
    }
    Judgement judged(const Bytes& original, const Bytes& ours, const Bytes& data = {}) {
        Win16Lane::Item item;
        item.key = Win16Lane::key(4, 0x13A);
        item.segment = item.built_segment = 4;
        item.offset = item.built_offset = 0x13A;
        item.wide = false;
        item.span = {0x13A, 0x13A + static_cast<std::uint32_t>(original.size())};
        item.insns = 4;
        Win16Lane::Context context;
        context.module = module_of("original", original);
        context.dll = module_of("ours", ours);
        context.order = {{4, 4}};
        context.data_image = data;
        const auto places = std::make_shared<Win16Lane::Places>();
        places->original[{4, 0x13A}] = places->rebuilt[{4, 0x13A}] = item.key;
        places->rebuilt[{4, 0x13A + static_cast<std::uint32_t>(ours.size())}] = "the next";
        context.places = places;
        return Win16Lane(w.spec()).judge_function(context, item);
    }
};

}  // namespace

CB_TEST("verify.win16.an_original_cut_off_gets_the_steps_its_rebuild_would_get", [] {
    Patched16 p;
    // mov bx, sp / mov cx, ss:[bx+4] / and cx, 1F40h / jcxz (the mov) / nop / nop / loop / mov ax, 1 / retf: with -1 it is 24000 steps, 4000 past the limit, and with one nop
    // 16000; with 0 it returns at once
    const auto turns = [](int nops, std::uint8_t result) {
        Bytes code{0x8B, 0xDC, 0x36, 0x8B, 0x4F, 4, 0x81, 0xE1, 0x40, 0x1F, 0xE3, static_cast<std::uint8_t>(nops + 2)};
        for (int i = 0; i < nops; ++i) code.push_back(0x90);
        for (const int b : {0xE2, 0xFE - nops, 0xB8, static_cast<int>(result), 0, 0xCB}) code.push_back(static_cast<std::uint8_t>(b));
        return code;
    };
    CB_CHECK(p.judged(turns(2, 1), turns(1, 1)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(turns(2, 1), turns(1, 2)).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(turns(1, 1), turns(2, 1)).verdict == Verdict::Equivalent);
    // (and C so slow that it is still going when its time is up, 248000 steps to the original's 24000, is no other C)
    CB_CHECK(p.judged(turns(2, 1), turns(30, 1)).verdict != Verdict::Divergent);
    CB_CHECK(p.judged(turns(2, 1), turns(30, 2)).verdict == Verdict::Divergent);   // (its result is another with 0)
    // jmp $: one that never ends beside one that returns at once
    CB_CHECK(p.judged({0xEB, 0xFE}, {0xB8, 1, 0, 0xCB}).verdict == Verdict::Divergent);
});

CB_TEST("verify.win16.a_program_has_its_stack_in_its_data_segment", [] {
    // enter n, 0 / lea bx, [bp-n] / mov word [bx], 1234h / mov ax, [bp-n] / leave / retf: written through DS, read through SS
    const auto local = [](std::uint8_t n, std::uint8_t low = 0x34) {
        const std::uint8_t at = static_cast<std::uint8_t>(-n);
        return Bytes{0xC8, n, 0, 0, 0x8D, 0x5E, at, 0xC7, 0x07, low, 0x12, 0x8B, 0x46, at, 0xC9, 0xCB};
    };
    Patched16 p;
    p.program = true;
    CB_CHECK(p.judged(local(2), local(6)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(local(2), local(6, 0x35)).verdict == Verdict::Divergent);
    p.program = false;   // (a library's stack is its caller's)
    CB_CHECK(p.judged(local(2), local(6)).verdict != Verdict::Equivalent);
});

CB_TEST("verify.win16.a_pointer_of_the_data_copied_byte_by_byte_is_no_difference", [] {
    Patched16 p;
    const formats::ne::Module nef = formats::ne::Module::open_file(w16_module());
    const formats::ne::Segment data = nef.segments()[nef.header().autodata_segment - 1u];
    Bytes ours(nef.data().begin() + static_cast<std::ptrdiff_t>(data.file_offset), nef.data().begin() + static_cast<std::ptrdiff_t>(data.file_offset + data.length));
    CB_CHECK(ours.size() > 0x20);
    ours[0x11] ^= 0x40;   // (a byte of a pointer: elsewhere in the rebuild)
    // mov al, [11h] / add al, n / mov [200h], al / xor ax, ax / retf
    const auto copies = [](std::uint8_t n) { return Bytes{0xA0, 0x11, 0, 0x04, n, 0xA2, 0, 2, 0x33, 0xC0, 0xCB}; };
    CB_CHECK(p.judged(copies(1), copies(1), ours).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(copies(1), copies(2), ours).verdict == Verdict::Divergent);
    // enter 2, 0 / mov al, [11h] / out 21h, al / mov al, n / out 21h, al / mov al, [bp-2] (or 7) / out 21h, al / xor ax, ax / leave / retf: the pointer and then what
    // nothing gave, in one run: nothing can be said of it, but a number of its own between them is compared
    const auto both = [](std::uint8_t n, bool local) {
        Bytes code{0xC8, 2, 0, 0, 0xA0, 0x11, 0, 0xE6, 0x21, 0xB0, n, 0xE6, 0x21};
        for (const int b : local ? std::vector<int>{0x8A, 0x46, 0xFE} : std::vector<int>{0xB0, 7}) code.push_back(static_cast<std::uint8_t>(b));
        for (const int b : {0xE6, 0x21, 0x33, 0xC0, 0xC9, 0xCB}) code.push_back(static_cast<std::uint8_t>(b));
        return code;
    };
    const Judgement two = p.judged(both(1, true), both(1, false), ours);
    CB_CHECK(two.verdict != Verdict::Divergent && two.verdict != Verdict::Equivalent);
    CB_CHECK(p.judged(both(1, true), both(2, false), ours).verdict == Verdict::Divergent);
});

CB_TEST("verify.win16.an_input_on_which_the_original_follows_its_stack_is_left_out", [] {
    Patched16 p;
    // enter 2, 0 / mov ax, [bp-2] / leave / retf returns what nothing gave: nothing can be said of a rebuild that returns 1
    const Bytes unset{0xC8, 2, 0, 0, 0x8B, 0x46, 0xFE, 0xC9, 0xCB}, one{0xB8, 1, 0, 0xCB}, faults{0x33, 0xC0, 0xF7, 0xF0, 0xCB};
    const Judgement open = p.judged(unset, one);
    CB_CHECK(open.verdict != Verdict::Divergent && open.verdict != Verdict::Equivalent);
    CB_CHECK(std::ranges::any_of(open.limits, [](const std::string& l) { return l.starts_with(kWin16LeftOutInputs); }));
    CB_CHECK(p.judged(unset, faults).verdict == Verdict::Divergent);   // (it differs before the result: it does not come back)
    CB_CHECK(p.judged(one, unset).verdict == Verdict::Divergent);      // (the original's result does not come from there)
    // enter 2, 0 / mov ax, [bp-2] / mov word [200h], n / leave / retf: what it returns does not excuse what it writes
    const auto writes = [](std::uint8_t n) { return Bytes{0xC8, 2, 0, 0, 0x8B, 0x46, 0xFE, 0xC7, 0x06, 0, 2, n, 0, 0xC9, 0xCB}; };
    const Bytes wrong{0xC7, 0x06, 0, 2, 6, 0, 0xB8, 1, 0, 0xCB};
    CB_CHECK(p.judged(writes(5), writes(6)).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(writes(5), wrong).verdict == Verdict::Divergent);
    // mov ah, 1 / ret with AL from the local: a byte of the result that is given is compared
    const auto half = [](std::uint8_t high) { return Bytes{0xC8, 2, 0, 0, 0x8A, 0x46, 0xFE, 0xB4, high, 0xC9, 0xCB}; };
    CB_CHECK(p.judged(half(1), {0xB8, 7, 2, 0xCB}).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(half(1), {0xB8, 7, 1, 0xCB}).verdict != Verdict::Divergent);
});

CB_TEST("verify.win16.an_input_on_which_the_original_loads_no_selector_is_left_out", [] {
    Patched16 p;
    // mov al, n / out 21h, al / mov ax, 1234h / mov es, ax / mov ax, 1 / retf, and without the two that load ES
    const auto loads = [](std::uint8_t sent, bool loaded) {
        Bytes code{0xB0, sent, 0xE6, 0x21};
        if (loaded)
            for (const int b : {0xB8, 0x34, 0x12, 0x8E, 0xC0}) code.push_back(static_cast<std::uint8_t>(b));
        for (const int b : {0xB8, 1, 0, 0xCB}) code.push_back(static_cast<std::uint8_t>(b));
        return code;
    };
    const Judgement open = p.judged(loads(1, true), loads(1, false));
    CB_CHECK(open.verdict != Verdict::Divergent && open.verdict != Verdict::Equivalent);   // (no input is left)
    CB_CHECK(std::ranges::any_of(open.limits, [](const std::string& l) { return l.starts_with(kWin16LeftOutInputs); }));
    CB_CHECK(p.judged(loads(1, true), loads(2, false)).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(loads(1, false), loads(1, true)).verdict == Verdict::Divergent);
});

CB_TEST("verify.win16.the_record_a_call_is_handed_is_compared", [] {
    // enter n, 0 / mov word [bp-n], low / mov word [bp-n+2], high / lea ax, [bp-n] / push ss / push ax / push 0 / jmp on / call KERNEL.85
    // (the module has a call at 19Bh) / mov ax, 0 / leave / retf
    // (or with enter 0, 0 / push ds / sub sp, n-2 before it; or with mov word [bp-n+2], ds for the second word)
    enum class Ds { Nowhere, Saved, InRecord };
    const auto hands = [](std::uint8_t n, std::uint8_t low, std::uint8_t high, Ds ds = Ds::Nowhere) {
        const std::uint8_t at = static_cast<std::uint8_t>(-n), second = static_cast<std::uint8_t>(at + 2);
        Bytes code = ds == Ds::Saved ? Bytes{0xC8, 0, 0, 0, 0x1E, 0x83, 0xEC, static_cast<std::uint8_t>(n - 2)} : Bytes{0xC8, n, 0, 0};
        const Bytes stores = ds == Ds::InRecord ? Bytes{0xC7, 0x46, at, low, 0, 0x8C, 0x5E, second} : Bytes{0xC7, 0x46, at, low, 0, 0xC7, 0x46, second, high, 0}, hand{0x8D, 0x46, at, 0x16, 0x50, 0x6A, 0, 0xE9};
        code.insert(code.end(), stores.begin(), stores.end());
        code.insert(code.end(), hand.begin(), hand.end());
        constexpr std::size_t kCall = 0x19B - 0x13A;
        const std::size_t over = kCall - (code.size() + 2);
        code.push_back(static_cast<std::uint8_t>(over));
        code.push_back(0);
        code.resize(kCall, 0x90);
        for (const int b : {0x9A, 0xFF, 0xFF, 0, 0, 0xB8, 0, 0, 0xC9, 0xCB}) code.push_back(static_cast<std::uint8_t>(b));
        return code;
    };
    Patched16 p;
    p.import_at_19c = 85;
    CB_CHECK(p.judged(hands(4, 1, 2), hands(4, 1, 2)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(hands(4, 1, 2), hands(8, 1, 2)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(hands(4, 1, 2), hands(4, 3, 2)).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(hands(6, 1, 2, Ds::Saved), hands(8, 1, 2)).verdict == Verdict::Equivalent);   // (the DS right above it is no part of it)
    CB_CHECK(p.judged(hands(6, 1, 2, Ds::Saved), hands(8, 1, 3)).verdict == Verdict::Divergent);
    // (and the DS of a far pointer the record ends with is: it reaches to BP)
    CB_CHECK(p.judged(hands(4, 1, 0, Ds::InRecord), hands(8, 1, 0, Ds::InRecord)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(hands(4, 1, 0, Ds::InRecord), hands(4, 1, 3)).verdict == Verdict::Divergent);
    const Judgement second = p.judged(hands(4, 1, 2), hands(8, 1, 3));
    CB_CHECK(second.verdict == Verdict::Divergent);
    CB_CHECK(second.detail.find("another record") != std::string::npos);
});

CB_TEST("verify.win16.a_result_nobody_set_is_none_and_a_byte_is_a_byte", [] {
    Patched16 p;
    // mov word [200h], n, and then: nothing / mov ax, 0 / mov al, n / mov ax, n / retf
    const auto writes = [](std::uint8_t n, const Bytes& then) {
        Bytes code{0xC7, 0x06, 0, 2, n, 0};
        code.insert(code.end(), then.begin(), then.end());
        code.push_back(0xCB);
        return code;
    };
    const Bytes none, zero{0xB8, 0, 0}, byte{0xB0, 3}, three{0xB8, 3, 0}, high{0xB8, 3, 1}, four{0xB8, 4, 0};
    CB_CHECK(p.judged(writes(5, none), writes(5, zero)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(writes(5, none), writes(6, zero)).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(writes(5, zero), writes(5, none)).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(writes(5, byte), writes(5, three)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(writes(5, byte), writes(5, high)).verdict == Verdict::Equivalent);
    CB_CHECK(p.judged(writes(5, byte), writes(5, four)).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(writes(5, three), writes(5, high)).verdict == Verdict::Divergent);
});

CB_TEST("verify.win16.the_upper_half_of_a_double_is_compared", [] {
    Patched16 p;
    // fld1 (/ fadd st, st) / fstp qword [200h] / xor ax, ax / retf: the low half of 1.0 and of 2.0 is 0
    const Bytes one{0xD9, 0xE8, 0xDD, 0x1E, 0, 2, 0x33, 0xC0, 0xCB}, two{0xD9, 0xE8, 0xD8, 0xC0, 0xDD, 0x1E, 0, 2, 0x33, 0xC0, 0xCB};
    // mov dword [200h], 0 / mov dword [204h], 3FF00000h: 1.0 as two numbers
    const Bytes halves{0x66, 0xC7, 0x06, 0, 2, 0, 0, 0, 0, 0x66, 0xC7, 0x06, 4, 2, 0, 0, 0xF0, 0x3F, 0x33, 0xC0, 0xCB};
    CB_CHECK(p.judged(one, two).verdict == Verdict::Divergent);
    CB_CHECK(p.judged(one, halves).verdict == Verdict::Equivalent);
});
