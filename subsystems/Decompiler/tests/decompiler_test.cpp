// Tests of decompile/decompiler.hpp. The native program is stood in for by cb_fake_decompiler.exe (decompile/fake_decompiler_main.cpp), which
// reads the description as the real one does and writes the blocks, notes and bodies the real one writes -- and, when told to, dies on a
// function, fails on one, or writes the notes. The L2 library is stood in for by a function that answers as the real one does (a text and the
// facts it found; a decline; an error). What is asked of the rest of CodeBreaker (`Environment`) is answered with nothing.
//
// What the tests cover: the blocks and notes of the program's output; the facts as the library takes them and what it leaves in them; a run
// (kept by what it was made from, made again only for the functions a changed description touches, in chunks of 64, resumed after a death,
// the environment it is given); a function's C from its L2 document (written, declined, an error that is not a decline); what a 16-bit
// function's L2 document says (placeholders, calls, arguments); a DOS program and a NES cartridge made C through the whole path, and the
// command. The 16-bit and 32-bit lanes are proved against the product (the six modules of the report in the commit message).
//
// Notes: the `timeout=` of the runs is gone (the process API has one for a run that needs it; nothing here did);
// a note of the program's that is not well formed is a FormatError;
// the asm-blocks pass is run through asm_blocks::place with its own decoder; a function
// that dies with the governor's note and no block written before it is skipped.
#include "decompile/decompiler.hpp"
#include "formats/deflate.hpp"
#include "knowledge/reads.hpp"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>

#include "platforms/converted.hpp"
#include "base/corpus.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "decompile/decompiler_internal.hpp"
#include "l2/l2.hpp"


namespace dc = cb::decompile::decompiler;
namespace dsc = cb::decompile::describe;
namespace ct = cb::decompile::c_text;
namespace nl = cb::translate::native_l2;
namespace stdfs = std::filesystem;
using cb::Json;
using std::string;
using std::vector;

namespace {

// ---- the L2 library, stood in for ---------------------------------------------------------------------------------------------

// A document that stands for a function; its name says what the library does with it.
string dt_document(const string& name, int params = 0) {
    Json doc = Json::parse(R"({"node":"MethodDecl","kind":"function","ret":{"kind":"i16"},"params":[],"body":[]})");
    doc["name"] = name;
    doc["origin"] = Json{{"module", "m.dll"}, {"segment", 1}, {"offset", 0}};
    for (int i = 0; i < params; ++i)
        doc["params"].push_back(Json{{"node", "Param"}, {"sym", Json{{"kind", "param"}, {"name", "a" + std::to_string(i + 1)}}},
                                     {"type", Json{{"kind", i == 1 ? "i32" : "i16"}}}});
    return doc.dump();
}

// A function's text (its name says what is done with it: declined, keyerror, broken; any other is written `int name(void) { }`,
// its facts left as one such function's), and a type's text: an i32 is int4, a pointer `char __far *`,
// the rest int2.
struct DtTyped final : nl::StandIn {
    string function(const Json& doc, const cb::translate::ctree::Given* given, cb::translate::ctree::Left* left) const override;
    string type_text(const Json& type, std::string_view name, bool) const override {
        const string kind = type.is_object() ? type.value("kind", "") : "";
        const string base = kind == "i32" ? "int4" : kind == "ptr" ? "char __far *" : "int2";
        return base + " " + string(name);
    }
};
string DtTyped::function(const Json& doc, const cb::translate::ctree::Given*, cb::translate::ctree::Left* left) const {
    const string n = doc.value("name", "");
    if (n == "declined") throw nl::Declined("no");
    if (n == "keyerror") throw nl::LibraryError(string(nl::fault::missing), "k");
    if (n == "broken") throw nl::LibraryError(string(nl::fault::out_of_range), "i");
    if (left != nullptr) {
        left->declared = "int " + n + "(void)";
        left->registers = "ecx";
        left->structs_used = {"struct_1"};
        left->novalue = true;
        left->interrupts = {{0x21, {"ax", "bx"}}};
    }
    return "int " + n + "(void) { }";
}

nl::Library& dt_library() {
    static nl::Library lib(std::make_shared<DtTyped>());
    return lib;
}

class Nothing final : public dc::Environment {
public:
    dsc::Knowledge& knowledge() override { return knowledge_; }
    const nl::Library& library() override { return dt_library(); }
    std::map<string, string> import_dlls(const stdfs::path&) override { return {}; }
    std::optional<std::uint32_t> argument_bytes(std::string_view, std::string_view) override { return std::nullopt; }
    std::optional<std::vector<cb::decompile::struct_text::Structure>> recover_structures(const stdfs::path&) override { return std::nullopt; }
    dsc::PowerPcFacts powerpc_facts(const stdfs::path&) override { return {}; }
    vector<dc::Va> powerpc_functions(const stdfs::path&) override { return {}; }
    // what a test says a real-mode program has of its compiler's library (none by default)
    std::function<std::map<dc::Va, dc::LibraryFunction>(std::span<const dc::Va>)> dos_library_of;
    // what its answers are made from (none by default: a finished source is then not saved), and the pieces of a knowledge base
    std::optional<string> made_from;
    std::map<string, string> pieces;
    std::optional<string> answers_from(const stdfs::path&) override { return made_from; }
    string digest(const cb::knowledge::Read& read) override { return pieces[read.text()]; }
    std::map<dc::Va, dc::LibraryFunction> dos_library(const cb::formats::dos::Program&, std::span<const dc::Va> starts) override {
        return dos_library_of ? dos_library_of(starts) : std::map<dc::Va, dc::LibraryFunction>{};
    }

private:
    dsc::NoKnowledge knowledge_;
};

stdfs::path dt_fake_program() {
    return cb::fs::executable_path().parent_path() / "cb_fake_decompiler.exe";
}

// A folder, a context over it, a decompiler over that.
struct Fixture {
    cb::fs::ScopedTempDir dir{"cb-decompiler-test"};
    cb::base::cache::Cache cache;
    Nothing environment;
    dc::Decompiler decompiler;
    stdfs::path description;
    stdfs::path log;

    static cb::base::cache::Config cache_config(const stdfs::path& root) {
        cb::base::cache::Config c;
        c.state_dir = root / "cache";
        c.shared_dir = root / "shared";
        return c;
    }
    static dc::Context context(const stdfs::path& root, cb::base::cache::Cache& cache, Nothing& environment, const dc::Policy& policy,
                               const string& threads) {
        dc::Context c;
        c.settings.checkout = stdfs::path(CB_SOURCE_DIR).parent_path();
        c.settings.program = dt_fake_program();
        c.settings.languages = root / "languages";
        stdfs::create_directories(c.settings.languages);
        cb::fs::write_text(c.settings.languages / "x86.ldefs", "languages");
        c.settings.struct_recovery = "all";
        c.settings.threads = threads;
        c.policy = policy;
        c.cache = &cache;
        c.environment = &environment;
        c.limits.workers.workers = 2;
        c.limits.min_free_gb = 0.0;
        c.limits.slot_dir = root / "slots";
        c.scratch = root / "scratch";
        return c;
    }

    explicit Fixture(const dc::Policy& policy = {}, const string& threads = {})
        : cache(cache_config(dir.path())), decompiler(context(dir.path(), cache, environment, policy, threads)) {
        description = dir.path() / "description.txt";
        log = dir.path() / "fake.log";
        cb::fs::write_text(log, "");
        cb::fs::set_env("FAKE_DECOMPILER_LOG", cb::fs::to_text(log));
    }
    ~Fixture() {
        for (const char* name : {"FAKE_DECOMPILER_LOG", "FAKE_DECOMPILER_DIE", "FAKE_DECOMPILER_NOTES", "FAKE_DECOMPILER_L2", "FAKE_DECOMPILER_FAIL", "FAKE_DECOMPILER_CALLS"})
            cb::fs::set_env(name, std::nullopt);
    }

    // The description of functions: `F <hex> <name> -1 <extra>` each, and an import and a call-through-pointer line.
    void describe(const vector<std::pair<dc::Va, string>>& functions, const string& extra = "") {
        string text = "arch\tx86:LE:32:default:windows\nX\t7f000000\tImported\t-1\n";
        for (const auto& [va, name] : functions) text += "F\t" + cb::decompile::decompiler::internal::hex(va) + "\t" + name + "\t-1" + extra + "\n";
        cb::fs::write_text(description, text);
    }
    vector<string> runs() const {
        vector<string> out;
        const string content = cb::fs::read_text(log);
        for (const std::string_view line : cb::text::lines(content)) out.emplace_back(line);
        return out;
    }
};

bool dt_has(const string& text, const string& part) { return text.find(part) != string::npos; }

string dt_names(const vector<string>& v) { return cb::text::join(v, ","); }

// ---- the blocks ---------------------------------------------------------------------------------------------------------------------

CB_TEST("decompile.decompiler.process_megabytes", [] {
    CB_CHECK_EQ(dc::process_megabytes(0.5), 64);     // an old computer: room for a second process
    CB_CHECK_EQ(dc::process_megabytes(4), 512);
    CB_CHECK_EQ(dc::process_megabytes(32), dc::kProcessMegabytes);
    CB_CHECK_EQ(dc::process_megabytes(-1), dc::kProcessMegabytes);
});

CB_TEST("decompile.decompiler.scan_blocks", [] {
    const string out =
        "/*@@ alpha 401000 */\nint alpha(void)\n{\n}\n"
        "/*@@ beta 401010 */\nint beta(void)\n{\n}\n"
        "/*@@ not a block */\n"                 // (not a header: it stays part of beta)
        "/*@@ gamma 4010x0 */\ntext\n"           // (nor is this: not hexadecimal)
        "/*@@ delta ff */\nlast";
    const vector<dc::Block> blocks = dc::scan_blocks(out);
    CB_CHECK_EQ(blocks.size(), std::size_t{3});
    CB_CHECK_EQ(blocks[0].name, "alpha");
    CB_CHECK_EQ(blocks[0].va, 0x401000);
    CB_CHECK_EQ(out.substr(blocks[0].body, blocks[0].end - blocks[0].body), "int alpha(void)\n{\n}\n");
    CB_CHECK_EQ(blocks[1].name, "beta");
    // (any line that starts `/*@@ ` ends the block before it, whether or not it is a header itself: its text belongs to no block)
    CB_CHECK_EQ(out.substr(blocks[1].body, blocks[1].end - blocks[1].body), "int beta(void)\n{\n}\n");
    CB_CHECK_EQ(blocks[2].name, "delta");
    CB_CHECK_EQ(blocks[2].va, 0xff);
    CB_CHECK_EQ(blocks[2].end, out.size());
    CB_CHECK(dc::scan_blocks("").empty());
    CB_CHECK(dc::scan_blocks("/*@@ cut 10 */").empty());   // (a header the output ends in has no body: the program was cut off)
});

// ---- the notes ----------------------------------------------------------------------------------------------------------------------

CB_TEST("decompile.decompiler.split_notes", [] {
    cb::Arena arena;
    const string doc = dt_document("f");
    const dc::Split s = dc::split_notes(arena,
                                        "/*@G 401000 4 4 */\n/*@G 402000 2 */\n/*@P pv 4 */\n/*@P pv 2 */\n/*@S struct_1 8 0:4:int4 4:4:char* */\n/*@L2 " + doc + " */\nint f(void)\n{\n}\n");
    CB_CHECK_EQ(s.text, "int f(void)\n{\n}\n");
    CB_CHECK_EQ(s.notes.globals.size(), std::size_t{2});
    CB_CHECK_EQ(s.notes.globals[0].address, 0x401000);
    CB_CHECK_EQ(s.notes.globals[0].bytes, 4);
    CB_CHECK_EQ(s.notes.globals[0].elem, 4);
    CB_CHECK_EQ(s.notes.globals[1].elem, 0);   // (no width given for what it points at)
    CB_CHECK_EQ(s.notes.pointers.size(), std::size_t{1});
    CB_CHECK_EQ(s.notes.pointers.at("pv"), 4);   // (the first says: a later one does not change it)
    CB_CHECK_EQ(s.notes.structs.size(), std::size_t{1});
    CB_CHECK_EQ(s.notes.structs[0].name, "struct_1");
    CB_CHECK_EQ(s.notes.structs[0].bytes, 8);
    CB_CHECK_EQ(s.notes.structs[0].fields.size(), std::size_t{2});
    CB_CHECK_EQ(s.notes.structs[0].fields[1].offset, 4);
    CB_CHECK_EQ(s.notes.structs[0].fields[1].type, "char*");
    CB_CHECK(s.notes.l2 != nullptr);
    CB_CHECK(!s.notes.l2_exact_json);
    CB_CHECK_EQ(cb::translate::l2::to_json(*s.notes.l2).at("name").get<string>(), "f");

    // a place in the upper half of the 64-bit addresses is no global of the program: the function is kept, and the globals beside it
    const dc::Split far_away = dc::split_notes(arena, "/*@G 9024848b48fffffc 8 */\n/*@G 401000 4 */\nint h(void)\n{\n}\n");
    CB_CHECK_EQ(far_away.text, "int h(void)\n{\n}\n");
    CB_CHECK_EQ(far_away.notes.globals.size(), std::size_t{1});
    CB_CHECK_EQ(far_away.notes.globals[0].address, 0x401000);

    // nothing before the C: the text is as it was; notes are only on the lines before it
    const dc::Split plain = dc::split_notes(arena, "int g(void)\n{\n  /*@G 1 2 3 */\n}\n");
    CB_CHECK_EQ(plain.text, "int g(void)\n{\n  /*@G 1 2 3 */\n}\n");
    CB_CHECK(plain.notes.globals.empty());
    CB_CHECK_EQ(dc::split_notes(arena, "/*@G 401000 4 4 */\n").text, "");
    CB_CHECK_EQ(dc::split_notes(arena, "/*@G 401000 4 4 */").text, "");

    // a document with an integer of 2^63 or more is kept as the program wrote it
    string big = dt_document("f");
    big.insert(big.size() - 1, R"(,"extra":18446744073709551615)");
    const dc::Split exact = dc::split_notes(arena, "/*@L2 " + big + " */\nx");
    CB_CHECK(exact.notes.l2_exact_json.has_value());
    CB_CHECK(dt_has(*exact.notes.l2_exact_json, "18446744073709551615"));

    // damaged notes are format errors
    CB_CHECK_THROWS_AS(cb::FormatError, dc::split_notes(arena, "/*@S struct_1 8 0-4-int4 */\nx"));
    CB_CHECK_THROWS_AS(cb::FormatError, dc::split_notes(arena, "/*@G zz 4 4 */\nx"));
    CB_CHECK_THROWS_AS(cb::FormatError, dc::split_notes(arena, "/*@G 401000 */\nx"));
    CB_CHECK_THROWS_AS(cb::ParseError, dc::split_notes(arena, "/*@L2 {not json */\nx"));
});

// ---- the facts the back end is given, and what it leaves in them --------------------------------------------------------------------

CB_TEST("decompile.decompiler.given_of", [] {
    namespace tc = cb::translate::ctree;
    ct::ModuleFacts flat;
    flat.path = ct::ModuleFacts::Path::Flat32;
    flat.functions = {"b", "a"};
    flat.struct_sizes = {{"struct_1", 8}};
    flat.takes = {{"f", 2}};
    cb::decompile::struct_text::PlannedParam planned;
    planned.structure = "struct_1";
    planned.fields = {{4, {"int4", 4}}, {0, {"char", 1}}};
    flat.struct_fields = std::map<string, cb::decompile::struct_text::PlannedParam>{{"a1", planned}};
    flat.plans.insert_or_assign("frame", R"({"a":1})");
    tc::Given g = ct::given_of(flat);
    CB_CHECK(g.lane == tc::Lane::flat32);
    CB_CHECK(g.functions == &flat.functions);
    CB_CHECK(g.takes == &flat.takes);
    CB_CHECK_EQ(g.struct_fields->at("a1").fields.at(4).type, "int4");
    CB_CHECK_EQ(*g.plans->find("frame"), R"({"a":1})");   // (the plans the module carries are given back to the back end)
    // the module-wide parts shared: those are given
    auto shared = std::make_shared<ct::FlatShared>();
    shared->functions = {"g"};
    flat.shared = shared;
    g = ct::given_of(flat);
    CB_CHECK(g.functions == &shared->functions);
    CB_CHECK(g.struct_sizes == &flat.struct_sizes);

    ct::ModuleFacts win16;
    win16.path = ct::ModuleFacts::Path::Win16;
    win16.distance = "far";
    win16.selector = 0x1000;
    win16.have_code = true;
    win16.widths_far = {{"a1", 4}};
    win16.loads = {6, 4};
    win16.selector_values = {{0x2000, {"KERNEL_91", dsc::SelectorUse::Offset}}};
    g = ct::given_of(win16);
    CB_CHECK(g.lane == tc::Lane::win16);
    CB_CHECK_EQ(*g.distance, "far");
    CB_CHECK(!g.model);
    CB_CHECK_EQ(*g.selector, 0x1000);
    CB_CHECK(g.have_widths && g.widths_far.at("a1") == 4);
    CB_CHECK_EQ(g.selector_values.at(0x2000).second, "offset");
    win16.have_code = false;
    CB_CHECK(!ct::given_of(win16).have_widths);

    ct::ModuleFacts ppc;
    ppc.path = ct::ModuleFacts::Path::PowerPc;
    ppc.functions = {"main"};
    ppc.plans.insert_or_assign("frame", "{}");
    g = ct::given_of(ppc);
    CB_CHECK(g.lane == tc::Lane::powerpc && g.functions == &ppc.functions);
    CB_CHECK(g.plans == nullptr);   // (and no plans: the path has none)
});

CB_TEST("decompile.decompiler.apply_left", [] {
    namespace tc = cb::translate::ctree;
    tc::Left left;
    left.declared = "int f(int a1)";
    left.registers = "edx";
    left.structs_used = {"struct_2", "struct_1"};
    left.novalue = true;
    left.interrupts = {{33, {"ax", "bx"}}, {16, {}}};
    left.selector_decls = {"extern char x;"};
    left.selector_shared["struct_1"]["f"] = {{0, "int2"}, {2, "int4"}};
    left.selector_imports["KERNEL_91"] = "segment";
    left.names = tc::NamesUsed{{"g"}, {}, {{"i", "00401000"}}, {1}, true};
    tc::HeadingFacts h;
    h.params = tc::HeadingFacts::Params{"int a1", {{"a1", "int"}}};
    h.declaration = "int f();";
    left.heading = h;
    left.plans.insert_or_assign("frame", R"({"x":{"$d":[[1,2]]}})");
    ct::ModuleFacts m;
    m.selector_decls = {"old"};   // (the back end says this function's declarations afresh)
    m.structs_used = {"old"};
    m.plans.insert_or_assign("segment_values", "{}");
    ct::apply_left(m, std::move(left));
    CB_CHECK_EQ(*m.declared, "int f(int a1)");
    CB_CHECK_EQ(*m.registers, "edx");
    CB_CHECK(m.structs_used == (std::set<string>{"struct_1", "struct_2"}));
    CB_CHECK(m.novalue);
    CB_CHECK_EQ(m.interrupts.size(), std::size_t{2});
    CB_CHECK_EQ(dt_names(m.interrupts.rbegin()->registers), "ax,bx");
    CB_CHECK_EQ(dt_names(m.selector_decls), "extern char x;");
    CB_CHECK_EQ(m.selector_shared.at("struct_1").at("f").at(2), "int4");
    CB_CHECK_EQ(m.selector_imports.at("KERNEL_91"), "segment");
    CB_CHECK(m.names.has_value() && m.names->mk_fp && m.names->segments.contains(1));
    CB_CHECK_EQ(m.heading->params->list.at(0).second, "int");
    CB_CHECK_EQ(m.plans.at("frame"), R"({"x":{"$d":[[1,2]]}})");
    CB_CHECK(m.plans.contains("segment_values"));   // (the module's own plans stay)

    // what it did not say is not said: empty answers leave the facts as they were
    ct::ModuleFacts n;
    n.declared = "kept";
    n.registers = "ecx";
    n.names = ct::NamesUsed{{"old"}, {}, {}, {}, false};
    ct::apply_left(n, tc::Left{});
    CB_CHECK_EQ(*n.declared, "kept");
    CB_CHECK_EQ(*n.registers, "ecx");
    CB_CHECK(n.names.has_value() && n.names->called.contains("old"));
    CB_CHECK(n.structs_used.empty());
    CB_CHECK(!n.novalue);
});

// ---- what a 16-bit function's L2 document says --------------------------------------------------------------------------------------

namespace {

// A function document with these calls and names in its body: `calls` {callee, number of arguments}, `uses` names read.
cb::translate::ir::Node* dt_function(cb::Arena& arena, const vector<std::pair<string, int>>& calls, const vector<string>& uses = {}) {
    Json body = Json::array();
    for (const auto& [callee, n] : calls) {
        Json args = Json::array();
        for (int i = 0; i < n; ++i) args.push_back(Json{{"node", "Lit"}, {"value", i}});
        body.push_back(Json{{"node", "ExprStmt"},
                            {"expr", Json{{"node", "Call"}, {"target", Json{{"node", "Name"}, {"sym", Json{{"kind", "function"}, {"name", callee}}}}}, {"args", args}}}});
    }
    for (const string& u : uses) body.push_back(Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Name"}, {"sym", Json{{"kind", "local"}, {"name", u}}}}}});
    Json doc = Json::parse(dt_document("caller", 2));
    doc["body"] = body;
    return cb::translate::l2::from_json(arena, doc);
}

}  // namespace

CB_TEST("decompile.decompiler.placeholders", [] {
    cb::Arena arena;
    cb::translate::ir::Node* doc = dt_function(arena, {{"func_0x10000100", 2}, {"printf", 1}, {"func_0x10000100", 3}, {"xfunc_0x10000200", 0}, {"func_0x1000030", 0}});
    CB_CHECK(dc::placeholders("", doc) == (std::set<dc::Va>{0x10000100}));   // (only a name that is exactly func_0x<8 hex> is a place not yet known)
    // without a document, its text: a call, the name standing as a word
    CB_CHECK(dc::placeholders("x = func_0x10000100(1);\ny = func_0x10000200 (2);\nz = func_0x10000300;\nw = nfunc_0x10000400();\nv = func_0x100005000();",
                              nullptr) == (std::set<dc::Va>{0x10000100, 0x10000200}));
    CB_CHECK(dc::placeholders("nothing", nullptr).empty());
    CB_CHECK(dc::placeholders("nothing", dt_function(arena, {{"printf", 1}})).empty());
});

CB_TEST("decompile.decompiler.calls_and_names", [] {
    cb::Arena arena;
    cb::translate::ir::Node* doc = dt_function(arena, {{"sub_1_0010", 2}, {"sub_1_0010", 0}, {"other", 1}}, {"func_0x10000100", "local"});
    CB_CHECK(dc::calls("", doc, "sub_1_0010"));
    CB_CHECK(!dc::calls("", doc, "func_0x10000100"));   // (named, not called)
    CB_CHECK(dc::mentions("", doc, "func_0x10000100"));
    CB_CHECK(dc::mentions("", doc, "sub_1_0010"));        // (a callee's name is a name)
    CB_CHECK(!dc::mentions("", doc, "nowhere"));
    const vector<std::int64_t> arguments = dc::call_arguments("", "sub_1_0010", doc);
    CB_CHECK_EQ(arguments.size(), std::size_t{2});
    if (arguments.size() != 2) return;   // (what follows reads them)
    CB_CHECK_EQ(arguments[0], 2);
    CB_CHECK_EQ(arguments[1], 0);
    CB_CHECK(dc::call_arguments("", "nowhere", doc).empty());
    CB_CHECK(dc::passes_fewer("", "sub_1_0010", doc, {{"2"}}));        // (one call passes none; no types: counted)
    CB_CHECK(!dc::passes_fewer("", "other", doc, {{"4"}}));
    // two words are not a far pointer and a word, though they are as many arguments (NETDI's 11:0CF2)
    Json typed = Json::parse(dt_document("caller", 2));
    const Json word = {{"kind", "u16"}}, pointer = {{"kind", "ptr"}, {"space", "far"}, {"to", word}};
    const auto call_with = [&](const Json& first) {
        Json d = typed;
        d["body"] = Json::array({Json{{"node", "ExprStmt"}, {"expr", Json{{"node", "Call"}, {"target", Json{{"node", "Name"}, {"sym", Json{{"kind", "function"}, {"name", "f"}}}}},
                     {"args", Json::array({Json{{"node", "Lit"}, {"value", 1}, {"type", first}}, Json{{"node", "Lit"}, {"value", 2}, {"type", word}}})}}}}});
        return cb::translate::l2::from_json(arena, d);
    };
    CB_CHECK(dc::passes_fewer("", "f", call_with(word), {{"4p", "2"}}));
    CB_CHECK(!dc::passes_fewer("", "f", call_with(word), {{"2", "2"}}));
    CB_CHECK(!dc::passes_fewer("", "f", call_with(pointer), {{"4p", "2"}}));

    // from the text where there is no document
    const string text = "void f(void)\n{\n  g(1, h(2, 3), a[1, 2]);\n  g();\n  g ( x );\n  gg(1);\n  xg(1);\n}\n";
    CB_CHECK(dc::calls(text, nullptr, "g"));
    CB_CHECK(!dc::calls(text, nullptr, "h2"));
    CB_CHECK(dc::mentions(text, nullptr, "gg"));
    const vector<std::int64_t> from_text = dc::call_arguments(text, "g", nullptr);
    CB_CHECK_EQ(from_text.size(), std::size_t{3});
    if (from_text.size() != 3) return;
    CB_CHECK_EQ(from_text[0], 3);   // (g(1, h(2, 3), a[1, 2]): commas inside the brackets are not its)
    CB_CHECK_EQ(from_text[1], 0);   // (g(): none)
    CB_CHECK_EQ(from_text[2], 1);
    CB_CHECK_EQ(dc::call_arguments(text, "h", nullptr).at(0), 2);
});

CB_TEST("decompile.decompiler.own_arguments", [] {
    cb::Arena arena;
    // from the document: the parameters' types as the library writes them, and a far pointer by the notes
    cb::translate::ir::Node* doc = dt_function(arena, {});   // (two parameters: an int2 and an int4)
    cb::OrderedMap<string, std::int64_t> pointers;
    const std::optional<dc::ArgumentSizes> sizes = dc::own_arguments(dt_library(), "", "caller", doc, &pointers);
    CB_CHECK(sizes.has_value());
    CB_CHECK_EQ(dt_names(sizes->sizes), "2,4");
    pointers.insert_or_assign("a1", 4);   // a1 holds a far pointer
    CB_CHECK_EQ(dt_names(dc::own_arguments(dt_library(), "", "caller", doc, &pointers)->sizes), "4p,4");

    // from the text: the declaration before the first brace
    const string text = "int2 __cdecl16far sub_1_0000(int2 a1, char __far *a2, uint4 a3, int2 a4)\n{\n  return sub_1_0000(1);\n}\n";
    const std::optional<dc::ArgumentSizes> from_text = dc::own_arguments(dt_library(), text, "sub_1_0000", nullptr, nullptr);
    CB_CHECK(from_text.has_value());
    CB_CHECK_EQ(dt_names(from_text->sizes), "2,4p,4,2");
    CB_CHECK(dc::own_arguments(dt_library(), "int g(void)\n{\n}\n", "sub_1_0000", nullptr, nullptr) == std::nullopt);
    CB_CHECK_EQ(dc::own_arguments(dt_library(), "int g(void)\n{\n}\n", "g", nullptr, nullptr)->sizes.size(), std::size_t{0});   // (void: none)
    CB_CHECK(dc::own_arguments(dt_library(), text, "sub_1_0000", nullptr, nullptr) == from_text);
});

CB_TEST("decompile.decompiler.by_their_names", [] {
    const std::map<string, string> known{{"10000100", "sub_1_0100"}};
    CB_CHECK_EQ(dc::by_their_names("a(func_0x10000100); b(func_0x10000200); c(func_0x100001000); xfunc_0x10000100", known),
                "a(sub_1_0100); b(func_0x10000200); c(func_0x100001000); xfunc_0x10000100");
    CB_CHECK_EQ(dc::by_their_names("no placeholders", known), "no placeholders");
    CB_CHECK_EQ(dc::by_their_names("func_0x10000100", {}), "func_0x10000100");
});

// ---- running the native program -------------------------------------------------------------------------------------------------------

CB_TEST("decompile.decompiler.run", [] {
    Fixture f;
    f.describe({{0x401010, "beta"}, {0x401000, "alpha"}});
    const dc::Run r = f.decompiler.run(f.description);
    CB_CHECK_EQ(dt_names(r.order), "alpha,beta");   // (by address)
    CB_CHECK_EQ(r.by_va.at(0x401010), "beta");
    CB_CHECK_EQ(r.texts.size(), std::size_t{2});
    CB_CHECK_EQ(r.texts.at("alpha"), "int alpha(void)\n{\n  return " + std::to_string(0x401000) + ";\n}");   // (the text is trimmed)
    CB_CHECK(r.notes.at("alpha").l2 == nullptr);
    CB_CHECK(f.runs().size() == 1);
    // the environment the program is given: its languages, one thread, structures asked for, no L2 notes
    CB_CHECK(dt_has(f.runs()[0], "threads=1 structs=1 l2= max="));

    // the same again: kept (nothing is run)
    const dc::Run again = f.decompiler.run(f.description);
    CB_CHECK_EQ(again.texts.size(), r.texts.size());
    for (const auto& [name, text] : r.texts) CB_CHECK_EQ(again.texts.at(name), text);   // (the same text, whatever order it was filled in)
    CB_CHECK(again.order == r.order);
    CB_CHECK_EQ(f.runs().size(), std::size_t{1});

    // one function's line changed: only it is made again, the other kept
    f.describe({{0x401010, "beta"}, {0x401000, "alpha"}}, "\t__cdecl16far");
    const dc::Run changed = f.decompiler.run(f.description, {});
    CB_CHECK_EQ(changed.texts.size(), std::size_t{2});
    CB_CHECK_EQ(f.runs().size(), std::size_t{2});   // (both lines changed: both made again)
    cb::fs::write_text(f.description, cb::fs::read_text(f.description) + "O\t401014\tcall-through-pointer\t0\n");
    (void)f.decompiler.run(f.description);
    CB_CHECK_EQ(f.runs().size(), std::size_t{3});
    CB_CHECK(dt_has(f.runs()[2], "--at 401010"));    // (the one call through a pointer sits in beta's range: only beta is made again)
    CB_CHECK(!dt_has(f.runs()[2], "--at 401000"));

    // `only`: those functions alone, as the program is asked for them
    const std::vector<dc::Va> only{0x401000};
    const dc::Run one = f.decompiler.run(f.description, only);
    CB_CHECK_EQ(one.texts.size(), std::size_t{1});
    CB_CHECK_EQ(one.order.at(0), "alpha");
});

CB_TEST("decompile.decompiler.run_chunks", [] {
    Fixture f;
    vector<std::pair<dc::Va, string>> functions;
    for (int i = 0; i < 150; ++i) functions.emplace_back(0x401000 + 0x10 * i, "f" + std::to_string(i));
    f.describe(functions);
    const dc::Run r = f.decompiler.run(f.description);
    CB_CHECK_EQ(r.texts.size(), std::size_t{150});
    CB_CHECK_EQ(r.order.front(), "f0");
    CB_CHECK_EQ(r.order.back(), "f149");
    CB_CHECK_EQ(f.runs().size(), std::size_t{3});   // 64 + 64 + 22: a process to each chunk
    for (const string& line : f.runs()) CB_CHECK(dt_has(line, "--at "));
    CB_CHECK(dt_has(f.runs()[0] + f.runs()[1] + f.runs()[2], "threads=1"));
});

CB_TEST("decompile.decompiler.progress_is_told_while_the_program_works", [] {
    Fixture f;
    vector<std::pair<dc::Va, string>> functions;
    for (int i = 0; i < 12; ++i) functions.emplace_back(0x401000 + 0x10 * i, "f" + std::to_string(i));
    f.describe(functions);
    cb::fs::set_env("FAKE_DECOMPILER_SLEEP_MS", "200");   // (2.4 seconds in all: the count is read about every quarter second)
    std::vector<std::size_t> seen;
    f.decompiler.set_progress([&](std::size_t done, std::size_t total) {
        CB_CHECK_EQ(total, std::size_t{12});
        seen.push_back(done);
    });
    const dc::Run r = f.decompiler.run(f.description);
    cb::fs::set_env("FAKE_DECOMPILER_SLEEP_MS", std::nullopt);
    f.decompiler.set_progress(nullptr);
    CB_CHECK_EQ(r.texts.size(), std::size_t{12});
    CB_CHECK(!seen.empty() && seen.front() == 0 && seen.back() == 12);
    bool part_way = false;
    for (const std::size_t n : seen) part_way = part_way || (n > 0 && n < 12);
    CB_CHECK(part_way);                                       // (not just 0, then all of them)
    CB_CHECK(std::is_sorted(seen.begin(), seen.end()));       // (never backwards)
    for (const auto& entry : std::filesystem::directory_iterator(f.description.parent_path()))
        CB_CHECK(!cb::fs::to_text(entry.path().filename()).starts_with("progress-"));   // (the notes are gone)
});

CB_TEST("decompile.decompiler.the_large_functions_are_a_phase_of_their_own", [] {
    Fixture f;
    f.describe({{0x401000, "small"}, {0x401010, "huge"}});
    cb::fs::set_env("FAKE_DECOMPILER_LONG", "401010");
    std::vector<string> phases;
    f.decompiler.set_phase([&](std::string_view p) { phases.emplace_back(p); });
    const dc::Run r = f.decompiler.run(f.description);
    cb::fs::set_env("FAKE_DECOMPILER_LONG", std::nullopt);
    f.decompiler.set_phase(nullptr);
    CB_CHECK_EQ(r.texts.at("huge"), "int huge(void)\n{\n  return " + std::to_string(0x401010) + ";\n}");   // (made the second time, with room)
    CB_CHECK(phases == (std::vector<string>{"large", ""}));
});

CB_TEST("decompile.decompiler.run_threads_by_hand", [] {
    Fixture f({}, "4");   // the setting says: one process, four threads of its own, as it says
    vector<std::pair<dc::Va, string>> functions;
    for (int i = 0; i < 100; ++i) functions.emplace_back(0x401000 + 0x10 * i, "f" + std::to_string(i));
    f.describe(functions);
    const dc::Run r = f.decompiler.run(f.description);
    CB_CHECK_EQ(r.texts.size(), std::size_t{100});
    CB_CHECK_EQ(f.runs().size(), std::size_t{1});
    CB_CHECK(dt_has(f.runs()[0], "threads=4"));
});

CB_TEST("decompile.decompiler.run_survives_a_death", [] {
    Fixture f;
    f.describe({{0x401000, "a"}, {0x401010, "b"}, {0x401020, "c"}, {0x401030, "d"}});
    cb::fs::set_env("FAKE_DECOMPILER_DIE", "401020");
    const dc::Run r = f.decompiler.run(f.description);
    CB_CHECK_EQ(dt_names(r.order), "a,b,d");   // c is left out; what it died before and after are made
    CB_CHECK(dt_has(r.stderr_text, "decompiler died on 401020; left out"));
    CB_CHECK(f.runs().size() >= 3);
    CB_CHECK(dt_has(f.runs()[1], "--at 401020 401030"));   // (from the next it had not written)

    // a module with a function the program gives up on: no text for it
    cb::fs::set_env("FAKE_DECOMPILER_DIE", std::nullopt);
    cb::fs::set_env("FAKE_DECOMPILER_FAIL", "401010");
    Fixture g;
    g.describe({{0x401000, "a"}, {0x401010, "b"}});
    CB_CHECK_EQ(dt_names(g.decompiler.run(g.description).order), "a");
});

CB_TEST("decompile.decompiler.a_failure_is_kept_too", [] {
    // a function the program fails on fails the same way on the same description: the next run asks for nothing (SETUPX's and NETDI's
    // hundreds of functions over the analysis budget were made again by every build, each with room for 200,000 instructions)
    cb::fs::set_env("FAKE_DECOMPILER_FAIL", "401010");
    Fixture f;
    f.describe({{0x401000, "a"}, {0x401010, "b"}});
    CB_CHECK_EQ(dt_names(f.decompiler.run(f.description).order), "a");
    CB_CHECK_EQ(f.runs().size(), std::size_t{1});
    const dc::Run again = f.decompiler.run(f.description);
    CB_CHECK_EQ(dt_names(again.order), "a");
    CB_CHECK(!again.texts.contains("b"));
    CB_CHECK_EQ(f.runs().size(), std::size_t{1});   // (nothing run: both kept, the failure as a failure)
    // another function's line changed: the failure is tried again (it was made with every line as it was)
    f.describe({{0x401000, "a"}, {0x401010, "b"}, {0x401020, "c"}});
    cb::fs::set_env("FAKE_DECOMPILER_FAIL", std::nullopt);
    const dc::Run changed = f.decompiler.run(f.description);
    CB_CHECK_EQ(dt_names(changed.order), "a,b,c");
    CB_CHECK_EQ(f.runs().size(), std::size_t{2});
    CB_CHECK(dt_has(f.runs()[1], "--at 401010 401020"));   // (a kept: its own lines are as they were)
});

CB_TEST("decompile.decompiler.a_function_is_kept_for_each_description_it_was_made_from", [] {
    // A later round of a 16-bit module states a callee's arguments (its line gets a seventh field) and makes its callers again; the next
    // build of the module starts from the first round's description. Each text is kept beside the other: neither build makes them again
    // (one entry, the second round's overwrote the first's, and every build made NETDI's callers of those functions twice).
    Fixture f;
    cb::fs::set_env("FAKE_DECOMPILER_CALLS", "callee");
    const string head = "arch\tx86:LE:32:default:windows\nF\t401000\tcaller\t-1\n";
    const string first = head + "F\t401010\tcallee\t-1\t__cdecl16far\t2\n";
    const string stated = head + "F\t401010\tcallee\t-1\t__cdecl16far\t2\t4,2\n";
    cb::fs::write_text(f.description, first);
    CB_CHECK(dt_has(f.decompiler.run(f.description).texts.at("caller"), "callee();"));
    CB_CHECK_EQ(f.runs().size(), std::size_t{1});
    cb::fs::write_text(f.description, stated);
    (void)f.decompiler.run(f.description);
    CB_CHECK_EQ(f.runs().size(), std::size_t{2});   // (the callee's line changed: both made again)
    for (int i = 0; i < 2; ++i) {   // the first description again, and the second: both kept
        cb::fs::write_text(f.description, first);
        CB_CHECK_EQ(f.decompiler.run(f.description).texts.size(), std::size_t{2});
        cb::fs::write_text(f.description, stated);
        CB_CHECK_EQ(f.decompiler.run(f.description).texts.size(), std::size_t{2});
    }
    CB_CHECK_EQ(f.runs().size(), std::size_t{2});
});

CB_TEST("decompile.decompiler.a_function_shown_inside_others_belongs_to_what_each_is_made_from", [] {
    // (its caller's text does not name it: what was kept from before it was folded was given again)
    Fixture f;
    const string head = "arch\tx86:LE:32:default:windows\nF\t401000\tcaller\t-1\n";
    cb::fs::write_text(f.description, head + "F\t401010\tpiece\t-1\n");
    (void)f.decompiler.run(f.description, vector<dc::Va>{0x401000});
    CB_CHECK_EQ(f.runs().size(), std::size_t{1});
    cb::fs::write_text(f.description, head + "F\t401010\tpiece\t-1\tinline\n");
    (void)f.decompiler.run(f.description, vector<dc::Va>{0x401000});
    CB_CHECK_EQ(f.runs().size(), std::size_t{2});   // (made again)
    (void)f.decompiler.run(f.description, vector<dc::Va>{0x401000});
    CB_CHECK_EQ(f.runs().size(), std::size_t{2});   // (and kept)
});

CB_TEST("decompile.decompiler.run_the_environment", [] {
    // the notes ask for L2, and are kept apart from a run that did not ask
    Fixture f;
    f.describe({{0x401000, "a"}});
    const dc::RunOptions asking{.max_instructions = 5000, .l2 = true, .write = false};
    (void)f.decompiler.run(f.description, {}, asking);
    CB_CHECK(dt_has(f.runs().back(), "l2=1 max=5000"));
    const size_t runs = f.runs().size();
    (void)f.decompiler.run(f.description, {}, dc::RunOptions{});
    CB_CHECK_EQ(f.runs().size(), runs + 1);   // (a text made with the notes is another text: made again without)
    // `bytes` lines are keyed by what the files hold, not where they are
    const stdfs::path code = f.dir.path() / "code.bin";
    cb::fs::write_text(code, "abcd");
    cb::fs::write_text(f.description, cb::fs::read_text(f.description) + "bytes\t1000\t" + cb::fs::to_text(code) + "\t0\t4\n");
    (void)f.decompiler.run(f.description);
    const size_t before = f.runs().size();
    const stdfs::path moved = f.dir.path() / "elsewhere.bin";
    stdfs::copy_file(code, moved);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nX\t7f000000\tImported\t-1\nF\t401000\ta\t-1\nbytes\t1000\t" + cb::fs::to_text(moved) + "\t0\t4\n");
    (void)f.decompiler.run(f.description);
    CB_CHECK_EQ(f.runs().size(), before);   // (the same bytes in another place: the same description)
    cb::fs::write_text(moved, "abce");
    (void)f.decompiler.run(f.description);
    CB_CHECK_EQ(f.runs().size(), before + 1);   // (other bytes: another)
});

CB_TEST("decompile.decompiler.run_notes_and_l2", [] {
    Fixture f;
    f.describe({{0x401000, "a"}, {0x401010, "b"}});
    cb::fs::set_env("FAKE_DECOMPILER_NOTES", "1");
    const stdfs::path l2 = f.dir.path() / "l2.json";
    cb::fs::write_text(l2, dt_document("f"));
    cb::fs::set_env("FAKE_DECOMPILER_L2", cb::fs::to_text(l2));
    // the notes are taken off the C; the document is a node
    const dc::Run kept = f.decompiler.run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK_EQ(kept.texts.at("a"), "int a(void)\n{\n  return " + std::to_string(0x401000) + ";\n}");
    CB_CHECK_EQ(kept.notes.at("a").globals.at(0).address, 0x401000);
    CB_CHECK_EQ(kept.notes.at("a").pointers.at("a_p"), 4);
    CB_CHECK_EQ(kept.notes.at("a").structs.at(0).name, "struct_a");
    CB_CHECK(kept.notes.at("a").l2 != nullptr);
    CB_CHECK(!kept.notes.at("a").from_l2);
    // asked to write, each function's C is the back end's, from its document
    const dc::Run written = f.decompiler.run(f.description, {}, dc::RunOptions{.l2 = true, .write = true});
    CB_CHECK_EQ(written.texts.at("a"), "\nint f(void) { }");
    CB_CHECK(written.notes.at("a").from_l2);
    CB_CHECK_EQ(written.notes.at("b").from_l2, true);
    // a document the back end declines leaves the C the program printed (a fixture of its own: the kept text has the other document)
    Fixture g;
    g.describe({{0x401000, "a"}, {0x401010, "b"}});
    cb::fs::write_text(l2, dt_document("declined"));
    const dc::Run declined = g.decompiler.run(g.description, {}, dc::RunOptions{.l2 = true, .write = true});
    CB_CHECK_EQ(declined.texts.at("a"), "int a(void)\n{\n  return " + std::to_string(0x401000) + ";\n}");
    CB_CHECK(!declined.notes.at("a").from_l2);
});

CB_TEST("decompile.decompiler.a_functions_tree_is_kept_packed_or_only_shown", [] {
    Fixture f;
    f.describe({{0x401000, "a"}, {0x401010, "b"}});
    cb::fs::set_env("FAKE_DECOMPILER_NOTES", "1");
    const stdfs::path l2 = f.dir.path() / "l2.json";
    cb::fs::write_text(l2, dt_document("f"));
    cb::fs::set_env("FAKE_DECOMPILER_L2", cb::fs::to_text(l2));
    // packed: the document as it was written, and no tree
    const dc::Run packed = f.decompiler.run(f.description, {}, dc::RunOptions{.l2 = true, .write = false, .pack_trees = true});
    CB_CHECK_EQ(packed.packed.size(), std::size_t{2});
    CB_CHECK(packed.notes.at("a").l2 == nullptr);
    CB_CHECK_EQ(packed.notes.at("a").pointers.at("a_p"), 4);
    const cb::Bytes document = cb::formats::deflate::inflate_all(packed.packed.at("a")).data;
    CB_CHECK(Json::parse(cb::as_text(document)) == Json::parse(dt_document("f")));
    // shown: each function's tree is there while `each` looks at it, and gone after
    std::map<std::string, bool> seen;
    const dc::Run shown = f.decompiler.run(f.description, {}, dc::RunOptions{.l2 = true, .write = false,
        .each = [&](const std::string& name, const std::string&, const cb::core16::FunctionNotes& notes) { seen[name] = notes.l2 != nullptr; }, .keep_trees = false});
    CB_CHECK(seen == (std::map<std::string, bool>{{"a", true}, {"b", true}}));
    CB_CHECK(shown.notes.at("a").l2 == nullptr);
    // (the C is the same however the tree is kept)
    const dc::Run whole = f.decompiler.run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK_EQ(whole.texts.at("a"), packed.texts.at("a"));
    CB_CHECK_EQ(whole.texts.at("a"), shown.texts.at("a"));
});

CB_TEST("decompile.decompiler.c_from_l2", [] {
    Fixture f;
    cb::Arena arena;
    ct::ModuleFacts facts;
    facts.path = ct::ModuleFacts::Path::Flat32;
    facts.functions = {"g"};

    // no document: the printed C stays, whatever it is (and nothing to answer when there is no C)
    ct::FunctionNotes without;
    CB_CHECK_EQ(f.decompiler.c_from_l2("printed", without, std::nullopt, &facts).value(), "printed");
    CB_CHECK(!f.decompiler.c_from_l2(std::nullopt, without, std::nullopt, &facts).has_value());

    // a document: its C, and what the back end found of it in the facts the module gave it
    ct::FunctionNotes notes;
    notes.l2 = f.decompiler.node_of(Json::parse(dt_document("g")));
    const std::optional<string> written = f.decompiler.c_from_l2("printed", notes, std::nullopt, &facts);
    CB_CHECK_EQ(written.value(), "\nint g(void) { }");
    CB_CHECK(notes.from_l2);
    CB_CHECK_EQ(*facts.declared, "int g(void)");
    CB_CHECK_EQ(*facts.registers, "ecx");
    CB_CHECK(facts.structs_used.contains("struct_1"));
    CB_CHECK(facts.novalue);
    CB_CHECK_EQ(facts.interrupts.size(), std::size_t{1});
    CB_CHECK(!facts.left);   // (only the 16-bit path's flags() reads the facts it was given)
    ct::ModuleFacts facts16;
    facts16.path = ct::ModuleFacts::Path::Win16;
    ct::FunctionNotes notes16;
    notes16.l2 = notes.l2;
    CB_CHECK(f.decompiler.c_from_l2("printed", notes16, std::nullopt, &facts16).has_value());
    CB_CHECK(facts16.left);   // (written by the back end: flags() reads the facts it was given)
    CB_CHECK_EQ(*facts16.declared, "int g(void)");
    // without module facts it is only the text
    ct::FunctionNotes bare;
    bare.l2 = notes.l2;
    CB_CHECK_EQ(f.decompiler.c_from_l2("printed", bare, std::nullopt, nullptr).value(), "\nint g(void) { }");

    // declined: the printed C stays; a "missing" of the library's too; any other error is an error
    ct::FunctionNotes declined;
    declined.l2 = f.decompiler.node_of(Json::parse(dt_document("declined")));
    ct::ModuleFacts declined_facts;
    CB_CHECK_EQ(f.decompiler.c_from_l2("printed", declined, std::nullopt, &declined_facts).value(), "printed");
    CB_CHECK(!declined.from_l2);
    ct::FunctionNotes missing;
    missing.l2 = f.decompiler.node_of(Json::parse(dt_document("keyerror")));
    ct::ModuleFacts missing_facts;
    missing_facts.path = ct::ModuleFacts::Path::Win16;
    CB_CHECK_EQ(f.decompiler.c_from_l2("printed", missing, std::nullopt, &missing_facts).value(), "printed");
    CB_CHECK(missing_facts.left);   // (flags() reads the facts it was given, even so)
    CB_CHECK(!missing.from_l2);
    CB_CHECK(missing.l2_fallback.starts_with("missing: "));   // (the fallback is recorded, not silent)
    CB_CHECK(declined.l2_fallback.empty());                  // (a decline by the back end's own account is not a fault)
    ct::FunctionNotes broken;
    broken.l2 = f.decompiler.node_of(Json::parse(dt_document("broken")));
    CB_CHECK_THROWS_AS(nl::LibraryError, f.decompiler.c_from_l2("printed", broken, std::nullopt, nullptr));

    // a document with an integer past 64 bits is given to the library as the program wrote it
    ct::FunctionNotes exact;
    exact.l2 = notes.l2;
    exact.l2_exact_json = dt_document("exact");
    CB_CHECK_EQ(f.decompiler.c_from_l2("printed", exact, std::nullopt, nullptr).value(), "\nint exact(void) { }");
});

CB_TEST("decompile.decompiler.generation", [] {
    Fixture f;
    const dc::Decompiler::Generation g = f.decompiler.generation();
    CB_CHECK_EQ(g.revision, dc::kRevision);
    CB_CHECK(!g.program.empty());
    CB_CHECK(!g.languages.empty());
    CB_CHECK(f.decompiler.available());
    CB_CHECK_EQ(f.decompiler.structs_for(f.description), "1");
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.struct_recovery = " 32 ";
    dc::Decompiler thirty_two(c);
    f.describe({{0x401000, "a"}});
    CB_CHECK_EQ(thirty_two.structs_for(f.description), "1");   // (a 32-bit description)
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nF\t1\ta\n");
    CB_CHECK_EQ(thirty_two.structs_for(f.description), "0");
    c.settings.struct_recovery = "off";
    CB_CHECK_EQ(dc::Decompiler(c).structs_for(f.description), "0");
    c.settings.program = f.dir.path() / "missing.exe";
    CB_CHECK(!dc::Decompiler(c).available());
});

// The real program: a callee that takes its argument in AX (_fastcall) and returns in AX, its result's size known. The call still passes the
// argument -- the engine skipped a call whose result fills the register it was looking at, and SUWIN's 7:0056 called 7:0000 with none.
CB_TEST("decompile.decompiler.a_register_that_is_argument_and_result_is_passed", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    const cb::Bytes code = {0x3C, 0x2E, 0x75, 0x03, 0x33, 0xC0, 0xC3, 0xB8, 0x01, 0x00, 0xC3,           // cmp al, '.' / jne / xor ax, ax / ret / mov ax, 1 / ret
                            0x55, 0x8B, 0xEC, 0x8B, 0x5E, 0x04, 0x8A, 0x07, 0xE8, 0xEA, 0xFF, 0x5D, 0xC2, 0x02, 0x00};   // mov bx, [bp+4] / mov al, [bx] / call 0
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    for (const char* result : {"", "\t2"}) {
        cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                              "\t0\t1a\nF\t10000000\tis_dot\t0\t__fastcall16near" + result + "\nF\t1000000b\tfirst\t2\t__stdcall16near\t2\n");
        const dc::Run r = dc::Decompiler(c).run(f.description);
        CB_CHECK(dt_has(r.texts.at("first"), "is_dot("));
        CB_CHECK(!dt_has(r.texts.at("first"), "is_dot()"));
    }
});

// SETUPX's 24:0630: `(c & 5Fh) - 41h` in CL, CH cleared: an int's sum has a carry above the byte, and it went to the interrupt in CH.
CB_TEST("decompile.decompiler.a_sum_of_bytes_is_handed_on_as_a_byte", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // enter 0, 0 / mov ax, 150Bh / xor bx, bx / mov cl, [bp+6] / xor ch, ch / and cl, 5Fh / sub cl, 41h / int 2Fh / leave / retf
    const cb::Bytes code = {0xC8, 0, 0, 0, 0xB8, 0x0B, 0x15, 0x33, 0xDB, 0x8A, 0x4E, 0x06, 0x32, 0xED, 0x80, 0xE1, 0x5F, 0x80, 0xE9, 0x41, 0xCD, 0x2F, 0xC9, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t18\nF\t10000000\tasks\t0\t__cdecl16far\t2\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "(uint1)((") ? string() : text, string());
});

// Windows 95's USER, 9:2CAC: a four-byte argument that is a 32-bit offset in DS, beside one that is a far pointer: each read as what its instruction says.
CB_TEST("decompile.decompiler.a_32_bit_offset_is_not_a_far_pointer", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / mov eax, [bp+6] / mov ax, [eax+54h] / les bx, [bp+10] / add ax, es:[bx] / pop bp / retf
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x66, 0x8B, 0x46, 0x06, 0x67, 0x8B, 0x40, 0x54, 0xC4, 0x5E, 0x0A, 0x26, 0x03, 0x07, 0x5D, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t13\nF\t10000000\tasks\t8\t__stdcall16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    const auto count = [&tree](std::string_view what) {
        std::size_t n = 0;
        for (std::size_t at = tree.find(what); at != string::npos; at = tree.find(what, at + 1)) ++n;
        return n;
    };
    CB_CHECK_EQ(count("near32"), 2u);   // (one of the two: its type, and what its read is)
    CB_CHECK_EQ(count(R"("access":{"bytes":2,"space":"near32"})"), 1u);
    CB_CHECK_EQ(count(R"("access":{"bytes":2,"space":"far"})"), 1u);
    CB_CHECK(dt_has(tree, "\"space\":\"far\"") || dt_has(tree, "MK_FP"));   // (the other)
});

// PROGMAN reads its window from DS:0298, `*(int2 *)0x298`: the cast is of the segmented address, and is near; the same offset beside a selector is far.
CB_TEST("decompile.decompiler.a_place_in_the_data_segment_is_near", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // mov ax, [298h] / add ax, [bx+4] / mov es, ax / mov ax, es:[298h] / retf
    const cb::Bytes code = {0xA1, 0x98, 0x02, 0x03, 0x47, 0x04, 0x8E, 0xC0, 0x26, 0xA1, 0x98, 0x02, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\td\nF\t10000000\tasks\t0\t__cdecl16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    CB_CHECK(dt_has(tree, R"("type":{"kind":"ptr","space":"near","to":{"kind":"i16"},"seg":"ds"},"x":{"node":"Lit")") ||
             dt_has(tree, R"("type":{"kind":"ptr","space":"near","to":{"kind":"i16"},"seg":"ds"},"value":664)"));
    CB_CHECK(dt_has(tree, R"("access":{"bytes":2,"space":"near","segment":"ds"})"));
    CB_CHECK(dt_has(tree, R"("access":{"bytes":2,"space":"far"})"));
});

// The same through a pointer that is cast: the operation that joins it to its segment is under the cast (PROGMAN's 3:0444 read its rectangle's first word "far").
CB_TEST("decompile.decompiler.a_near_read_through_a_cast_is_near", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / mov bx, [bp+6] / mov ax, [bx] / add ax, [bx+2] / add al, [bx] / pop bp / retf
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x8B, 0x5E, 0x06, 0x8B, 0x07, 0x03, 0x47, 0x02, 0x02, 0x07, 0x5D, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\tf\nF\t10000000\tasks\t2\t__cdecl16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    CB_CHECK(dt_has(tree, R"("access":{"bytes":2,"space":"near","segment":"ds"})"));
    CB_CHECK(!dt_has(tree, R"("space":"far"})"));   // (the first word is read as a member's low bytes, through a cast)
});

// ... and so is the type of the cast of a place it is stored at, `*(bool *)0x1db = a == b` (DEFRAG's 3:169E was not written as C for saying both).
CB_TEST("decompile.decompiler.a_truth_stored_in_the_data_segment_is_near", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // cmp ax, bx / sete [1dbh] / retf
    const cb::Bytes code = {0x3B, 0xC3, 0x0F, 0x94, 0x06, 0xDB, 0x01, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t8\nF\t10000000\tasks\t0\t__cdecl16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    CB_CHECK(dt_has(tree, R"("access":{"bytes":1,"space":"near","segment":"ds"})"));
    CB_CHECK(!dt_has(tree, R"("space":"far")"));
});

// SYSDETMG's 4:4B3C tests through a far pointer it keeps on the stack, and then each way puts DS in the pointer's upper half. One store for both, above the
// test, made it read its own data segment in place of the BIOS's printer ports.
CB_TEST("decompile.decompiler.a_store_both_ways_make_stays_behind_the_test_that_reads_what_was_there", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // mov dword [bp-4], 400008h / takes(&[bp-12]) / cmp word [bp-12], 0 / jnz other / les bx, [bp-4] / cmp word es:[bx], 1 / jz other
    // mov word [bp-4], 1234h / mov [bp-2], ds / if (takes(0, 0) != 0) mov word [bp-8], 1 / jmp both
    // other: mov word [bp-4], 5678h / mov [bp-2], ds / mov word [bp-8], 2 / both: takes(&[bp-12]) / takes(dword [bp-4]) / leave / retf
    // (70h) takes: push bp / mov bp, sp / mov ax, [bp+6] / add ax, [bp+8] / pop bp / retf 4
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x0C, 0x66, 0xC7, 0x46, 0xFC, 0x08, 0x00, 0x40, 0x00, 0x8D, 0x46, 0xF4, 0x16, 0x50, 0x0E, 0xE8, 0x59, 0x00, 0x83,
                      0x7E, 0xF4, 0x00, 0x75, 0x24, 0xC4, 0x5E, 0xFC, 0x26, 0x83, 0x3F, 0x01, 0x74, 0x1B, 0xC7, 0x46, 0xFC, 0x34, 0x12, 0x8C, 0x5E, 0xFE, 0x6A, 0x00,
                      0x6A, 0x00, 0x0E, 0xE8, 0x3A, 0x00, 0x0B, 0xC0, 0x74, 0x14, 0xC7, 0x46, 0xF8, 0x01, 0x00, 0xEB, 0x0D, 0xC7, 0x46, 0xFC, 0x78, 0x56, 0x8C, 0x5E,
                      0xFE, 0xC7, 0x46, 0xF8, 0x02, 0x00, 0x8D, 0x46, 0xF4, 0x16, 0x50, 0x0E, 0xE8, 0x19, 0x00, 0x66, 0xFF, 0x76, 0xFC, 0x0E, 0xE8, 0x11, 0x00, 0xC9,
                      0xCB};
    code.resize(0x70, 0x90);
    for (const int b : {0x55, 0x8B, 0xEC, 0x8B, 0x46, 0x06, 0x03, 0x46, 0x08, 0x5D, 0xCA, 0x04, 0x00}) code.push_back(static_cast<std::uint8_t>(b));
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t7d\nF\t10000000\tasks\t0\t__cdecl16far\t2\nF\t10000070\ttakes\t4\t__stdcall16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    const auto count = [](std::string_view text, std::string_view what) {
        std::size_t n = 0;
        for (std::size_t at = text.find(what); at != std::string_view::npos; at = text.find(what, at + 1)) ++n;
        return n;
    };
    const std::size_t test = tree.find(R"("node":"If")");
    CB_CHECK(test != string::npos);
    CB_CHECK_EQ(count(std::string_view(tree).substr(0, test), "\"unaff_DS\""), 1u);   // (its declaration)
    CB_CHECK_EQ(count(std::string_view(tree).substr(test), "\"unaff_DS\""), 2u);      // (a store on each way)
});

// USER's 4:0B40 reads a far pointer through a near one, `les bx, [bx]`, in a program with 32-bit offsets: what the near one points at stays far.
CB_TEST("decompile.decompiler.a_far_pointer_read_through_a_near_one_is_far", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / mov bx, [bp+6] / mov dx, [bx] / les bx, [bx] / mov ax, es:[bx] / add ax, dx / mov ecx, [bp+8] / add ax, [ecx+38h] / pop bp / retf
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x8B, 0x5E, 0x06, 0x8B, 0x17, 0xC4, 0x1F, 0x26, 0x8B, 0x07, 0x03, 0xC2, 0x66, 0x8B, 0x4E, 0x08, 0x67, 0x03, 0x41, 0x38, 0x5D, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t19\nF\t10000000\tasks\t6\t__cdecl16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    CB_CHECK(dt_has(tree, R"("space":"near32")"));   // (the function has 32-bit offsets)
    CB_CHECK(dt_has(tree, R"("space":"near","to":{"kind":"ptr","space":"far")"));
    CB_CHECK(!dt_has(tree, R"("space":"near","to":{"kind":"ptr","space":"near32")"));
});

// ... and a 32-bit offset stored through one stays that (KRNL386 keeps those of its heap in the stack).
CB_TEST("decompile.decompiler.a_32_bit_offset_kept_through_a_near_pointer_is_one", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / mov bx, [bp+6] / mov dx, [bx] / mov ecx, [bp+8] / mov ax, [ecx] / add ax, [ecx+2] / add ax, dx / mov [bx], ecx / pop bp / retf
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x8B, 0x5E, 0x06, 0x8B, 0x17, 0x66, 0x8B, 0x4E, 0x08, 0x67, 0x8B, 0x01, 0x67, 0x03, 0x41, 0x02, 0x03, 0xC2, 0x66, 0x89, 0x0F, 0x5D, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t1a\nF\t10000000\tasks\t6\t__cdecl16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    CB_CHECK(dt_has(tree, R"("space":"near","to":{"kind":"ptr","space":"near32")"));
    CB_CHECK(!dt_has(tree, R"("space":"near","to":{"kind":"ptr","space":"far")"));
});

// A read says nothing of the other pointers a variable it goes through has held (NETDI's 13:1186).
CB_TEST("decompile.decompiler.a_pointer_into_the_stack_kept_where_another_was_is_one_still", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // si walks a buffer of the frame, `mov al, ss:[si] / inc si`, and is kept in [bp-2] before and after; [bp-2] then walks the caller's text, `mov al, [bx]`
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x14, 0x56, 0x8D, 0x76, 0xEC, 0x89, 0x76, 0xFE, 0x8D, 0x46, 0xFE, 0x50, 0xE8, 0x00, 0x10, 0x36, 0x8A,
                             0x04, 0x46, 0x0A, 0xC0, 0x75, 0xF8, 0x89, 0x76, 0xFE, 0x8D, 0x46, 0xFE, 0x50, 0xE8, 0xF0, 0x0F, 0x8B, 0x5E, 0x06, 0x89, 0x5E, 0xFE,
                             0x8B, 0x5E, 0xFE, 0x8A, 0x07, 0xFF, 0x46, 0xFE, 0x0A, 0xC0, 0x75, 0xF4, 0x8B, 0xC6, 0x2B, 0x46, 0xFE, 0x5E, 0x8B, 0xE5, 0x5D, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t42\nF\t10000000\tasks\t6\t__cdecl16far\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    CB_CHECK(dt_has(tree, R"("name":"pcVar2"},"type":{"kind":"ptr","space":"near","to":{"kind":"char","signed":true},"seg":"ss"})"));
    CB_CHECK(!dt_has(tree, R"("seg":"unknown")"));
});

// USER's 9:0AEC: a far pointer whose halves are loaded apart, in a function that has 32-bit offsets as well: declared far.
CB_TEST("decompile.decompiler.a_far_pointer_loaded_in_halves_is_not_a_32_bit_offset", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / push di / mov di, [bp+4] / mov es, [bp+6] / mov eax, es:[di] / mov ax, [eax+38h] / pop di / pop bp / ret 4
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x57, 0x8B, 0x7E, 0x04, 0x8E, 0x46, 0x06, 0x66, 0x26, 0x8B, 0x05, 0x67, 0x8B, 0x40, 0x38, 0x5F, 0x5D, 0xC2, 0x04, 0x00};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t17\nF\t10000000\tasks\t4\t__stdcall16near\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    const std::size_t params = tree.find("\"params\"");
    CB_CHECK(params != string::npos && dt_has(tree, "near32"));
    const std::size_t first = tree.find("\"space\"", params);
    CB_CHECK_EQ(first == string::npos ? string() : tree.substr(first, 12), string("\"space\":\"far"));
});

// USER's 3:6CEA: a segment kept above an offset of 0, in a function that has 32-bit offsets as well: a far pointer, wherever it is kept.
CB_TEST("decompile.decompiler.a_segment_above_an_offset_of_0_is_not_a_32_bit_offset", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / sub sp, 4 / push si / mov dx, [bp+4] / mov word [bp-4], 0 / mov [bp-2], dx / mov eax, [bp+6] / 1: les si, [bp-4] /
    // mov cx, es:[si+10h] / mov si, es:[si] / mov [bp-4], si / add cx, [eax+38h] / jnz 1 / mov ax, cx / pop si / leave / ret 6
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x04, 0x56, 0x8B, 0x56, 0x04, 0xC7, 0x46, 0xFC, 0x00, 0x00, 0x89, 0x56, 0xFE, 0x66, 0x8B, 0x46, 0x06, 0xC4, 0x76, 0xFC,
                            0x26, 0x8B, 0x4C, 0x10, 0x26, 0x8B, 0x34, 0x89, 0x76, 0xFC, 0x67, 0x03, 0x48, 0x38, 0x75, 0xED, 0x8B, 0xC1, 0x5E, 0xC9, 0xC2, 0x06, 0x00};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t30\nF\t10000000\tasks\t6\t__stdcall16near\t2\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const string tree = cb::translate::l2::to_json(*r.notes.at("asks").l2).dump();
    CB_CHECK(dt_has(tree, "near32"));   // (the argument)
    const std::size_t set = tree.find("\"node\":\"Assign\""), shift = tree.find("\"op\":\"<<\"");
    CB_CHECK(set != string::npos && shift != string::npos && set < shift);
    if (set == string::npos || shift == string::npos || shift < set) return;
    const string kept = tree.substr(set, shift - set);
    CB_CHECK(dt_has(kept, "\"space\":\"far\"") && !dt_has(kept, "near32"));
});

// NETDI's 45:02AE: a byte less 1, compared with 6 as a word without sign: an int in C, below zero when the byte is 0, where the word is FFFFh.
CB_TEST("decompile.decompiler.a_byte_less_one_is_compared_without_sign", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / les bx, [bp+6] / sub ah, ah / mov al, es:[bx] / dec ax / cmp ax, 6 / ja two / mov ax, 1 / jmp out / two: mov ax, 2 / out: pop bp / retf
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0xC4, 0x5E, 0x06, 0x2A, 0xE4, 0x26, 0x8A, 0x07, 0x48, 0x3D, 0x06, 0, 0x77, 0x05, 0xB8, 0x01, 0, 0xEB, 0x03, 0xB8, 0x02, 0, 0x5D, 0xCB};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t1b\nF\t10000000\tasks\t0\t__cdecl16far\t2\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "(uint2)(") ? string() : text, string());
});

// A half of a four-byte local compared without a sign: its type in the tree is its own and not the comparison's, or the C compares it with one (WINFILE's 8:093A:
// the place -6 was taken for one below 5, and File Manager called what stands before its table).
CB_TEST("decompile.decompiler.a_half_compared_without_sign_has_its_own_type", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // mov eax, [410h] / mov [bp-4], eax / g(&[bp-4]) / cmp word [bp-2], 5 / jnc out / [420h] = word [[bp-2] * 14 + 0E5Ch] /
    // out: g(&[bp-4]) / leave / ret
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x04, 0x66, 0xA1, 0x10, 0x04, 0x66, 0x89, 0x46, 0xFC, 0x8D, 0x46, 0xFC, 0x50, 0xE8, 0x3B, 0, 0x83, 0x7E, 0xFE,
                      0x05, 0x73, 0x0B, 0x6B, 0x5E, 0xFE, 0x0E, 0x8B, 0x87, 0x5C, 0x0E, 0xA3, 0x20, 0x04, 0x8D, 0x46, 0xFC, 0x50, 0xE8, 0x23, 0, 0xC9, 0xC3};
    code.resize(0x50, 0x90);
    for (const int x : {0x55, 0x8B, 0xEC, 0x5D, 0xC2, 0x02, 0x00}) code.push_back(static_cast<std::uint8_t>(x));   // g
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t57\nF\t10000000\tasks\t0\t__cdecl16near\t2\nF\t10000050\tg\t2\t__stdcall16near\t2\n");
    const dc::RunOptions asking{.l2 = true, .write = false};
    const auto r = dc::Decompiler(c).run(f.description, {}, asking);
    CB_CHECK(r.notes.at("asks").l2 != nullptr);
    const Json tree = cb::translate::l2::to_json(*r.notes.at("asks").l2);
    int halves = 0;
    const auto look = [&](const auto& self, const Json& n) -> void {
        if (n.is_object() && n.value("node", "") == "Binary" && (n.value("op", "") == "<" || n.value("op", "") == "<="))
            for (const char* side : {"left", "right"})
                if (const Json& x = n.at(side); x.value("node", "") == "Select") {
                    ++halves;
                    const Json type = x.value("type", Json::object());
                    CB_CHECK_EQ(type.value("kind", "") == "u16" || type.value("name", "") == "xunknown2" ? string() : r.texts.at("asks") + type.dump(), string());
                }
        for (const Json& child : n)
            if (child.is_structured()) self(self, child);
    };
    look(look, tree);
    CB_CHECK_EQ(halves == 1 ? string() : r.texts.at("asks"), string());
});

// Two arguments pushed as one 32-bit number that starts inside an array of two words and goes past its end (SETUPX's 5:6BF8): the number itself, not what it
// points to. Windows 95 failed at its first start, and its folders kept their short names.
CB_TEST("decompile.decompiler.a_number_past_the_end_of_a_small_array_is_the_number", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // get(&[bp-4]) / find([bp+6], &[bp-8], [bp-4]) / when 0: take(1, word [bp-8], dword [bp-6]) / take(2, the same) / get([bp-4])
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x56, 0x8D, 0x46, 0xFC, 0x50, 0xE8, 0x72, 0x00, 0xFF, 0x76, 0xFC, 0x8D, 0x46, 0xF8, 0x50, 0xFF, 0x76,
                            0x06, 0xE8, 0x85, 0x00, 0x0B, 0xC0, 0x75, 0x16, 0x66, 0xFF, 0x76, 0xFA, 0xFF, 0x76, 0xF8, 0x6A, 0x01, 0xE8, 0x65, 0x00, 0x66, 0xFF, 0x76,
                            0xFA, 0xFF, 0x76, 0xF8, 0x6A, 0x02, 0xE8, 0x59, 0x00, 0xFF, 0x76, 0xFC, 0xE8, 0x43, 0x00, 0x5E, 0xC9, 0xC2, 0x04, 0x00, 0xCC, 0xCC, 0xCC,
                            0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
                            0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
                            0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0x33, 0xC0, 0xC2, 0x02, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
                            0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0x33, 0xC0, 0xC2, 0x08, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0x33,
                            0xC0, 0xC2, 0x06, 0x00};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\ta5\nF\t10000000\tasks\t4\t__stdcall16near\t2\nF\t10000080\tget\t2\t__stdcall16near\t2\n"
                                          "F\t10000090\ttake\t8\t__stdcall16near\t2\nF\t100000a0\tfind\t6\t__stdcall16near\t2\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "stack0xfff8 >> 0x10") && !dt_has(text, "*)stack0xfff8") ? string() : text, string());
});

// Task Manager of Windows NT 4.0 showed 143% CPU: what _allmul and _alldiv gave back was half of it.
CB_TEST("decompile.decompiler.the_helpers_for_64_bit_numbers_are_operators", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    cb::Bytes code{0x6A, 0x00, 0x6A, 0x64, 0xFF, 0x74, 0x24, 0x10, 0xFF, 0x74, 0x24, 0x10,   // push 0 / push 100 / push [esp + 10h] twice: the first argument
               0xE8, 0x6F, 0x00, 0x00, 0x00,                                             // call _allmul (1080h)
               0xFF, 0x74, 0x24, 0x10, 0xFF, 0x74, 0x24, 0x10, 0x52, 0x50,               // push [esp + 10h] twice: the second / push edx / push eax
               0xE8, 0x70, 0x00, 0x00, 0x00,                                             // call _alldiv (1090h)
               0xB1, 0x03,                                                               // mov cl, 3
               0xE8, 0x79, 0x00, 0x00, 0x00,                                             // call _allshr (10A0h)
               0xC2, 0x10, 0x00};                                                        // ret 10h
    code.resize(0xB0, 0xC3);
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\tb0\nF\t10000000\task\t16\t__stdcall\t4\nF\t10000080\t_allmul\t16\nF\t10000090\t_alldiv\t16\nF\t100000a0\t_allshr\t0\nresultread\t10000000\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("ask");
    CB_CHECK_EQ(!dt_has(text, "_allmul(") && !dt_has(text, "_alldiv(") && !dt_has(text, "_allshr(") && dt_has(text, "(int8)(") && dt_has(text, "* 100") && dt_has(text, "/ (int8)CONCAT44(") && dt_has(text, ">> 3") ? string() : text, string());
});

// Performance Monitor of Windows NT 4.0 drew its lines with a scale of 0: _CIpow has its numbers on the x87 stack, and was called with none.
CB_TEST("decompile.decompiler.mathematics_on_the_x87_stack_has_its_numbers", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    cb::Bytes code{0xDD, 0x44, 0x24, 0x04, 0xDD, 0x44, 0x24, 0x0C,   // fld qword [esp + 4] / fld qword [esp + 0Ch]
                   0xE8, 0x73, 0x00, 0x00, 0x00,                     // call _CIpow (1080h)
                   0xE8, 0x7E, 0x00, 0x00, 0x00,                     // call _CIacos (1090h)
                   0x8B, 0x44, 0x24, 0x14, 0xD9, 0x18,               // mov eax, [esp + 14h] / fstp dword [eax]
                   0xC2, 0x14, 0x00};                                // ret 14h
    code.resize(0xB0, 0xC3);
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\tb0\nF\t10000000\task\t20\t__stdcall\nF\t10000080\t_CIpow\t0\nF\t10000090\t_CIacos\t0\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("ask");
    CB_CHECK_EQ(!dt_has(text, "_CIpow(") && !dt_has(text, "_CIacos(") && !dt_has(text, "extraout") && dt_has(text, "pow(") && dt_has(text, "acos(") ? string() : text, string());
});

// WINHLP32's 41210C: a word of a record, copied and never counted with, compared with FFFFh. Written as an unsigned number it is never -1, and the C compiler
// left the test out: Windows 95's first start said it could not open WINDOWS.CNT.
CB_TEST("decompile.decompiler.a_word_of_no_known_kind_can_be_minus_one", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // mov eax, [esp+4] / mov ecx, [esp+8] / mov dx, [ecx] / mov [ecx+9], dx / mov dx, [ecx+7] / mov [eax+9], dx / cmp word [ecx+9], -1 / jne no /
    // mov eax, 1 / ret 8 / no: xor eax, eax / ret 8
    const cb::Bytes code = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x4C, 0x24, 0x08, 0x66, 0x8B, 0x11, 0x66, 0x89, 0x51, 0x09, 0x66, 0x8B, 0x51, 0x07, 0x66, 0x89, 0x50, 0x09,
                            0x66, 0x83, 0x79, 0x09, 0xFF, 0x75, 0x08, 0xB8, 0x01, 0, 0, 0, 0xC2, 0x08, 0, 0x33, 0xC0, 0xC2, 0x08, 0};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t2b\nF\t10000000\tasks\t8\t__stdcall\t4\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "(int2)a2->f_9 == -1") || dt_has(text, "a2->f_9 == 0xffff") ? string() : text, string());
});

// MPLAYER's 411120: a rectangle's bottom kept in a register while the same rectangle is filled anew. Nothing reads what the second call left there, and the C took
// the bottom from the rectangle after it: two lines were drawn in another window's place.
CB_TEST("decompile.decompiler.a_field_kept_over_a_call_that_fills_the_structure_again_is_a_variable", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // int r[4]; f(r); b = r[3] - 1Ah; g(b); f(r); g(b + 1); return r[0];
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x53, 0x8D, 0x45, 0xF0, 0x50, 0xE8, 0xF0, 0x0F, 0, 0, 0x8B, 0x5D, 0xFC, 0x83, 0xEB, 0x1A, 0x53, 0xE8, 0xE4, 0x1F, 0, 0,
                            0x8D, 0x45, 0xF0, 0x50, 0xE8, 0xDB, 0x0F, 0, 0, 0x43, 0x53, 0xE8, 0xD4, 0x1F, 0, 0, 0x8B, 0x45, 0xF0, 0x5B, 0xC9, 0xC3};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nX\t10001000\tfills\t4\nX\t10002000\tdraws\t4\nbytes\t10000000\t" +
                                          cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t32\nF\t10000000\tasks\t0\t__cdecl\t4\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    const std::size_t again = text.find("fills(", text.find("fills(") + 1), drawn = text.find("draws(", again == string::npos ? 0 : again);
    CB_CHECK(again != string::npos && drawn != string::npos);
    CB_CHECK_EQ(text.substr(drawn, text.find(';', drawn) - drawn).find("Stack_") == string::npos ? string() : text, string());
});

// RICHED32's sub_0140C5: a local compared with its sign, one byte of which is used on its own later. It is declared a word of no known kind, unsigned in C, and
// without its cast it was never below 0: after Enter the text lost its font.
CB_TEST("decompile.decompiler.a_local_declared_without_sign_is_compared_with_it", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // x = *a1; if (x == a2) x = -1; if (x < 0) return 1; ((char *)&x)[3] = a2; g((char *)&x + 3); return 0
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x8B, 0x45, 0x08, 0x8B, 0x08, 0x89, 0x4D, 0xF8, 0x3B, 0x4D, 0x0C, 0x75, 0x07, 0xC7, 0x45, 0xF8, 0xFF, 0xFF, 0xFF, 0xFF,
                      0x83, 0x7D, 0xF8, 0x00, 0x7C, 0x15, 0x8A, 0x45, 0x0C, 0x88, 0x45, 0xFB, 0x8D, 0x45, 0xFB, 0x50, 0xE8, 0x11, 0, 0, 0, 0x33, 0xC0, 0xC9, 0xC2, 0x08, 0,
                      0xB8, 0x01, 0, 0, 0, 0xC9, 0xC2, 0x08, 0};
    code.resize(0x40, 0x90);
    for (const int x : {0xC2, 0x04, 0x00}) code.push_back(static_cast<std::uint8_t>(x));   // g
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t43\nF\t10000000\tasks\t8\t__stdcall\t4\nF\t10000040\tg\t4\t__stdcall\t4\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "xunknown4 axStack_c [2];") && dt_has(text, "(int4)axStack_c[0] < 0") ? string() : text, string());
});

// OPENGL32's sub_09B048: the address of a table is read as a float and left in EAX. A C function that returns a float leaves it in ST0: what highlights
// were drawn with was not there, and everything was white.
CB_TEST("decompile.decompiler.a_float_left_in_eax_is_given_back_as_its_bits", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // mov ecx, [esp+4] / fld [esp+8] / fmul [ecx] / fstp [ecx] / mov eax, [esp+8] / ret
    cb::Bytes code = {0x8B, 0x4C, 0x24, 0x04, 0xD9, 0x44, 0x24, 0x08, 0xD8, 0x09, 0xD9, 0x19, 0x8B, 0x44, 0x24, 0x08, 0xC3};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    for (const char* result : {"", "\t-1"}) {   // (a function of which no result is said)
        cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                              "\t0\t11\nF\t10000000\ttable" + result + "\n");
        const string text = dc::Decompiler(c).run(f.description).texts.at("table");
        CB_CHECK_EQ(text.find("float4 __cdecl table") == string::npos && text.find("float4 table") == string::npos && dt_has(text, "uint4 ") ? string() : text, string());
    }
});

// A variable that is a float at one place and a number or an address at another keeps its bits: C has no cast from one to the other, or makes another number of
// it. (OPENGL32's and SSPIPES' C did not compile.)
CB_TEST("decompile.decompiler.a_float_used_as_a_number_or_an_address_keeps_its_bits", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    const auto tree = [&](const cb::Bytes& code, const char* length) {
        cb::fs::write_file(f.dir.path() / "describe.bin", code);
        cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t" + length +
                                              "\nF\t10000000\tasks\t4\t__cdecl\t4\n");
        const dc::Run run = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = true, .write = false});
        const auto& l2 = run.notes.at("asks").l2;
        return l2 == nullptr ? run.texts.at("asks") : cb::translate::l2::to_json(*l2).dump();
    };
    const auto has_once = [](const string& text, std::string_view what) { return text.find(what) != string::npos && text.find(what) == text.rfind(what); };
    // p = *a1; a1[1] = *p; (fild) ((float *)a1)[2] = (the number p is)
    const string address = tree({0x83, 0xEC, 0x04, 0x8B, 0x4C, 0x24, 0x08, 0x8B, 0x01, 0x89, 0x04, 0x24, 0x8A, 0x10, 0x88, 0x51, 0x04, 0xDB, 0x04, 0x24, 0xD9, 0x59, 0x08, 0x83, 0xC4, 0x04, 0xC3}, "1b");
    std::size_t made = address.find(R"("value":{"node":"Cast")");   // the last value stored: a float, of a number, of the pointer
    for (std::size_t next = made; next != string::npos; next = address.find(R"("value":{"node":"Cast")", next + 1)) made = next;
    const string stored = made == string::npos ? string() : address.substr(made, address.find("origin", made) - made);
    CB_CHECK_EQ(dt_has(stored, "f32") && dt_has(stored, "i32") && dt_has(stored, R"("kind":"ptr")") && !dt_has(stored, "bitcast") ? string() : address, string());
    // f = a1[0] * a1[1], stored, used twice as a float, then `a1 + f * 4` with its bits
    const string number = tree({0x83, 0xEC, 0x04, 0x8B, 0x4C, 0x24, 0x08, 0xD9, 0x01, 0xD8, 0x49, 0x04, 0xD9, 0x5C, 0x24, 0x00, 0xD9, 0x44, 0x24, 0x00, 0xD8, 0x49, 0x08, 0xD9, 0x59,
                                0x08, 0xD9, 0x44, 0x24, 0x00, 0xD8, 0x49, 0x0C, 0xD9, 0x59, 0x0C, 0x8B, 0x44, 0x24, 0x00, 0x8D, 0x04, 0x81, 0x83, 0xC4, 0x04, 0xC3}, "2f");
    CB_CHECK_EQ(has_once(number, R"("conv":"bitcast")") ? string() : number, string());
});

// The processor's table of interrupts is six bytes, how long it is and where: every HAL of Windows NT 4 reads the address, of which the last two bytes were lost.
CB_TEST("decompile.decompiler.the_address_of_the_interrupt_table_is_whole", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // sub esp, 8 / sidt [esp] / mov eax, [esp+2] / add esp, 8 / ret
    cb::fs::write_file(f.dir.path() / "describe.bin", cb::Bytes{0x83, 0xEC, 0x08, 0x0F, 0x01, 0x0C, 0x24, 0x8B, 0x44, 0x24, 0x02, 0x83, 0xC4, 0x08, 0xC3});
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\tf\nF\t10000000\ttable\t0\t__cdecl\t4\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("table");
    CB_CHECK_EQ(dt_has(text, "sidt()") && dt_has(text, ">> 0x10") && !dt_has(text, "Stack_") ? string() : text, string());
});

// SETUPX's 22:46C6: a loop's character begins as a buffer's first, read there, and is each next one after: a variable of its own. As the buffer's first byte, it was
// written there each time round.
CB_TEST("decompile.decompiler.a_loops_character_is_not_the_buffers_first", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // g(buf); for (p = buf; *p && *p != 0x2e; p++) ; g(buf); return p -- the first byte read as [bp-10h], the others through SI
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x56, 0x8D, 0x46, 0xF0, 0x50, 0xE8, 0x32, 0, 0x8D, 0x76, 0xF0, 0x80, 0x7E, 0xF0, 0, 0x74, 0x0D, 0x36, 0x80, 0x3C, 0x2E, 0x74, 0x07,
                      0x46, 0x36, 0x80, 0x3C, 0, 0x75, 0xF3, 0x8D, 0x46, 0xF0, 0x50, 0xE8, 0x15, 0, 0x8B, 0xC6, 0x5E, 0xC9, 0xC3};
    code.resize(0x40, 0x90);
    for (const int x : {0x55, 0x8B, 0xEC, 0x5D, 0xC2, 0x02, 0x00}) code.push_back(static_cast<std::uint8_t>(x));   // g
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t47\nF\t10000000\tasks\t0\t__cdecl16near\t2\nF\t10000040\tg\t2\t__stdcall16near\t2\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "cVar1 = psVar2->f_0;") && !dt_has(text, "f_0 = psVar2") ? string() : text, string());
});

// PROGMAN's 3:0638 finds the end of a list of texts: a loop that begins with `inc si` and tests the character before it. The value SI comes round with and the
// next begin at one address; typed as a structure's pointer, both were one variable, and the character tested was the one after.
CB_TEST("decompile.decompiler.a_loop_that_begins_with_a_step_tests_the_character_before_it", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x57, 0x56, 0x8B, 0x56, 0x04, 0x8B, 0xF2, 0x80, 0x3C, 0x00, 0x74, 0x09, 0x46, 0x80, 0x7C, 0xFF, 0x00, 0x74, 0xF4, 0xEB, 0xF7,
                      0x8B, 0xFA, 0x8A, 0x05, 0x47, 0x88, 0x04, 0x46, 0x0A, 0xC0, 0x75, 0xF6, 0x88, 0x04, 0x52, 0xE8, 0x16, 0x00, 0x5E, 0x5F, 0xC9, 0xC2, 0x02, 0x00};
    code.resize(0x40, 0x90);
    for (const int x : {0x55, 0x8B, 0xEC, 0x5D, 0xC2, 0x02, 0x00}) code.push_back(static_cast<std::uint8_t>(x));   // g
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t47\nF\t10000000\tasks\t2\t__stdcall16near\t2\nF\t10000040\tg\t2\t__stdcall16near\t2\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "pcVar1 = pcVar5;") && dt_has(text, "while (*pcVar1 != '\\0');") && !dt_has(text, "f_1") ? string() : text, string());
});

// LZEXPAND's LZCOPY: `mov si, [bp+4]`, SI given another value on one way and used after both. That is the parameter given another value. The offset of a far
// pointer moved on beside its segment (SETUPX's 5:9668) is not: it stays a variable of its own.
CB_TEST("decompile.decompiler.a_word_parameter_moved_to_a_register_is_the_parameter", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    const auto text_of = [&](cb::Bytes code, const string& words) {
        Fixture f;
        dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
        c.settings.program = program;
        c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
        if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
        code.resize(0x40, 0x90);
        for (const int x : {0x55, 0x8B, 0xEC, 0x5D, 0xC2, 0x02, 0x00}) code.push_back(static_cast<std::uint8_t>(x));   // g
        cb::fs::write_file(f.dir.path() / "describe.bin", code);
        cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                              "\t0\t47\nF\t10000000\tasks\t" + words + "\t__stdcall16near\t2\nF\t10000040\tg\t2\t__stdcall16near\t2\n");
        return dc::Decompiler(c).run(f.description).texts.at("asks");
    };
    // push bp / mov bp, sp / push si / mov si, [bp+4] / cmp si, 400h / jl on / mov si, [si+10h] / on: push si / call g / pop si / pop bp / ret 2
    const string word = text_of({0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x76, 0x04, 0x81, 0xFE, 0, 0x04, 0x7C, 0x03, 0x8B, 0x74, 0x10, 0x56, 0xE8, 0x2C, 0, 0x5E, 0x5D, 0xC2, 0x02, 0}, "2");
    CB_CHECK_EQ(dt_has(word, "g(a1);") && !dt_has(word, "= a1;") ? string() : word, string());
    // push bp / mov bp, sp / push si / mov si, [bp+4] / mov es, [bp+6] / again: cmp byte ptr es:[si], 0 / je out / inc si / jmp again / out: push si / call g / ..
    const string far_offset = text_of({0x55, 0x8B, 0xEC, 0x56, 0x8B, 0x76, 0x04, 0x8E, 0x46, 0x06, 0x26, 0x80, 0x3C, 0, 0x74, 0x03, 0x46, 0xEB, 0xF7, 0x56, 0xE8, 0x29, 0, 0x5E, 0x5D, 0xC2, 0x04, 0}, "4");
    CB_CHECK_EQ(dt_has(far_offset, "a1_00 = (char *)a1;") ? string() : far_offset, string());
});

// SETUPX's 4:1036 keeps a table of far pointers in its frame: `mov [bp-6], ds` is half of one, no place DS is saved in, and its store was cut.
CB_TEST("decompile.decompiler.the_segment_of_a_far_pointer_kept_in_a_local_is_stored", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / sub sp, 8 / mov word ptr [bp-8], 1111h / mov [bp-6], ds / lea ax, [bp-8] / push ax / call g / leave / ret
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0xC7, 0x46, 0xF8, 0x11, 0x11, 0x8C, 0x5E, 0xFA, 0x8D, 0x46, 0xF8, 0x50, 0xE8, 0x2B, 0, 0xC9, 0xC3};
    code.resize(0x40, 0x90);
    for (const int x : {0x55, 0x8B, 0xEC, 0x5D, 0xC2, 0x02, 0x00}) code.push_back(static_cast<std::uint8_t>(x));   // g
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t47\nF\t10000000\tasks\t0\t__cdecl16near\t2\nF\t10000040\tg\t2\t__stdcall16near\t2\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "= unaff_DS;") ? string() : text, string());
    // The same in an exported function, whose DS came through AX, `push ds / pop ax / .. / push ds / mov ds, ax`: a class filled in, registered, its name changed and
    // registered again, `mov [bp-4], ds` before each (OLECLI's 2:0000: the name had no segment)
    code = {0x1E, 0x58, 0x90, 0x45, 0x55, 0x8B, 0xEC, 0x1E, 0x8E, 0xD8, 0x83, 0xEC, 0x1C, 0xC7, 0x46, 0xE6, 0x28, 0x0C, 0x2B, 0xC0, 0x89, 0x46, 0xE4, 0x89, 0x46, 0xF8,
            0xC7, 0x46, 0xFA, 0x54, 0, 0x8C, 0x5E, 0xFC, 0x8D, 0x46, 0xE4, 0x16, 0x50, 0xE8, 0x56, 0, 0x0B, 0xC0, 0x74, 0x10, 0xC7, 0x46, 0xFA, 0x63, 0, 0x8C,
            0x5E, 0xFC, 0x8D, 0x46, 0xE4, 0x16, 0x50, 0xE8, 0x42, 0, 0x4D, 0x4D, 0x8B, 0xE5, 0x1F, 0x5D, 0x4D, 0xC3};
    code.resize(0x80, 0x90);
    for (const int x : {0x55, 0x8B, 0xEC, 0x5D, 0xC2, 0x04, 0x00}) code.push_back(static_cast<std::uint8_t>(x));   // g
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t87\nF\t10000000\tasks\t0\t__cdecl16near\t2\nF\t10000080\tg\t4\t__stdcall16near\t2\n");
    const string exported = dc::Decompiler(c).run(f.description).texts.at("asks");
    const auto stored = exported.find("= unaff_DS;");
    CB_CHECK_EQ(stored != string::npos && exported.find("= unaff_DS;", stored + 1) != string::npos ? string() : exported, string());
});

// DS given another segment register's value for an interrupt is that register's, and is handed to it (SETUPX's 24:0216: `push ss / pop ds / int 21h`).
CB_TEST("decompile.decompiler.an_interrupt_is_given_the_segment_put_in_ds", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / sub sp, 20h / push ds / mov ax, ss / mov ds, ax / lea dx, [bp-20h] / mov ah, 1Ah / int 21h / pop ds / leave / ret
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20, 0x1E, 0x8C, 0xD0, 0x8E, 0xD8, 0x8D, 0x56, 0xE0, 0xB4, 0x1A, 0xCD, 0x21, 0x1F, 0xC9, 0xC3};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t15\nF\t10000000\tasks\t0\t__cdecl16near\t2\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "unaff_DI,unaff_SS)") ? string() : text, string());
    // push di / push si / xchg di, si / mov ah, 59h / xor bx, bx / int 21h / pop si / pop di / ret (neither is one's argument: SETUPX's 22:36C0)
    code = {0x57, 0x56, 0x87, 0xFE, 0xB4, 0x59, 0x33, 0xDB, 0xCD, 0x21, 0x5E, 0x5F, 0xC3};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\td\nF\t10000000\tasks\t0\t__cdecl16near\t2\n");
    const string kept = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(kept, "int21(") && !dt_has(kept, "unaff_SI") ? string() : kept, string());
});

// What an interrupt left in a flag or register is read before the next call, which may take an interrupt of its own and write over it (SETUPX's 22:379A: DOS's
// "no more files" was read after the disk transfer address was put back, and Setup listed one file until memory was gone).
CB_TEST("decompile.decompiler.what_an_interrupt_left_is_read_before_the_next_call", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    const auto of = [&](const cb::Bytes& code, const char* other) {
        cb::fs::write_file(f.dir.path() / "describe.bin", code);
        cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t" +
                                              std::format("{:x}", code.size()) + "\nF\t10000000\tasks\t0\t__cdecl16near\t2\nF\t" + other + "\tother\t0\t__cdecl16near\t2\n");
        return dc::Decompiler(c).run(f.description).texts.at("asks");
    };
    // enter 6, 0 / mov ah, 4Fh / int 21h / sbb ax, ax / mov [bp-6], ax / call other / mov ax, [bp-6] / leave / ret; other: mov ah, 2Fh / int 21h / ret
    const string flag = of({0xC8, 6, 0, 0, 0xB4, 0x4F, 0xCD, 0x21, 0x1B, 0xC0, 0x89, 0x46, 0xFA, 0xE8, 5, 0, 0x8B, 0x46, 0xFA, 0xC9, 0xC3, 0xB4, 0x2F, 0xCD, 0x21, 0xC3}, "10000015");
    CB_CHECK_EQ(flag.find("int_CF") < flag.find("other(") && dt_has(flag, "other(") ? string() : flag, string());
    // mov ah, 4Fh / int 21h / call other / mov ax, si / ret: the register itself
    const string kept = of({0xB4, 0x4F, 0xCD, 0x21, 0xE8, 3, 0, 0x8B, 0xC6, 0xC3, 0xB4, 0x2F, 0xCD, 0x21, 0xC3}, "1000000a");
    const std::size_t read = kept.find("= int_SI;");
    CB_CHECK_EQ(read < kept.find("other(") && dt_has(kept, "other(") ? string() : kept, string());
});

// A DOS service that leaves ES alone: ES after it is what the interrupt before left (SETUPX's 22:36EC, which sets a disk transfer address and returns the old).
CB_TEST("decompile.decompiler.a_segment_a_dos_service_leaves_alone_is_the_one_before_it", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // enter 0, 0 / mov ah, 2Fh / int 21h / push ds / lds dx, [bp+4] / mov ah, 1Ah / int 21h / pop ds / mov dx, es / xchg ax, bx / leave / ret 4
    const cb::Bytes code = {0xC8, 0, 0, 0, 0xB4, 0x2F, 0xCD, 0x21, 0x1E, 0xC5, 0x56, 0x04, 0xB4, 0x1A, 0xCD, 0x21, 0x1F, 0x8C, 0xC2, 0x93, 0xC9, 0xC2, 4, 0};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t18\nF\t10000000\tasks\t4\t__stdcall16near\t4\nO\t1000000e\t10000000\t0\t__int16keepseg\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    const std::size_t read = text.find("int_ES"), second = text.rfind("int21");
    CB_CHECK_EQ(read < second && text.rfind("int_ES") < second && dt_has(text, "0x1a") ? string() : text, string());
});

// A DPMI service that hands nothing back: the next takes the same registers (DIBENG's 2:00BA, a descriptor read and written back).
CB_TEST("decompile.decompiler.the_registers_a_dpmi_service_leaves_alone_are_the_next_ones_too", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // enter 8, 0 / push di / mov bx, [bp+4] / lea di, [bp-8] / mov ax, ss / mov es, ax / mov ax, 0Bh / int 31h / or byte [bp-2], 40h / mov ax, 0Ch / int 31h /
    // pop di / leave / ret 2
    const cb::Bytes code = {0xC8, 8, 0, 0, 0x57, 0x8B, 0x5E, 0x04, 0x8D, 0x7E, 0xF8, 0x8C, 0xD0, 0x8E, 0xC0, 0xB8, 0x0B, 0, 0xCD, 0x31,
                            0x80, 0x4E, 0xFE, 0x40, 0xB8, 0x0C, 0, 0xCD, 0x31, 0x5F, 0xC9, 0xC2, 2, 0};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t22\nF\t10000000\tasks\t2\t__stdcall16near\t0\nO\t10000012\t10000000\t0\t__int16keepregs\n" +
                                          "O\t1000001b\t10000000\t0\t__int16keepregs\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    const std::size_t second = text.rfind("int31");
    CB_CHECK_EQ(second != string::npos && dt_has(text.substr(second), "Stack") && !dt_has(text, "int_BX") && !dt_has(text, "int_DX") ? string() : text, string());
});

// A register a function reads that nobody gives it, where any value does (Visual C++'s memmove): 0, for that function and no other.
CB_TEST("decompile.decompiler.a_register_known_at_one_function_is_known_there_only", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // twice: neg edx / and edx, 3 / mov eax, [esp + 4] / add eax, edx / ret
    const cb::Bytes one = {0xF7, 0xDA, 0x83, 0xE2, 0x03, 0x8B, 0x44, 0x24, 0x04, 0x03, 0xC2, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC};
    cb::Bytes code = one;
    code.insert(code.end(), one.begin(), one.end());
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t20\nF\t401000\tcopies\t0\nregat\t401000\tEDX\t0\nP\t401000\t-\t4\nF\t401010\tother\t0\nP\t401010\t-\t4\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    CB_CHECK_EQ(dt_has(texts.at("copies"), "EDX") || dt_has(texts.at("copies"), "& 3") ? texts.at("copies") : string(), string());
    CB_CHECK_EQ(dt_has(texts.at("other"), "EDX") ? string() : texts.at("other"), string());
});

// A result its callers read is given back, also when a call left it there or it is used for something else before (MFCANS32's `LocalAlloc(0x40, a1); return;`,
// called 156 times for the memory; MFC40's list that gives back the place its loop ended at).
CB_TEST("decompile.decompiler.a_result_its_callers_read_is_given_back", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // 401000: push [esp + 4] / push 40h / call [403000h] / ret;  401010: push 1 / call 401030 / test eax, eax / je +7 / mov [eax + 4], 1 / ret;  401030: mov eax, [403000h] / ret 4
    cb::Bytes code(0x40, 0xCC);
    const auto put = [&](std::size_t at, const cb::Bytes& bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0xFF, 0x74, 0x24, 0x04, 0x6A, 0x40, 0xFF, 0x15, 0x00, 0x30, 0x40, 0x00, 0xC3});
    put(0x10, {0x6A, 0x01, 0xE8, 0x19, 0x00, 0x00, 0x00, 0x85, 0xC0, 0x74, 0x07, 0xC7, 0x40, 0x04, 0x01, 0x00, 0x00, 0x00, 0xC3});
    put(0x30, {0xA1, 0x00, 0x30, 0x40, 0x00, 0xC2, 0x04, 0x00});
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    const string plain = "arch\tx86:LE:32:default:windows\nX\t403000\tLocalAlloc\t8\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                         "\t0\t40\nF\t401000\tpasses_on\t0\nP\t401000\t-\t4\nF\t401010\tused_before\t0\nF\t401030\tfinds\t4\n";
    const auto returns_nothing = [](const string& text) { return dt_has(text, "return;") || !dt_has(text, "return "); };
    cb::fs::write_text(f.description, plain);
    const auto before = dc::Decompiler(c).run(f.description).texts;
    CB_CHECK(returns_nothing(before.at("passes_on")));
    cb::fs::write_text(f.description, plain + "resultread\t401000\nresultread\t401010\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    CB_CHECK_EQ(returns_nothing(texts.at("passes_on")) ? texts.at("passes_on") : string(), string());
    CB_CHECK_EQ(returns_nothing(texts.at("used_before")) ? texts.at("used_before") : string(), string());
});

// KERNEL32's BFF7426D gives EAX back as it was: what its caller has there is the caller's result. And BFF9B860, a shift of 64 bits: by 0 it is the lower half alone.
CB_TEST("decompile.decompiler.eax_is_kept_over_a_call_that_keeps_it_and_a_double_shift_by_nothing_is_none", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    cb::Bytes code(0x80, 0xCC);
    const auto put = [&](std::size_t at, const cb::Bytes& bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x8B, 0x54, 0x24, 0x04, 0x50, 0xFF, 0x0A, 0x58, 0xC2, 0x04, 0x00});   // 401000: mov edx, [esp + 4] / push eax / dec [edx] / pop eax / ret 4
    // 401020: mov eax, [esp + 4] / or al, 1 / push 403000h / call 401000 / ret 4
    put(0x20, {0x8B, 0x44, 0x24, 0x04, 0x0C, 0x01, 0x68, 0x00, 0x30, 0x40, 0x00, 0xE8, 0xD0, 0xFF, 0xFF, 0xFF, 0xC2, 0x04, 0x00});
    // 401040: mov ecx, [esp + 0Ch] / and ecx, 1Fh / mov eax, [esp + 4] / mov edx, [esp + 8] / shrd eax, edx, cl / ret 0Ch
    put(0x40, {0x8B, 0x4C, 0x24, 0x0C, 0x83, 0xE1, 0x1F, 0x8B, 0x44, 0x24, 0x04, 0x8B, 0x54, 0x24, 0x08, 0x0F, 0xAD, 0xD0, 0xC2, 0x0C, 0x00});
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t80\nF\t401000\tleaves\t4\t__keepseax\nF\t401020\tholds\t4\nF\t401040\tshifts\t12\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    CB_CHECK_EQ(dt_has(texts.at("leaves"), "void leaves(") && !dt_has(texts.at("leaves"), "EAX") ? string() : texts.at("leaves"), string());
    CB_CHECK_EQ(dt_has(texts.at("holds"), "| 1") && !dt_has(texts.at("holds"), "= leaves(") ? string() : texts.at("holds"), string());
    CB_CHECK_EQ(dt_has(texts.at("shifts"), "(a2 << 1) << 0x1f - ") && !dt_has(texts.at("shifts"), "0x20 - ") ? string() : texts.at("shifts"), string());
});

// A result of 64 bits is one number (KERNEL32's BFF76994; both halves of QUARTZ's products), and a call of _adj_fdiv_m64 changes no register (QUARTZ's 7D0D773C).
CB_TEST("decompile.decompiler.nothing_is_read_from_a_register_as_a_call_left_it", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    cb::Bytes code(0x80, 0xCC);
    const auto put = [&](std::size_t at, const cb::Bytes& bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    // 401000: mov eax, [esp + 4] / add eax, [esp + 0Ch] / mov edx, [esp + 8] / adc edx, [esp + 10h] / ret 10h
    put(0x00, {0x8B, 0x44, 0x24, 0x04, 0x03, 0x44, 0x24, 0x0C, 0x8B, 0x54, 0x24, 0x08, 0x13, 0x54, 0x24, 0x10, 0xC2, 0x10, 0x00});
    // 401020: push 0 / push 1 / push 2 / push 3 / call 401000 / mov [403000h], eax / mov [403004h], edx / ret
    put(0x20, {0x6A, 0, 0x6A, 1, 0x6A, 2, 0x6A, 3, 0xE8, 0xD3, 0xFF, 0xFF, 0xFF, 0xA3, 0, 0x30, 0x40, 0, 0x89, 0x15, 0x04, 0x30, 0x40, 0, 0xC3});
    // 401050: mov edx, [esp + 4] / push 40000000h / push 0 / call [403010h] / mov dword ptr [edx], 1 / ret 4
    put(0x50, {0x8B, 0x54, 0x24, 0x04, 0x68, 0, 0, 0, 0x40, 0x6A, 0, 0xFF, 0x15, 0x10, 0x30, 0x40, 0, 0xC7, 0x02, 1, 0, 0, 0, 0xC2, 0x04, 0});
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    const string plain = "arch\tx86:LE:32:default:windows\nI\t403010\t_adj_fdiv_m64\t8\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t80\n";
    cb::fs::write_text(f.description, plain + "F\t401000\tadds\t16\t\t8\nF\t401020\tcalls\t0\nF\t401050\tdivides\t4\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    CB_CHECK_EQ(dt_has(texts.at("adds"), "int8 adds(") ? string() : texts.at("adds"), string());
    for (const char* const name : {"calls", "divides"}) CB_CHECK_EQ(dt_has(texts.at(name), "extraout") ? texts.at(name) : string(), string());
    CB_CHECK_EQ(dt_has(texts.at("divides"), "*(xunknown4 *)a1 = 1;") ? string() : texts.at("divides"), string());
});

// -0x80000000 is an unsigned number in C: a comparison with it has to say that it is an int (COMCTL32's BFEE6B24).
CB_TEST("decompile.decompiler.the_least_int_is_compared_with_its_sign", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // mov ecx, [esp + 4] / mov eax, 80000000h / cmp ecx, eax / jl the ret / mov eax, ecx / ret 4
    cb::Bytes code = {0x8B, 0x4C, 0x24, 0x04, 0xB8, 0x00, 0x00, 0x00, 0x80, 0x3B, 0xC8, 0x7C, 0x02, 0x8B, 0xC1, 0xC2, 0x04, 0x00};
    code.resize(0x20, 0xCC);
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t20\nF\t401000\tat_least\t4\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("at_least");
    CB_CHECK_EQ(dt_has(text, "(int4)-0x80000000") ? string() : text, string());
});

// A function that leaves EAX as it was on a way out gives nothing, and the one that ends with a call of it neither (GDI32's BFF497EB and BFF495C6: both gave back
// an `in_EAX` nobody had set).
CB_TEST("decompile.decompiler.a_function_said_to_give_nothing_is_void", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // 401000: cmp [esp + 4], 0 / je +9 / mov eax, [esp + 4] / mov [403000h], eax / (4) ret 4;  401020: push [esp + 4] / call 401000 / ret 4
    cb::Bytes code(0x40, 0xCC);
    const auto put = [&](std::size_t at, const cb::Bytes& bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0x83, 0x7C, 0x24, 0x04, 0x00, 0x74, 0x09, 0x8B, 0x44, 0x24, 0x04, 0xA3, 0x00, 0x30, 0x40, 0x00, 0xC2, 0x04, 0x00});
    put(0x20, {0xFF, 0x74, 0x24, 0x04, 0xE8, 0xD7, 0xFF, 0xFF, 0xFF, 0xC2, 0x04, 0x00});
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    const string plain = "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t40\nF\t401000\tstores\t4\nF\t401020\thands_on\t4\n";
    cb::fs::write_text(f.description, plain);
    CB_CHECK(dt_has(dc::Decompiler(c).run(f.description).texts.at("stores"), "in_EAX"));
    cb::fs::write_text(f.description, plain + "noresult\t401000\nnoresult\t401020\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    for (const char* const name : {"stores", "hands_on"}) {
        const string& text = texts.at(name);
        CB_CHECK_EQ(dt_has(text, string("void ") + name + "(") && !dt_has(text, "EAX") && (!dt_has(text, "return ")) ? string() : text, string());
    }
    CB_CHECK(dt_has(texts.at("stores"), "(int4 a1)") && dt_has(texts.at("hands_on"), "stores(a1);"));   // the argument is there still
});

// `mov eax,[slot] / ret`: the address of another module's variable (MFC's CRuntimeClass), read where the loader put it. It came out as the engine's made-up number.
CB_TEST("decompile.decompiler.an_import_as_a_value_is_what_its_slot_holds", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // 401000: mov eax, [403010h] / ret;  401010: mov eax, 0E0000010h / ret, a number of the program's own
    cb::Bytes code(0x20, 0xCC);
    const auto put = [&](std::size_t at, const cb::Bytes& bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x00, {0xA1, 0x10, 0x30, 0x40, 0x00, 0xC3});
    put(0x10, {0xB8, 0x10, 0x00, 0x00, 0xE0, 0xC3});
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nI\t40300c\tLocalAlloc\t8\nI\t403010\tclassCDocument\t-1\nbytes\t401000\t" +
                                          cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t20\nF\t401000\tits_class\t0\nF\t401010\tits_code\t0\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    CB_CHECK_EQ(dt_has(texts.at("its_class"), "return iRam00403010;") ? string() : texts.at("its_class"), string());
    CB_CHECK_EQ(dt_has(texts.at("its_code"), "Ram") ? texts.at("its_code") : string(), string());
});

// What follows an `int 3` is the function's, unless it is filler: the program stops there for a debugger and goes on (NETDI's 2:0688 closes its file after one).
CB_TEST("decompile.decompiler.a_function_goes_on_after_a_breakpoint", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // 401000: int 3 / mov dword ptr [403000h], 55h / ret;  401010: cmp dword ptr [esp + 4], 0 / jne +1 / ret / int 3 / (int 3s) / 401020: mov dword ptr [403000h], 66h / ret
    // 401030: cmp dword ptr [esp + 4], 0 / jne 40103F / mov eax, 1 / ret / nop / int 3; 401040, a function the engine is not told of: mov dword ptr [403000h], 77h / ret
    cb::Bytes code(0x50, 0xCC);
    const auto put = [&](std::size_t at, const cb::Bytes& bytes) { std::copy(bytes.begin(), bytes.end(), code.begin() + static_cast<std::ptrdiff_t>(at)); };
    put(0x01, {0xC7, 0x05, 0x00, 0x30, 0x40, 0x00, 0x55, 0x00, 0x00, 0x00, 0xC3});
    put(0x10, {0x83, 0x7C, 0x24, 0x04, 0x00, 0x75, 0x01, 0xC3});
    put(0x20, {0xC7, 0x05, 0x00, 0x30, 0x40, 0x00, 0x66, 0x00, 0x00, 0x00, 0xC3});
    put(0x30, {0x83, 0x7C, 0x24, 0x04, 0x00, 0x75, 0x08, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xC3, 0x90, 0x90, 0xCC});
    put(0x40, {0xC7, 0x05, 0x00, 0x30, 0x40, 0x00, 0x77, 0x00, 0x00, 0x00, 0xC3});
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t50\nF\t401000\tgoes_on\t0\nF\t401010\tstops\t0\nF\t401030\tpadded\t0\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    CB_CHECK_EQ(dt_has(texts.at("goes_on"), "0x55") ? string() : texts.at("goes_on"), string());
    CB_CHECK_EQ(dt_has(texts.at("stops"), "0x66") ? texts.at("stops") : string(), string());
    CB_CHECK_EQ(dt_has(texts.at("padded"), "0x77") ? texts.at("padded") : string(), string());
});

// A word of what one call left in a buffer, stored in a local another call is handed the address of: `mov eax, [buffer] / mov [length], ax`. Nobody had set the
// buffer, so what the call left there counted as nothing, and the stores were cut (the length of the path of Windows NT 4's event log).
CB_TEST("decompile.decompiler.a_part_of_what_a_call_left_is_stored", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push ebp / mov ebp, esp / sub esp, 20h / lea eax, [ebp-10h] / push eax / call fill / mov eax, [ebp-10h] / mov [ebp-18h], ax / mov [ebp-16h], ax /
    // lea ecx, [ebp-18h] / push ecx / call fill / mov esp, ebp / pop ebp / ret; at 40h, fill: ret 4
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x20, 0x8D, 0x45, 0xF0, 0x50, 0xE8, 0x31, 0x00, 0x00, 0x00, 0x8B, 0x45, 0xF0, 0x66, 0x89,
                      0x45, 0xE8, 0x66, 0x89, 0x45, 0xEA, 0x8D, 0x4D, 0xE8, 0x51, 0xE8, 0x1D, 0x00, 0x00, 0x00, 0x8B, 0xE5, 0x5D, 0xC3};
    code.resize(0x40, 0x90);
    code.insert(code.end(), {0xC2, 0x04, 0x00});
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t43\nF\t10000000\tputs\t0\t__stdcall\t4\nF\t10000040\tfill\t4\t__stdcall\t4\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    const string& text = texts.at("puts");
    CB_CHECK_EQ(dt_has(text, "Stack_1c = ") && dt_has(text, "Stack_1a = ") ? string() : text, string());
});

// A structure is cleared in a loop and a value from before it put into one of its fields: the value does not live in the field meanwhile. The loop's store was
// passed over where a block with a call lies right in front of it (SCSIPORT of Windows NT 4 cleared the request it had just put there, and NT stopped).
CB_TEST("decompile.decompiler.a_field_set_after_its_structure_is_cleared", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push ebp / mov ebp, esp / sub esp, 50h / push edi / lea edi, [ebp-50h] / call [10002000h] / mov ecx, [eax+60h] / mov edx, eax / xor eax, eax / rep stosd /
    // mov [ebp-2Ch], edx / je $+3 / nop / call [10002004h] / pop edi / mov esp, ebp / pop ebp / ret 8
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x50, 0x57, 0x8D, 0x7D, 0xB0, 0xFF, 0x15, 0x00, 0x20, 0x00, 0x10, 0x8B, 0x48, 0x60, 0x8B, 0xD0, 0x33,
                            0xC0, 0xF3, 0xAB, 0x89, 0x55, 0xD4, 0x74, 0x01, 0x90, 0xFF, 0x15, 0x04, 0x20, 0x00, 0x10, 0x5F, 0x8B, 0xE5, 0x5D, 0xC2, 0x08, 0x00};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t2c\nF\t10000000\tclears\t8\t__stdcall\t4\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    const string& text = texts.at("clears");
    const std::size_t cleared = text.find(" = 0;"), set = text.find("Stack_30 = ");
    CB_CHECK_EQ(cleared != string::npos && set != string::npos && cleared < set ? string() : text, string());
});

// The first entry of a list whose head is a variable is taken, and then the entry's own pointers write that variable: what was taken is the entry from before
// (SAMLIB's SamLookupNamesInDomain of Windows NT 4 freed the one after it).
CB_TEST("decompile.decompiler.an_entry_taken_out_of_a_list_on_the_stack_is_the_one_taken", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push ebp / mov ebp, esp / sub esp, 8 / push esi / lea eax, [ebp-8] / mov [ebp-8], eax / mov [ebp-4], eax / mov ecx, [ebp+8] / mov [ecx], eax /
    // call [10002000h] / mov esi, [ebp-8] / mov eax, [esi] / mov ecx, [esi+4] / mov [ecx], eax / mov [eax+4], ecx / mov eax, esi / pop esi / mov esp, ebp / pop ebp / ret 4
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x56, 0x8D, 0x45, 0xF8, 0x89, 0x45, 0xF8, 0x89, 0x45, 0xFC, 0x8B, 0x4D, 0x08, 0x89, 0x01, 0xFF, 0x15, 0x00, 0x20,
                            0x00, 0x10, 0x8B, 0x75, 0xF8, 0x8B, 0x06, 0x8B, 0x4E, 0x04, 0x89, 0x01, 0x89, 0x48, 0x04, 0x8B, 0xC6, 0x5E, 0x8B, 0xE5, 0x5D, 0xC2, 0x04, 0x00};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t31\nF\t10000000\ttakes\t4\t__stdcall\t4\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    const string& text = texts.at("takes");
    const std::size_t given = text.rfind("return ");
    CB_CHECK_EQ(given != string::npos && text.find("Stack", given) == string::npos ? string() : text, string());
});

// A loop that begins with its switch enters it with one value: until the cases are followed the jump looks like one through the table's first word, and the
// whole function was `(*table[0])()` (the C library's __strgtold12, in 14 programs of Windows NT 4.0).
CB_TEST("decompile.decompiler.a_switch_a_loop_enters_with_one_value_is_one", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // xor ecx, ecx / mov edx, [esp+4] / again: mov al, [edx] / inc edx / cmp ecx, 2 / ja none / jmp [ecx*4 + table] / 0: movzx ecx, al / and ecx, 3 / jmp again /
    // 1: mov ecx, 2 / jmp again / 2: mov eax, edx / ret / none: xor eax, eax / ret / nop / nop / table
    const cb::Bytes code = {0x33, 0xC9, 0x8B, 0x54, 0x24, 0x04, 0x8A, 0x02, 0x42, 0x83, 0xF9, 0x02, 0x77, 0x19, 0xFF, 0x24, 0x8D, 0x2C, 0x00,
                            0x00, 0x10, 0x0F, 0xB6, 0xC8, 0x83, 0xE1, 0x03, 0xEB, 0xE9, 0xB9, 0x02, 0x00, 0x00, 0x00, 0xEB, 0xE2, 0x8B, 0xC2,
                            0xC3, 0x33, 0xC0, 0xC3, 0x90, 0x90, 0x15, 0x00, 0x00, 0x10, 0x1D, 0x00, 0x00, 0x10, 0x24, 0x00, 0x00, 0x10};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t38\nF\t10000000\treads\t4\t__cdecl\t4\n");
    const auto texts = dc::Decompiler(c).run(f.description).texts;
    const string& text = texts.at("reads");
    CB_CHECK_EQ(text.find("switch") != string::npos || (text.find("== 1") != string::npos && text.find("Could not recover") == string::npos) ? string() : text, string());
});

// A DOS function reads the table of its switch through CS, which its address does not tell: the segment is the one it was found in (NET.EXE's 1233E lies in the
// one that begins at 12330; read as the 64K the address is in, its table was other bytes, and the function was lost).
CB_TEST("decompile.decompiler.a_dos_switch_reads_its_table_in_its_own_segment", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // 12340: mov bx, sp / mov bx, ss:[bx+2] / cmp bx, 3 / jae 12352 / add bx, bx / jmp cs:[bx+32h] / 12352: xor ax, ax / ret / three of mov ax, 51h.. / ret; the table
    cb::fs::write_file(f.dir.path() / "describe.bin",
                       cb::Bytes{0x8B, 0xDC, 0x36, 0x8B, 0x5F, 0x02, 0x83, 0xFB, 0x03, 0x73, 0x07, 0x03, 0xDB, 0x2E, 0xFF, 0xA7, 0x32, 0x00, 0x33, 0xC0, 0xC3,
                                 0xB8, 0x51, 0x00, 0xC3, 0xB8, 0x52, 0x00, 0xC3, 0xB8, 0x53, 0x00, 0xC3, 0x90, 0x25, 0x00, 0x29, 0x00, 0x2D, 0x00});
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Real Mode:default\nbytes\t12340\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t28\nreg\tDS\t2000\nF\t12340\tpicks\t0\t__cdecl16near\nregat\t12340\tCS\t1233\n");
    const auto text = dc::Decompiler(c).run(f.description).texts.at("picks");
    CB_CHECK_EQ(dt_has(text, "0x51") && dt_has(text, "0x52") && dt_has(text, "0x53") ? string() : text, string());
});

// A switch over a character and the -1 behind the last one: 257 values, looked up in a table of bytes. A byte was taken as the smaller choice, and its 256 values read
// from a table of three places (VSWPF's VwStreamRead and the kernel's own opcodes, both of Windows NT 4, were lost).
CB_TEST("decompile.decompiler.a_switch_over_a_character_and_its_end_reads_both_tables", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // mov eax, [esp+4] / inc eax / cmp eax, 100h / ja other / movzx ecx, byte ptr [eax+401038h] / jmp [ecx*4+40102Ch] / other: xor eax, eax / ret
    // mov eax, 51h / ret / mov eax, 52h / ret; the table of places; the table of bytes
    cb::Bytes code = {0x8B, 0x44, 0x24, 0x04, 0x40, 0x3D, 0, 1, 0, 0, 0x77, 0x0E, 0x0F, 0xB6, 0x88, 0x38, 0x10, 0x40, 0, 0xFF, 0x24, 0x8D, 0x2C, 0x10, 0x40, 0,
                      0x33, 0xC0, 0xC3, 0xB8, 0x51, 0, 0, 0, 0xC3, 0xB8, 0x52, 0, 0, 0, 0xC3, 0xCC, 0xCC, 0xCC,
                      0x1A, 0x10, 0x40, 0, 0x1D, 0x10, 0x40, 0, 0x23, 0x10, 0x40, 0};
    code.resize(0x38 + 0x101);
    code[0x38] = 1;
    code[0x38 + 0x42] = 2;
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") + "\t0\t139\nF\t401000\tpicks\t0\nP\t401000\t-\t4\n");
    const auto text = dc::Decompiler(c).run(f.description).texts.at("picks");
    CB_CHECK_EQ(dt_has(text, "0x51") && dt_has(text, "0x52") && !dt_has(text, "failed") ? string() : text, string());
});

// A local's far address given to a function is its two words: the stack's segment, pushed as it is, was taken for a register saved (NETDI's sub_42_00A0).
CB_TEST("decompile.decompiler.a_locals_far_address_is_passed_as_one", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / sub sp, 10h / mov [bp-10h], 1 / lea ax, [bp-10h] / push ss / push ax / call other / add sp, 4 / mov ax, [bp-10h] / mov sp, bp / pop bp / ret
    cb::Bytes code{0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0xC7, 0x46, 0xF0, 0x01, 0x00, 0x8D, 0x46, 0xF0, 0x16, 0x50, 0xE8, 0x0D, 0x00, 0x83, 0xC4, 0x04, 0x8B, 0x46, 0xF0, 0x8B, 0xE5, 0x5D, 0xC3};
    code.resize(0x20, 0xCC);
    // other: mov bx, sp / les bx, ss:[bx+2] / inc word ptr es:[bx] / ret
    for (const cb::Bytes::value_type b : cb::Bytes{0x8B, 0xDC, 0x36, 0xC4, 0x5F, 0x02, 0x26, 0xFF, 0x07, 0xC3}) code.push_back(b);
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t2a\nF\t10000000\tgives\t0\t__cdecl16near\nF\t10000020\tother\t0\t__cdecl16near\t2\n");
    const auto text = dc::Decompiler(c).run(f.description).texts.at("gives");
    CB_CHECK_EQ(dt_has(text, ",unaff_SS)") ? string() : text, string());
    // other(none(), &local): the two words are on the stack already when none is called, and are not its arguments (NETDI's 4:0000)
    // push bp / mov bp, sp / sub sp, 10h / lea ax, [bp-10h] / push ss / push ax / call none / push ax / call other / add sp, 6 / mov sp, bp / pop bp / ret
    cb::Bytes nested{0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x10, 0x8D, 0x46, 0xF0, 0x16, 0x50, 0xE8, 0x12, 0x00, 0x50, 0xE8, 0x1E, 0x00, 0x83, 0xC4, 0x06, 0x8B, 0xE5, 0x5D, 0xC3};
    nested.resize(0x20, 0xCC);
    for (const cb::Bytes::value_type b : cb::Bytes{0xA1, 0x10, 0x00, 0xC3}) nested.push_back(b);   // none: mov ax, [10h] / ret
    nested.resize(0x30, 0xCC);
    // other: mov bx, sp / mov ax, ss:[bx+2] / les bx, ss:[bx+4] / mov es:[bx], ax / ret
    for (const cb::Bytes::value_type b : cb::Bytes{0x8B, 0xDC, 0x36, 0x8B, 0x47, 0x02, 0x36, 0xC4, 0x5F, 0x04, 0x26, 0x89, 0x07, 0xC3}) nested.push_back(b);
    cb::fs::write_file(f.dir.path() / "describe.bin", nested);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t3e\nF\t10000000\tgives\t0\t__cdecl16near\nF\t10000020\tnone\t0\t__cdecl16near\t2\nF\t10000030\tother\t0\t__cdecl16near\nO\t1000000f\t10000000\t6\t__cdecl16near\n");
    const auto inner = dc::Decompiler(c).run(f.description).texts.at("gives");
    CB_CHECK_EQ(dt_has(inner, "none()") ? string() : inner, string());
});

// A double computed on the stack and passed by its two words is a double (the 3D savers' sprintf of their speed: made a whole number, its bits were read as one).
CB_TEST("decompile.decompiler.a_double_passed_by_its_two_words_is_declared_a_double", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push ebp / mov ebp, esp / sub esp, 8 / cmp [ebp+0Ch], 0 / jne divide / xor eax, eax / mov [ebp-8], eax / mov [ebp-4], eax / jmp pass
    // divide: fild [ebp+8] / fidiv [ebp+0Ch] / fstp qword [ebp-8] / pass: push [ebp-4] / push [ebp-8] / call other / mov esp, ebp / pop ebp / ret
    const cb::Bytes code = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x08, 0x83, 0x7D, 0x0C, 0x00, 0x75, 0x0A, 0x33, 0xC0, 0x89, 0x45, 0xF8, 0x89, 0x45, 0xFC, 0xEB, 0x09,
                            0xDB, 0x45, 0x08, 0xDA, 0x75, 0x0C, 0xDD, 0x5D, 0xF8, 0xFF, 0x75, 0xFC, 0xFF, 0x75, 0xF8, 0xE8, 0x06, 0, 0, 0, 0x8B, 0xE5, 0x5D, 0xC3, 0xCC, 0xCC,
                            0x8B, 0x44, 0x24, 0x04, 0x03, 0x44, 0x24, 0x08, 0xC3};
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t39\nF\t401000\tspeed\t0\nP\t401000\t-\t4,4\nF\t401030\tother\t0\nP\t401030\t-\t4,4\n");
    const auto text = dc::Decompiler(c).run(f.description).texts.at("speed");
    CB_CHECK_EQ(dt_has(text, "float8 xStack_c;") && !dt_has(text, "xunknown8") ? string() : text, string());
});

// A far pointer to a structure, its two words tested and set as one: the parameter that is its segment is part of it now. Kept beside it, every one after stood a
// word further on (SETUPX's 5:4074).
CB_TEST("decompile.decompiler.a_far_pointer_parameter_takes_its_segments_place", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // if ((long)p == 0) p = g(); return (p->f_2 | p->f_4) + p->f_2 + n
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0x56, 0x66, 0x83, 0x7E, 0x04, 0, 0x75, 0x09, 0xE8, 0x32, 0, 0x89, 0x46, 0x04, 0x89, 0x56, 0x06, 0xC4, 0x5E, 0x04, 0x26, 0x8B, 0x47, 0x02,
                      0x26, 0x0B, 0x47, 0x04, 0x8B, 0x76, 0x04, 0x8B, 0x4E, 0x06, 0x8E, 0xC1, 0x26, 0x03, 0x44, 0x02, 0x03, 0x46, 0x08, 0x5E, 0x5D, 0xC2, 0x06, 0};
    code.resize(0x40, 0x90);
    for (const int x : {0x33, 0xC0, 0x99, 0xC3}) code.push_back(static_cast<std::uint8_t>(x));   // g
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t44\nF\t10000000\tasks\t6\t__stdcall16near\t2\nF\t10000040\tg\t0\t__stdcall16near\t4\n");
    const string text = dc::Decompiler(c).run(f.description).texts.at("asks");
    CB_CHECK_EQ(dt_has(text, "*a1,int2 a3)") && dt_has(text, "+ a3") ? string() : text, string());
});

CB_TEST("decompile.decompiler.settings", [] {
    cb::fs::ScopedTempDir dir("cb-decompiler-settings");
    cb::fs::write_text(dir.path() / "settings.json", R"({"decompiler_bin": "tools/bin", "struct_recovery": "32", "threads": 4})");
    const dc::Settings s = dc::Settings::from_config(cb::config::Config::load(dir.path()));
    CB_CHECK(cb::fs::same_path(s.program, dir.path() / "tools" / "bin" / cb::fs::program_file("decompiler")));
    CB_CHECK(cb::fs::same_path(s.languages, dir.path() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages") || cb::env::get("CB_LANGUAGES_DIR").has_value());
    CB_CHECK(cb::fs::same_path(s.checkout, dir.path()));
    CB_CHECK_EQ(s.struct_recovery, "32");
    CB_CHECK_EQ(s.threads, "4");
    cb::fs::write_text(dir.path() / "settings.json", R"({"struct_recovery": "", "threads": 0})");
    const dc::Settings unset = dc::Settings::from_config(cb::config::Config::load(dir.path()));
    CB_CHECK_EQ(unset.struct_recovery, "off");   // (empty says off, as the setting always did)
    CB_CHECK_EQ(unset.threads, "");              // (0 says: the processes share the functions)
    const dc::Policy policy = dc::Policy::from_environment();
    CB_CHECK(policy.tree_images() == (policy.asm_blocks || policy.frame16));
});

// ---- the lanes ------------------------------------------------------------------------------------------------------------------------

CB_TEST("decompile.decompiler.dos_program_as_c", [] {
    Fixture f;
    // a .COM program: mov ah, 4Ch / int 21h
    const stdfs::path program = f.dir.path() / "TINY.COM";
    cb::fs::write_file(program, cb::Bytes{0xB4, 0x4C, 0xCD, 0x21});
    const dc::AsC c = f.decompiler.as_c(program);
    CB_CHECK(c.text.starts_with("/* TINY.COM -- decompiled by CodeBreaker; not built, not judged. */\n\n"));
    CB_CHECK(dt_has(c.text, "int entry(void)"));
    CB_CHECK_EQ(c.decompiled, std::size_t{1});
    CB_CHECK_EQ(c.found, std::size_t{1});
    CB_CHECK(c.text.ends_with("}\n"));
    const dc::DosProgramC d = f.decompiler.decompile_dos(program);
    CB_CHECK_EQ(d.functions.order.size(), std::size_t{1});
    CB_CHECK(dt_has(d.functions.texts.at(d.functions.order[0]), "DOS_Exit(AL = return code)"));   // (the interrupt's service named: AH=4Ch)
    CB_CHECK(!d.description->lines.empty());
});

CB_TEST("decompile.decompiler.a_far_call_through_a_pointer_of_a_dos_program_is_not_passed_its_return_segment", [] {
    Fixture f;
    const stdfs::path program = f.dir.path() / "FAR.COM";
    // lcall [010Ch] / call [0110h] / ret, and the two pointers
    cb::fs::write_file(program, cb::Bytes{0xFF, 0x1E, 0x0C, 0x01, 0xFF, 0x16, 0x10, 0x01, 0xC3, 0x90, 0x90, 0x90, 0, 0, 0, 0, 0, 0});
    const dc::DosProgramC d = f.decompiler.decompile_dos(program);
    CB_CHECK(std::ranges::any_of(d.description->lines, [](const std::string& line) { return line.starts_with("O\t") && line.ends_with("\t-1\t__cdecl16far"); }));
});

CB_TEST("decompile.decompiler.a_finished_source_is_saved_until_anything_it_is_made_from_changes", [] {
    Fixture f;
    const cb::knowledge::Read fact{"win16", "argument_bytes", "KERNEL.1"};
    int made = 0;   // (how often the program is made C again: its library is asked for once each time)
    f.environment.dos_library_of = [&](std::span<const dc::Va>) {
        ++made;
        cb::knowledge::record(fact.platform, fact.kind, fact.key);
        return std::map<dc::Va, dc::LibraryFunction>{};
    };
    f.environment.pieces[fact.text()] = "2";
    const stdfs::path program = f.dir.path() / "TINY.COM";
    cb::fs::write_file(program, cb::Bytes{0xB4, 0x4C, 0xCD, 0x21});
    // whether `text` was made again, and what it is
    const auto again = [&](const stdfs::path& file) {
        const int before = made;
        const dc::AsC c = f.decompiler.as_c(file);
        return std::pair(made > before, c);
    };
    // nobody says what the answers are made from: nothing is saved
    CB_CHECK(again(program).first);
    CB_CHECK(again(program).first);
    f.environment.made_from = "the data as it is";
    const auto [first_made, first] = again(program);
    CB_CHECK(first_made);
    const auto [second_made, second] = again(program);
    CB_CHECK(!second_made);
    CB_CHECK_EQ(second.text, first.text);
    CB_CHECK(second.files == first.files && second.omitted == first.omitted && second.class_files == first.class_files);
    CB_CHECK_EQ(second.decompiled, first.decompiled);
    CB_CHECK_EQ(second.found, first.found);
    CB_CHECK_EQ(second.library, first.library);
    CB_CHECK_EQ(second.written, first.written);
    CB_CHECK_EQ(second.kept_as_c, first.kept_as_c);
    CB_CHECK_EQ(second.kept_raw, first.kept_raw);
    {   // whoever asked is made from the same facts, whether or not the source was saved
        const cb::knowledge::Recording recording;
        CB_CHECK(!again(program).first);
        const vector<cb::knowledge::Read> reads = recording.reads()->sorted();
        CB_CHECK(std::any_of(reads.begin(), reads.end(), [&](const cb::knowledge::Read& read) { return read.text() == fact.text(); }));
    }
    // a fact that is another now
    f.environment.pieces[fact.text()] = "4";
    CB_CHECK(again(program).first);
    CB_CHECK(!again(program).first);
    // the data it is made from
    f.environment.made_from = "the data changed";
    CB_CHECK(again(program).first);
    CB_CHECK(!again(program).first);
    // a setting that changes results
    {
        const cb::fs::ScopedEnv setting("CB_CPP_CHECK", "0");
        CB_CHECK(again(program).first);
    }
    CB_CHECK(!again(program).first);
    // the program itself, and its name (the source says it)
    const stdfs::path other = f.dir.path() / "OTHER.COM";
    stdfs::copy_file(program, other);
    CB_CHECK(again(other).first);
    cb::fs::write_file(program, cb::Bytes{0x90, 0xB4, 0x4C, 0xCD, 0x21});
    CB_CHECK(again(program).first);
    CB_CHECK(!again(program).first);
    CB_CHECK(!again(other).first);
});

CB_TEST("decompile.decompiler.a_source_cut_short_is_not_saved", [] {
    Fixture f;
    f.environment.made_from = "the data as it is";
    int made = 0;
    f.environment.dos_library_of = [&](std::span<const dc::Va>) {
        ++made;
        return std::map<dc::Va, dc::LibraryFunction>{};
    };
    const stdfs::path program = f.dir.path() / "TINY.COM";
    cb::fs::write_file(program, cb::Bytes{0xB4, 0x4C, 0xCD, 0x21});
    cb::fs::set_env("FAKE_DECOMPILER_DIE", "10100");   // the engine ends in the middle of it
    CB_CHECK_EQ(f.decompiler.as_c(program).decompiled, std::size_t{0});
    cb::fs::set_env("FAKE_DECOMPILER_DIE", std::nullopt);
    CB_CHECK_EQ(f.decompiler.as_c(program).decompiled, std::size_t{1});
    CB_CHECK_EQ(made, 2);
    CB_CHECK_EQ(f.decompiler.as_c(program).decompiled, std::size_t{1});
    CB_CHECK_EQ(made, 2);
});

CB_TEST("decompile.decompiler.dos_library_is_named_and_not_decompiled", [] {
    Fixture f;
    // a .COM program: call 0110h / mov ah, 4Ch / int 21h, and at 0110h a function (the library's strcpy, the test says)
    cb::Bytes code{0xE8, 0x0D, 0x00, 0xB4, 0x4C, 0xCD, 0x21};
    code.resize(0x10, 0xCC);
    for (const cb::Bytes::value_type b : cb::Bytes{0x55, 0x89, 0xE5, 0x5D, 0xC3}) code.push_back(b);
    const stdfs::path program = f.dir.path() / "LIBCALL.COM";
    cb::fs::write_file(program, code);
    f.environment.dos_library_of = [](std::span<const dc::Va> starts) {
        std::map<dc::Va, dc::LibraryFunction> found;
        found[starts.back()] = {"strcpy", "Microsoft C 4.0: large-model C runtime (LLIBC.LIB)"};
        return found;
    };
    const dc::DosProgramC d = f.decompiler.decompile_dos(program);
    CB_CHECK_EQ(d.library.size(), std::size_t{1});
    CB_CHECK_EQ(d.library[0].name, "strcpy");
    CB_CHECK(dt_has(d.header, "#include <string.h>"));   // the header that declares it
    // the description names it, with what the header says of its arguments (large model: two far pointers; it returns one)
    bool described = false;
    for (const string& line : d.description->lines)
        if (line.find("\tstrcpy\t0\t__cdecl16") != string::npos) {
            described = true;
            CB_CHECK(dt_has(line, "\t4\t4p,4p"));
        }
    CB_CHECK(described);
    // and it is not decompiled: the program's own function is the only text
    CB_CHECK_EQ(d.functions.order.size(), std::size_t{1});
    for (const string& name : d.functions.order) CB_CHECK(name != "strcpy");
    const dc::AsC c = f.decompiler.as_c(program);
    CB_CHECK_EQ(c.library, std::size_t{1});
    CB_CHECK_EQ(c.found, std::size_t{2});
    CB_CHECK_EQ(c.decompiled, std::size_t{1});
    CB_CHECK(dt_has(c.text, "#include <string.h>"));
    CB_CHECK(!dt_has(c.text, "without C"));   // (the library's is not one that is missing)
});

CB_TEST("decompile.decompiler.dos_function_takes_the_words_its_callers_remove", [] {
    Fixture f;
    // a .COM program: push ax / call 0110h / add sp, 2 / mov ah, 4Ch / int 21h; at 0110h push bp / mov bp, sp / mov ax, [bp+4] / pop bp / ret
    cb::Bytes code{0x50, 0xE8, 0x0C, 0x00, 0x83, 0xC4, 0x02, 0xB4, 0x4C, 0xCD, 0x21};
    code.resize(0x10, 0xCC);
    for (const cb::Bytes::value_type b : cb::Bytes{0x55, 0x89, 0xE5, 0x8B, 0x46, 0x04, 0x5D, 0xC3}) code.push_back(b);
    const stdfs::path program = f.dir.path() / "ARGS.COM";
    cb::fs::write_file(program, code);
    const dc::DosProgramC d = f.decompiler.decompile_dos(program);
    bool stated = false;
    for (const string& line : d.description->lines)
        if (line.starts_with("F\t") && line.find("sub_00110") != string::npos) stated = line == "F\t10110\tsub_00110\t0\t__cdecl16near\t\t2";
    // one word (the `add sp, 2` after its one call), and its return removes none: the native decompiler states the arguments
    // of such a function only (`sub_00110(int2 a1)`; this fixture's decompiler is a stand-in, so the C is not looked at here)
    CB_CHECK(stated);
});

CB_TEST("decompile.decompiler.nes_cartridge_as_c", [] {
    Fixture f;
    cb::Bytes rom{'N', 'E', 'S', 0x1A, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    rom.resize(16 + 16384, 0xEA);   // NOPs
    rom[16 + 16384 - 4] = 0x00;     // the reset vector at $FFFC: $C000
    rom[16 + 16384 - 3] = 0xC0;
    rom[16] = 0x60;                 // RTS
    const stdfs::path cartridge = f.dir.path() / "game.nes";
    cb::fs::write_file(cartridge, rom);
    const dc::AsC c = f.decompiler.as_c(cartridge);
    CB_CHECK(c.text.starts_with("/* game.nes -- decompiled by CodeBreaker; not built, not judged. */\n\n"));
    CB_CHECK(c.decompiled >= 1);
    CB_CHECK_EQ(c.found, c.decompiled);
});

CB_TEST("decompile.decompiler.not_an_executable", [] {
    Fixture f;
    const stdfs::path file = f.dir.path() / "notes.txt";
    cb::fs::write_text(file, "this is text");
    CB_CHECK_THROWS_AS(cb::UsageError, f.decompiler.as_c(file));
});

// USER's 7:6F80: SendMessage's result, of which the low word is a near pointer. Its C must say so: as a far pointer it took DX for a segment.
CB_TEST("decompile.decompiler.the_low_word_of_a_four_byte_result_is_a_near_pointer", [] {
    const stdfs::path program = cb::fs::executable_path().parent_path() / cb::fs::program_file("decompiler");
    if (!stdfs::exists(program)) throw cb::testing::Skipped("needs the decompiler program");
    Fixture f;
    dc::Context c = Fixture::context(f.dir.path(), f.cache, f.environment, {}, "");
    c.settings.program = program;
    c.settings.languages = c.settings.checkout / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
    if (!stdfs::exists(c.settings.languages)) c.settings.languages = dc::Settings::from_config(cb::config::current()).languages;
    // push bp / mov bp, sp / call 20h / mov bx, ax / mov eax, [bp+4] / mov [bx], eax / pop bp / ret 4; at 20h: ret
    cb::Bytes code = {0x55, 0x8B, 0xEC, 0xE8, 0x1A, 0x00, 0x8B, 0xD8, 0x66, 0x8B, 0x46, 0x04, 0x66, 0x89, 0x07, 0x5D, 0xC2, 0x04, 0x00};
    code.resize(0x20, 0x90);
    code.push_back(0xC3);
    cb::fs::write_file(f.dir.path() / "describe.bin", code);
    cb::fs::write_text(f.description, "arch\tx86:LE:16:Protected Mode:default\nbytes\t10000000\t" + cb::fs::to_text(f.dir.path() / "describe.bin") +
                                          "\t0\t21\nF\t10000000\tputs\t4\t__stdcall16near\t2\nF\t10000020\tmade\t0\t__stdcall16near\t4\n");
    const dc::Run r = dc::Decompiler(c).run(f.description, {}, dc::RunOptions{.l2 = false, .write = false});
    CB_CHECK(dt_has(r.texts.at("puts"), "*)(int2)"));
});

CB_TEST("decompile.decompiler.command", [] {
    Fixture f;
    const stdfs::path program = f.dir.path() / "TINY.COM";
    cb::fs::write_file(program, cb::Bytes{0xB4, 0x4C, 0xCD, 0x21});
    cb::base::Corpus corpus(cb::base::Products{});
    const cb::store::converted::Store store(f.dir.path() / "Converted");

    cb::testing::CapturedStd captured;
    CB_CHECK_EQ(dc::command(f.decompiler, corpus, store, {}), 2);   // no arguments: the usage
    CB_CHECK(dt_has(captured.out(), "codebreaker decompile <module> [--out FILE]"));

    const string out_file = cb::fs::to_text(f.dir.path() / "tiny.c");
    const std::vector<string> with_out{cb::fs::to_text(program), "--out", out_file};
    CB_CHECK_EQ(dc::command(f.decompiler, corpus, store, with_out), 0);
    CB_CHECK(dt_has(cb::fs::read_text(f.dir.path() / "tiny.c"), "decompiled by CodeBreaker"));
    CB_CHECK(dt_has(captured.out(), "TINY.COM: 1 of 1 functions -> " + out_file));

    // without --out: the binary's project folder, which says what was done
    CB_CHECK_EQ(dc::command(f.decompiler, corpus, store, std::vector<string>{cb::fs::to_text(program)}), 0);
    const cb::store::converted::Project project = store.project(program);
    CB_CHECK(stdfs::exists(project.src() / "tiny.c"));
    CB_CHECK(dt_has(cb::fs::read_text(project.manifest_path()), "functions as C (readable; not built or judged)"));

    CB_CHECK_THROWS_AS(cb::UsageError, dc::command(f.decompiler, corpus, store, std::vector<string>{cb::fs::to_text(f.dir.path() / "nothing.dll")}));
    CB_CHECK_THROWS_AS(cb::UsageError, dc::command(f.decompiler, corpus, store, std::vector<string>{cb::fs::to_text(program), "--out"}));
    // --help anywhere is the usage and a success; -o is --out; a word it does not know is refused before anything is written
    CB_CHECK_EQ(dc::command(f.decompiler, corpus, store, std::vector<string>{"--help"}), 0);
    const auto short_out = f.dir.path() / "short.c";
    CB_CHECK_EQ(dc::command(f.decompiler, corpus, store, std::vector<string>{cb::fs::to_text(program), "-o", cb::fs::to_text(short_out)}), 0);
    CB_CHECK(std::filesystem::exists(short_out));
    CB_CHECK_THROWS_AS(cb::UsageError, dc::command(f.decompiler, corpus, store, std::vector<string>{cb::fs::to_text(program), "--output", "x.c"}));
});

}  // namespace
