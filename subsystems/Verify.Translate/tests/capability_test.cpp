// cb-unity: alone (test helpers named for this module)
// Tests of the translator's capability API (capability.hpp): the tables are consistent (every path has a front end, a back end and a runner), the target
// lists say what is supported and why not, and, where the machine has the tools, whole files go through translate_file.hpp and are proved by running both.
#include "translate/capability.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <optional>

#include "base/config.hpp"
#include "core/fs.hpp"
#include "core/parallel.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "conform/translate_file.hpp"
#include "java/production.hpp"

namespace {

namespace cap = cb::translate::capability;
namespace tf = cb::translate::translate_file;
namespace stdfs = std::filesystem;

const cap::Target* capt_find(const std::vector<cap::Target>& list, const std::string& id) {
    for (const cap::Target& t : list)
        if (t.id == id) return &t;
    return nullptr;
}

stdfs::path capt_work(const std::string& name) {
    const stdfs::path p = cb::testing::work_path("translate-file-tests") / name;
    std::error_code ec;
    stdfs::remove_all(p, ec);
    cb::fs::make_dirs(p);
    return p;
}

tf::Result capt_run(const std::string& from, const std::string& to, const stdfs::path& input, const stdfs::path& out, const stdfs::path& work,
                    cb::translate::translation_score::Observer observer = {}) {
    cb::translate::translation_score::Environment environment{cb::config::Config::load(cb::testing::data_path("..")), observer};
    return tf::run(*cap::find_path(from, to), input, out, work, environment);
}

// Java programs that must become C, C++17 and C# programs that print the same: the back end and the program.
constexpr std::pair<const char*, const char*> kCaptJava[] = {
    {"cpp17", "Streams"}, {"csharp", "Shapes"}, {"csharp", "Streams"}, {"csharp", "StreamKit"}, {"csharp", "Recs"}, {"csharp", "CollectionKit"}, {"csharp", "LocalKit"}, {"csharp", "LibraryKit"}, {"csharp", "BoxKit"},
    {"cpp17", "StreamKit"}, {"cpp17", "CollectionKit"}, {"cpp17", "LocalKit"}, {"cpp17", "LibraryKit"}, {"cpp17", "Library"},
    {"c", "TryKit"}, {"cpp17", "TryKit"}, {"csharp", "TryKit"}, {"cpp17", "JumpKit"}, {"csharp", "JumpKit"}, {"c", "SwitchTry"}, {"csharp", "HeldKit"}, {"csharp", "AnonLibKit"}, {"c", "ClientKit"}, {"cpp17", "ClientKit"}, {"csharp", "ClientKit"}, {"c", "ReflectKit"}, {"cpp17", "ReflectKit"}, {"csharp", "ReflectKit"}, {"c", "DataKit"}, {"cpp17", "DataKit"}, {"csharp", "DataKit"}, {"c", "LibKit"}, {"cpp17", "LibKit"}, {"c", "AsListKit"}, {"cpp17", "AsListKit"}, {"c", "ToArrayKit"}, {"cpp17", "ToArrayKit"}, {"csharp", "ToArrayKit"}, {"c", "MapKeyKit"}, {"cpp17", "MapKeyKit"}, {"csharp", "MapKeyKit"}, {"c", "FormatKit"}, {"cpp17", "FormatKit"}, {"csharp", "FormatKit"}, {"csharp", "LibKit"}, {"c", "ExtKit"}, {"cpp17", "ExtKit"}, {"csharp", "ExtKit"}, {"c", "BoxStep"}, {"cpp17", "BoxStep"}, {"csharp", "BoxStep"}, {"c", "BoxKit"}, {"cpp17", "BoxKit"}, {"c", "JumpKit"}, {"c", "Printable"}, {"cpp17", "Printable"}, {"csharp", "Printable"}, {"c", "CollectionKit"}, {"c", "LocalKit"}, {"c", "LibraryKit"}, {"c", "Library"}};
constexpr std::size_t kCaptJavaGroups = 8;

void capt_write_java(const stdfs::path& work) {
    cb::fs::write_text(work / "Streams.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/cpp03/streams/src/000_Streams.java")));
    cb::fs::write_text(work / "Shapes.java", "public class Shapes {\n    interface Shape { double area(); }\n"
                                             "    static class Square implements Shape { final double width; Square(double w) { width = w; } public double area() { return width * width; } }\n"
                                             "    public static void main(String[] args) {\n        Shape s = new Square(1.5);\n        System.out.println(s.area());\n    }\n}\n");
    cb::fs::write_text(work / "StreamKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/streamkit/StreamKit.java")));
    cb::fs::write_text(work / "Recs.java",
                       "import java.util.*;\n"
                       "public class Recs {\n"
                       "    record P(String name, int age, double w, long id, boolean on, char c) {}\n"
                       "    public static void main(String[] args) {\n"
                       "        P a = new P(\"Ada\", 36, 1.5, 5000000000L, true, 'x');\n"
                       "        P b = new P(\"Ada\", 36, 1.5, 5000000000L, true, 'x');\n"
                       "        P n = new P(null, -1, Double.NaN, -1L, false, 'y');\n"
                       "        System.out.println(a + \" \" + a.hashCode() + \" \" + a.equals(b) + \" \" + a.equals(n) + \" \" + a.equals(null));\n"
                       "        System.out.println(n + \" \" + n.hashCode() + \" \" + n.equals(new P(null, -1, Double.NaN, -1L, false, 'y')));\n"
                       "        System.out.println(Optional.of(a.age()) + \" \" + Optional.empty() + \" \" + Optional.ofNullable(n.name()).isPresent());\n"
                       "        List<P> ps = new ArrayList<>();\n        ps.add(a);\n        ps.add(n);\n"
                       "        ps.sort(Comparator.comparingInt(P::age).reversed());\n"
                       "        System.out.println(ps.get(0).age() + \" \" + ps.stream().mapToInt(P::age).max().getAsInt());\n"
                       "    }\n"
                       "}\n");
    cb::fs::write_text(work / "CollectionKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/csharp_java/kit/CollectionKit.java")));
    cb::fs::write_text(work / "LocalKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/csharp_java/kit/LocalKit.java")));
    cb::fs::write_text(work / "LibraryKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/csharp_java/kit/LibraryKit.java")));
    cb::fs::write_text(work / "BoxKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/csharp_java/kit/BoxKit.java")));
    cb::fs::write_text(work / "HeldKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/csharp_java/kit/HeldKit.java")));
    cb::fs::write_text(work / "AnonLibKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/csharp_java/kit/AnonLibKit.java")));
    cb::fs::write_text(work / "TryKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/TryKit.java")));
    cb::fs::write_text(work / "JumpKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/JumpKit.java")));
    cb::fs::write_text(work / "SwitchTry.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/SwitchTry.java")));
    cb::fs::write_text(work / "BoxStep.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/BoxStep.java")));
    cb::fs::write_text(work / "DataKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/DataKit.java")));
    cb::fs::write_text(work / "ExtKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/ExtKit.java")));
    cb::fs::write_text(work / "LibKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/LibKit.java")));
    cb::fs::write_text(work / "AsListKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/AsListKit.java")));
    cb::fs::write_text(work / "ToArrayKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/ToArrayKit.java")));
    cb::fs::write_text(work / "MapKeyKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/MapKeyKit.java")));
    cb::fs::write_text(work / "FormatKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/FormatKit.java")));
    cb::fs::write_text(work / "ReflectKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/ReflectKit.java")));
    cb::fs::write_text(work / "ClientKit.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/c_java/trykit/ClientKit.java")));
    cb::fs::write_text(work / "Printable.java", cb::fs::read_text(cb::testing::data_path("java/decompiler/testdata/oracle/Printable.java")));
    cb::fs::write_text(work / "Library.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/cpp03/modernlib/src/000_Library.java")));
}

// Whether the JDK the programs run on is Java 21, whose character tables a translation has: a newer Java knows characters Java 21 does not
// (U+0897 is a mark since Java 24), so a program that asks what every character is rightly differs there.
bool capt_java_21() {
    const auto java = cb::java::production::find_java(cb::config::current());
    if (!java) return false;
    const stdfs::path release = java->parent_path().parent_path() / "release";
    std::error_code ec;
    return stdfs::is_regular_file(release, ec) && cb::fs::read_text(release).find("JAVA_VERSION=\"21") != std::string::npos;
}

// Every eighth of them, from `group`: tests of their own, so the gate's processes share them out by the time each takes.
void capt_java_group(std::size_t group) {
    const stdfs::path work = capt_work("java-others-" + std::to_string(group));
    capt_write_java(work);
    std::vector<std::size_t> mine;
    for (std::size_t i = group; i < std::size(kCaptJava); i += kCaptJavaGroups) mine.push_back(i);
    // each program translated, built and run by both sides on its own (folders of its own), as many side by side as this process may; checked here after
    std::vector<std::optional<tf::Result>> results(mine.size());
    const bool java_21 = capt_java_21();
    {
        cb::parallel::ThreadPool pool(static_cast<std::size_t>(std::clamp(cb::parallel::workers(), 1, 4)));
        cb::parallel::parallel_for(pool, mine.size(), [&](std::size_t i) {
            const auto& [to, program] = kCaptJava[mine[i]];
            if (std::string_view(program) == "Printable" && !java_21) return;
            const cap::Path* path = cap::find_path("java", to);
            if (path == nullptr || !cap::missing_tool(*path).empty()) return;   // (no JDK, C++ compiler or .NET SDK here)
            const std::string run = std::string(to) + "-" + program;
            results[i] = capt_run("java", to, work / (std::string(program) + ".java"), work / ("out-" + run), work / ("scratch-" + run));
        });
    }
    for (std::size_t i = 0; i < mine.size(); ++i) {
        CB_CHECK(cap::find_path("java", kCaptJava[mine[i]].first) != nullptr);
        if (!results[i]) continue;
        const tf::Result& r = *results[i];
        if (r.verdict != tf::Verdict::Agrees) std::cerr << kCaptJava[mine[i]].first << " " << kCaptJava[mine[i]].second << ": " << r.detail.substr(0, 1800) << std::endl;
        CB_CHECK(r.verdict == tf::Verdict::Agrees);
        CB_CHECK(!r.files.empty());
    }
    std::error_code ec;
    stdfs::remove_all(work, ec);
}

}  // namespace

CB_TEST("translate.capability.every_path_joins_a_front_end_to_a_back_end_and_has_a_runner", [] {
    CB_CHECK(!cap::paths().empty());
    for (const cap::Path& p : cap::paths()) {
        const cap::Language* from = cap::find_language(p.from);
        const cap::Language* to = cap::find_language(p.to);
        CB_CHECK(from != nullptr && !from->extensions.empty());   // a front end reads it
        CB_CHECK(to != nullptr && to->back_end);                  // a back end writes it
        CB_CHECK(tf::can_run(p));
        CB_CHECK(!p.judge.empty() && !p.proof.empty() && !p.needs.empty());
    }
});

CB_TEST("translate.capability.a_file_is_known_by_its_extension", [] {
    CB_CHECK(cap::language_of_file("Bank.cs") != nullptr && cap::language_of_file("Bank.cs")->id == "csharp");
    CB_CHECK(cap::language_of_file("TOOL.PY")->id == "python");
    CB_CHECK(cap::language_of_file("Calc.java")->id == "java");
    CB_CHECK(cap::language_of_file("lz32.c")->id == "c");
    CB_CHECK(cap::language_of_file("lz32.dll") == nullptr);
    CB_CHECK(cap::language_of_file("noextension") == nullptr);
    const std::vector<std::string> ext = cap::source_extensions();
    CB_CHECK(std::is_sorted(ext.begin(), ext.end()));
    CB_CHECK(std::find(ext.begin(), ext.end(), ".cs") != ext.end());
});

CB_TEST("translate.capability.csharp_source_can_become_cpp17_and_csharp_and_the_rest_say_why_not", [] {
    const std::vector<cap::Target> list = cap::targets_for_file("Bank.cs");
    // Original is not a translation: the source is source already
    const cap::Target* original = capt_find(list, "original");
    CB_CHECK(original != nullptr && !original->supported);
    CB_CHECK(!original->reason.empty());
    // Python has no back end at all
    const cap::Target* python = capt_find(list, "python");
    CB_CHECK(python != nullptr && !python->supported);
    CB_CHECK_EQ(python->reason, "Python output is not supported yet");
    // C++03 has a back end but no path from C# is wired
    const cap::Target* cpp03 = capt_find(list, "cpp03");
    CB_CHECK(cpp03 != nullptr && !cpp03->supported);
    CB_CHECK_EQ(cpp03->reason, "C# to C++03 is not supported yet");
    // C++17, C#, Java and C have a path: supported when the tools are there, otherwise the reason names the missing tool
    for (const char* id : {"cpp17", "csharp", "java", "c"}) {
        const cap::Target* t = capt_find(list, id);
        CB_CHECK(t != nullptr);
        const std::string missing = cap::missing_tool(*cap::find_path("csharp", id));
        CB_CHECK_EQ(t->supported, missing.empty());
        if (t->supported) CB_CHECK(!t->proof.empty());
        else CB_CHECK(t->reason.starts_with("needs ") && t->reason.find(missing) != std::string::npos);
    }
    // every target of the languages table is listed once, Original first
    CB_CHECK_EQ(list.size(), cap::languages().size() + 1);
    CB_CHECK(list.front().id == "original");
});

CB_TEST("translate.capability.java_source_becomes_c_only_when_both_programs_agree", [] {
    const cap::Path* path = cap::find_path("java", "c");
    CB_CHECK(path != nullptr);
    if (path == nullptr) return;
    if (const std::string missing = cap::missing_tool(*path); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = capt_work("java-c");
    cb::fs::write_text(work / "Streams.java", cb::fs::read_text(cb::testing::data_path("translate/testdata/cpp03/streams/src/000_Streams.java")));
    const tf::Result r = capt_run("java", "c", work / "Streams.java", work / "out", work / "scratch");
    CB_CHECK(r.verdict == tf::Verdict::Agrees);
    if (r.verdict != tf::Verdict::Agrees) std::cerr << r.detail.substr(0, 1000) << std::endl;
    for (const char* file : {"Streams.c", "runtime/jrt.c", "runtime/jrt.h", "BUILD.txt"}) CB_CHECK(stdfs::is_regular_file(work / "out" / file));
    // a class with no main has nothing to run beside its translation, so nothing is handed over
    cb::fs::write_text(work / "Quiet.java", "public class Quiet { int x; }\n");
    const tf::Result quiet = capt_run("java", "c", work / "Quiet.java", work / "out2", work / "scratch2");
    CB_CHECK(quiet.verdict == tf::Verdict::BadInput);
    CB_CHECK(quiet.detail.find("no main") != std::string::npos);
    CB_CHECK(quiet.files.empty());
    std::error_code ec;
    stdfs::remove_all(work, ec);
});

CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_1", [] { capt_java_group(0); });
CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_2", [] { capt_java_group(1); });
CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_3", [] { capt_java_group(2); });
CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_4", [] { capt_java_group(3); });
CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_5", [] { capt_java_group(4); });
CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_6", [] { capt_java_group(5); });
CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_7", [] { capt_java_group(6); });
CB_TEST("translate.capability.java_source_becomes_c_cpp17_and_csharp_when_both_programs_agree_8", [] { capt_java_group(7); });

CB_TEST("translate.capability.java_source_whose_meaning_would_change_is_refused", [] {
    const stdfs::path work = capt_work("java-refused");
    capt_write_java(work);
    // Java throws on adding to Arrays.asList; a C# List would not, so the program is refused rather than changed
    if (const cap::Path* path = cap::find_path("java", "csharp"); path != nullptr && cap::missing_tool(*path).empty()) {
        cb::fs::write_text(work / "Fixed.java", "import java.util.*;\npublic class Fixed {\n    public static void main(String[] args) {\n"
                                                "        List<Integer> l = Arrays.asList(1, 2);\n        l.add(3);\n        System.out.println(l);\n    }\n}\n");
        const tf::Result fixed = capt_run("java", "csharp", work / "Fixed.java", work / "out-fixed", work / "scratch-fixed");
        CB_CHECK(fixed.verdict == tf::Verdict::Refused);
        CB_CHECK(fixed.detail.find("Arrays.asList") != std::string::npos);
        // C#'s list over an array is a copy: a set through it, which Java writes into the array, is refused
        const tf::Result over = capt_run("java", "csharp", work / "AsListKit.java", work / "out-over", work / "scratch-over");
        CB_CHECK(over.verdict == tf::Verdict::Refused);
        CB_CHECK(over.detail.find("writes through") != std::string::npos);
        // a null held in a collection of numbers stays a null: the collection is of `int?`
        cb::fs::write_text(work / "NullHeld.java", "import java.util.*;\npublic class NullHeld {\n    public static void main(String[] args) {\n"
                                                   "        List<Integer> l = new ArrayList<>();\n        l.add(null);\n        System.out.println(l);\n    }\n}\n");
        const tf::Result held = capt_run("java", "csharp", work / "NullHeld.java", work / "out-held", work / "scratch-held");
        CB_CHECK(held.verdict == tf::Verdict::Agrees);
        // a bin Java keeps as a tree has an order the translation cannot promise: the run fails and nothing is handed over
        cb::fs::write_text(work / "TreeBin.java",
                           "import java.util.*;\npublic class TreeBin {\n    static class K { final int id; K(int id) { this.id = id; }\n"
                           "        @Override public int hashCode() { return 7; }\n        @Override public boolean equals(Object o) { return o instanceof K && ((K) o).id == id; }\n"
                           "        @Override public String toString() { return \"k\" + id; } }\n    public static void main(String[] args) {\n"
                           "        Map<K, Integer> m = new HashMap<>();\n        for (int i = 0; i < 12; i++) m.put(new K(i), i);\n        System.out.println(m.size());\n"
                           "        for (K k : m.keySet()) System.out.println(k);\n    }\n}\n");
        const tf::Result tree = capt_run("java", "csharp", work / "TreeBin.java", work / "out-tree", work / "scratch-tree");
        CB_CHECK(tree.verdict == tf::Verdict::Differs);
        CB_CHECK(tree.files.empty());
        // Java shuffles Set.of on every run: a walk of one has no order to match, so nothing is handed over
        cb::fs::write_text(work / "Shuffled.java", "import java.util.*;\npublic class Shuffled {\n    public static void main(String[] args) {\n"
                                                   "        for (String s : Set.of(\"a\", \"b\", \"c\")) System.out.println(s);\n    }\n}\n");
        const tf::Result shuffled = capt_run("java", "csharp", work / "Shuffled.java", work / "out-shuffled", work / "scratch-shuffled");
        CB_CHECK(shuffled.verdict != tf::Verdict::Agrees);
        CB_CHECK(shuffled.files.empty());
        // Java copies a captured local in before the base constructor runs, C# after: a base that calls back into the class is refused
        cb::fs::write_text(work / "Early.java", "public class Early {\n    abstract static class Base { Base() { System.out.println(name()); } abstract String name(); }\n"
                                                "    public static void main(String[] args) {\n        String held = args.length == 0 ? \"seen\" : \"other\";\n"
                                                "        new Base() { @Override String name() { return held; } };\n    }\n}\n");
        const tf::Result early = capt_run("java", "csharp", work / "Early.java", work / "out-early", work / "scratch-early");
        CB_CHECK(early.verdict == tf::Verdict::Refused);
        CB_CHECK(early.files.empty());
    }
    std::error_code ec;
    stdfs::remove_all(work, ec);
});

CB_TEST("translate.capability.python_source_goes_to_cpp17_only", [] {
    const std::vector<cap::Target> list = cap::targets_for_file("tool.py");
    const std::string missing = cap::missing_tool(*cap::find_path("python", "cpp17"));
    CB_CHECK_EQ(capt_find(list, "cpp17")->supported, missing.empty());
    CB_CHECK_EQ(capt_find(list, "csharp")->reason, "Python to C# is not supported yet");
    CB_CHECK_EQ(capt_find(list, "python")->reason, "Python output is not supported yet");   // (no back end: said before any pair)
});

CB_TEST("translate.capability.with_no_input_every_language_a_path_ends_in_is_offered", [] {
    const std::vector<cap::Target> list = cap::targets();
    CB_CHECK(capt_find(list, "original")->supported);
    CB_CHECK(capt_find(list, "cpp17")->supported);
    CB_CHECK(capt_find(list, "csharp")->supported);
    CB_CHECK(capt_find(list, "java")->supported);   // (C# to Java, through the rule set csharp)
    CB_CHECK_EQ(capt_find(list, "python")->reason, "Python output is not supported yet");
    // a file with no front end gets this list too (a program: its own route decides)
    CB_CHECK(cap::targets_for_file("setup.exe").size() == list.size());
});

CB_TEST("translate.capability.a_decompiled_program_keeps_its_original_and_nothing_translates_c_yet", [] {
    const std::vector<cap::Target> c = cap::targets_for_decompiled("c");
    CB_CHECK(capt_find(c, "original")->supported);
    CB_CHECK_EQ(capt_find(c, "cpp17")->reason, "C to C++17 is not supported yet");
    const std::string c_names = cap::supported_names(c);   // (C to Java, C# and Go are wired, for programs with a source file to run)
    CB_CHECK(c_names.empty() || c_names == "Java, C#" || c_names == "C#, Java" || c_names.find("Go") != std::string::npos);
    const std::vector<cap::Target> assembly = cap::targets_for_decompiled("");   // a console program comes back as assembly
    CB_CHECK(capt_find(assembly, "original")->supported);
    CB_CHECK(!capt_find(assembly, "cpp17")->supported);
    CB_CHECK(capt_find(assembly, "cpp17")->reason.find("assembly") != std::string::npos);
});

CB_TEST("translate.capability.a_target_is_found_by_id_name_or_the_short_forms", [] {
    const std::vector<cap::Target> list = cap::targets();
    CB_CHECK_EQ(cap::find_target(list, "cpp17")->id, "cpp17");
    CB_CHECK_EQ(cap::find_target(list, "C++17")->id, "cpp17");
    CB_CHECK_EQ(cap::find_target(list, "c++17")->id, "cpp17");
    CB_CHECK_EQ(cap::find_target(list, "C#")->id, "csharp");
    CB_CHECK_EQ(cap::find_target(list, "cs")->id, "csharp");
    CB_CHECK_EQ(cap::find_target(list, "Original")->id, "original");
    CB_CHECK_EQ(cap::find_target(list, "py")->id, "python");
    CB_CHECK(cap::find_target(list, "cobol") == nullptr);
    CB_CHECK(cap::find_target(list, "") == nullptr);
    const std::vector<cap::Target> from_cs = cap::targets_for_file("Bank.cs");
    const std::string names = cap::supported_names(from_cs);
    CB_CHECK(names.find("Original") == std::string::npos);
    CB_CHECK(names.empty() || names.find("C++17") != std::string::npos);
});

// ---- whole files, where the machine has the tools --------------------------------------------------------------------------------------

CB_TEST("translate.translate_file.csharp_to_cpp17_is_written_and_proved_by_running_both", [] {
    if (const std::string missing = cap::missing_tool(*cap::find_path("csharp", "cpp17")); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = capt_work("cs-cpp17");
    std::vector<std::string> translating, checking;
    cb::translate::translation_score::Observer observer;
    observer.translating = [&](std::uint64_t done, std::uint64_t total, std::string_view) { translating.push_back(std::to_string(done) + "/" + std::to_string(total)); };
    observer.checking = [&](std::uint64_t done, std::uint64_t total, std::string_view) { checking.push_back(std::to_string(done) + "/" + std::to_string(total)); };
    const tf::Result r = capt_run("csharp", "cpp17", cb::testing::data_path("../tools/tests/translate/corpus/csharp/Sieve.cs"), work / "out", work / "scratch", observer);
    CB_CHECK(r.verdict == tf::Verdict::Agrees);
    CB_CHECK(!r.checked.empty());
    CB_CHECK(stdfs::exists(work / "out" / "Sieve.cpp"));
    CB_CHECK(stdfs::exists(work / "out" / "runtime" / "csrt.hpp"));
    CB_CHECK(std::find(r.files.begin(), r.files.end(), stdfs::path("Sieve.cpp")) != r.files.end());
    // real counts: the front end said how many functions there are, then they were written; the check went through its four steps
    CB_CHECK(translating.size() >= 3 && translating.front() == "0/0");
    CB_CHECK(translating.back() != "0/0" && translating.back().substr(0, translating.back().find('/')) == translating.back().substr(translating.back().find('/') + 1));
    const std::vector<std::string> steps = {"0/4", "1/4", "2/4", "3/4", "4/4"};
    CB_CHECK(checking == steps);
});

CB_TEST("translate.translate_file.csharp_to_csharp_is_proved_by_running_both", [] {
    if (const std::string missing = cap::missing_tool(*cap::find_path("csharp", "csharp")); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = capt_work("cs-cs");
    const tf::Result r = capt_run("csharp", "csharp", cb::testing::data_path("../tools/tests/translate/corpus/csharp/Sieve.cs"), work / "out", work / "scratch");
    CB_CHECK(r.verdict == tf::Verdict::Agrees);
    CB_CHECK(stdfs::exists(work / "out" / "Sieve.cs"));
});

CB_TEST("translate.translate_file.python_to_cpp17_is_proved_by_running_both", [] {
    if (const std::string missing = cap::missing_tool(*cap::find_path("python", "cpp17")); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = capt_work("py-cpp17");
    const tf::Result r = capt_run("python", "cpp17", cb::testing::data_path("../tools/tests/translate/corpus/python/Generators.py"), work / "out", work / "scratch");
    CB_CHECK(r.verdict == tf::Verdict::Agrees);
    if (r.verdict != tf::Verdict::Agrees) std::cerr << r.detail.substr(0, 1500) << std::endl;
    CB_CHECK(stdfs::exists(work / "out" / "Generators.cpp"));
    CB_CHECK(stdfs::exists(work / "out" / "Generators.hpp"));
    CB_CHECK(stdfs::exists(work / "out" / "runtime" / "py.hpp"));
});

CB_TEST("translate.translate_file.a_python_module_with_nothing_to_run_is_refused_and_says_what_the_check_needs", [] {
    if (const std::string missing = cap::missing_tool(*cap::find_path("python", "cpp17")); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = capt_work("py-none");
    cb::fs::write_text(work / "plain.py", "def double(x):\n    return x * 2\n");
    const tf::Result r = capt_run("python", "cpp17", work / "plain.py", work / "out", work / "scratch");
    CB_CHECK(r.verdict == tf::Verdict::Refused);
    CB_CHECK(r.detail.find("run_*") != std::string::npos);
    CB_CHECK(r.files.empty());
});

CB_TEST("translate.translate_file.a_csharp_file_that_does_not_compile_is_bad_input_and_leaves_nothing", [] {
    if (const std::string missing = cap::missing_tool(*cap::find_path("csharp", "cpp17")); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = capt_work("cs-bad");
    cb::fs::write_text(work / "Broken.cs", "class Broken { static void Main() { int x = \"text\"; } }\n");
    const tf::Result r = capt_run("csharp", "cpp17", work / "Broken.cs", work / "out", work / "scratch");
    CB_CHECK(r.verdict == tf::Verdict::BadInput);
    CB_CHECK(r.files.empty());
    CB_CHECK(!stdfs::exists(work / "out" / "Broken.cpp"));
});

CB_TEST("translate.capability.pascal_is_a_language_the_hub_writes_and_says_why_it_is_not_offered_yet", [] {
    const cap::Language* pascal = cap::find_language("pascal");
    CB_CHECK(pascal != nullptr);
    CB_CHECK(pascal != nullptr && pascal->back_end);
    const std::vector<cap::Target> list = cap::targets_for_source("java");
    const cap::Target* t = cap::find_target(list, "pascal");
    CB_CHECK(t != nullptr);
    CB_CHECK(t != nullptr && !t->supported);   // (no file-level path: the proof is `translate conform`)
    CB_CHECK(t != nullptr && t->reason == "Java to Pascal is not supported yet");
});
