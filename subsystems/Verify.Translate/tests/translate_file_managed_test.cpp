// cb-unity: alone (test helpers named for this module)
// Tests of the C# paths whose target is written from Java-shaped L2 (translate_file_managed.hpp): C# to Java and C# to C. Each program of the corpus
// (tools/tests/translate/corpus/csharp_java, and the C# corpus's Shapes and Accounts) runs as C# and as its translation, and the two must print the same; the
// programs the rule set cannot carry are refused with the reason named.
#include "conform/translate_file_managed.hpp"

#include <algorithm>
#include <iostream>
#include <tuple>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "translate/capability.hpp"
#include "conform/conform.hpp"
#include "translate/registry.hpp"

namespace {

namespace cap = cb::translate::capability;
namespace tf = cb::translate::translate_file;
namespace stdfs = std::filesystem;

stdfs::path mt_work(const std::string& name) {
    const stdfs::path p = cb::testing::work_path("translate-file-tests") / name;
    std::error_code ec;
    stdfs::remove_all(p, ec);
    cb::fs::make_dirs(p);
    return p;
}

tf::Result mt_run(const std::string& to, const stdfs::path& input, const std::string& tag) {
    const stdfs::path work = mt_work("managed-" + to + "-" + tag);
    cb::translate::translation_score::Environment environment{cb::config::Config::load(cb::testing::data_path("..")), {}};
    const tf::Result r = tf::run(*cap::find_path("csharp", to), input, work / "out", work / "scratch", environment);
    if (r.verdict != tf::Verdict::Agrees) std::cerr << tag << " -> " << to << ": " << r.detail.substr(0, 1500) << std::endl;
    std::error_code ec;
    stdfs::remove_all(work, ec);
    return r;
}

stdfs::path mt_corpus(const std::string& file) { return cb::testing::data_path("../tools/tests/translate/corpus/" + file); }

void mt_agrees(const std::string& to, const std::string& file) {
    const cap::Path* path = cap::find_path("csharp", to);
    CB_CHECK(path != nullptr);
    if (path == nullptr) return;
    if (const std::string missing = cap::missing_tool(*path); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const tf::Result r = mt_run(to, mt_corpus(file), stdfs::path(file).stem().string());
    CB_CHECK(r.verdict == tf::Verdict::Agrees);
}

}  // namespace

CB_TEST("translate.managed.paths_are_registered_and_have_a_runner", [] {
    for (const char* to : {"java", "c", "go", "rust"}) {
        const cap::Path* path = cap::find_path("csharp", to);
        CB_CHECK(path != nullptr);
        if (path != nullptr) {
            CB_CHECK(tf::can_run(*path));
            CB_CHECK_EQ(path->judge, "translate_file");
        }
    }
});

CB_TEST("translate.managed.csharp_to_java.control", [] { mt_agrees("java", "csharp_java/Control.cs"); });
CB_TEST("translate.managed.csharp_to_java.numbers", [] { mt_agrees("java", "csharp_java/Numbers.cs"); });
CB_TEST("translate.managed.csharp_to_java.text", [] { mt_agrees("java", "csharp_java/Text.cs"); });
CB_TEST("translate.managed.csharp_to_java.errors", [] { mt_agrees("java", "csharp_java/Errors.cs"); });
CB_TEST("translate.managed.csharp_to_java.collections", [] { mt_agrees("java", "csharp_java/Collections.cs"); });
CB_TEST("translate.managed.csharp_to_java.shapes", [] { mt_agrees("java", "csharp/Shapes.cs"); });

CB_TEST("translate.managed.csharp_to_go.numbers", [] { mt_agrees("go", "csharp_java/Numbers.cs"); });
CB_TEST("translate.managed.csharp_to_go.text", [] { mt_agrees("go", "csharp_java/Text.cs"); });
CB_TEST("translate.managed.csharp_to_go.errors", [] { mt_agrees("go", "csharp_java/Errors.cs"); });
CB_TEST("translate.managed.csharp_to_go.collections", [] { mt_agrees("go", "csharp_java/Collections.cs"); });
CB_TEST("translate.managed.csharp_to_go.shapes", [] { mt_agrees("go", "csharp/Shapes.cs"); });
CB_TEST("translate.managed.csharp_to_rust.control", [] { mt_agrees("rust", "csharp_java/Control.cs"); });
CB_TEST("translate.managed.csharp_to_rust.numbers", [] { mt_agrees("rust", "csharp_java/Numbers.cs"); });
CB_TEST("translate.managed.csharp_to_rust.text", [] { mt_agrees("rust", "csharp_java/Text.cs"); });
CB_TEST("translate.managed.csharp_to_rust.errors", [] { mt_agrees("rust", "csharp_java/Errors.cs"); });
CB_TEST("translate.managed.csharp_to_rust.shapes", [] { mt_agrees("rust", "csharp/Shapes.cs"); });
// What the Go and Rust back ends for Java do not write is refused with the reason (a labelled block in Go, a generic class in Rust). A list's element comes out of `get`
// as the Object the library declares and is typed as the element the C# said (the rule set csharp), so Go casts it (Collections, `items[1].Qty += 5`).
CB_TEST("translate.managed.csharp_to_go_and_rust.what_the_java_rule_sets_do_not_write_is_refused", [] {
    for (const auto& [to, file, reason] : {std::tuple<const char*, const char*, const char*>{"go", "csharp_java/Control.cs", "labeled block"}, {"rust", "csharp_java/Collections.cs", "generic class"}}) {
        const cap::Path* path = cap::find_path("csharp", to);
        CB_CHECK(path != nullptr);
        if (path == nullptr || !cap::missing_tool(*path).empty()) continue;
        const tf::Result r = mt_run(to, mt_corpus(file), stdfs::path(file).stem().string());
        CB_CHECK(r.verdict == tf::Verdict::Refused);
        CB_CHECK(r.detail.find(reason) != std::string::npos);
    }
});

CB_TEST("translate.managed.csharp_to_c.control", [] { mt_agrees("c", "csharp_java/Control.cs"); });
CB_TEST("translate.managed.csharp_to_c.numbers", [] { mt_agrees("c", "csharp_java/Numbers.cs"); });
CB_TEST("translate.managed.csharp_to_c.text", [] { mt_agrees("c", "csharp_java/Text.cs"); });
CB_TEST("translate.managed.csharp_to_c.errors", [] { mt_agrees("c", "csharp_java/Errors.cs"); });
CB_TEST("translate.managed.csharp_to_c.collections", [] { mt_agrees("c", "csharp_java/Collections.cs"); });
CB_TEST("translate.managed.csharp_to_c.shapes", [] { mt_agrees("c", "csharp/Shapes.cs"); });

// C as C#: the pointer-free subset, each program run as C (clang) and as C# (csc and .NET).
namespace {
void mt_c_agrees(const std::string& file, const char* to = "csharp") {
    const cap::Path* path = cap::find_path("c", to);
    CB_CHECK(path != nullptr);
    if (path == nullptr) return;
    if (const std::string missing = cap::missing_tool(*path); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = mt_work(std::string("managed-c-") + to + "-" + file);
    cb::translate::translation_score::Environment environment{cb::config::Config::load(cb::testing::data_path("..")), {}};
    const tf::Result r = tf::run(*path, mt_corpus("c_csharp/" + file), work / "out", work / "scratch", environment);
    if (r.verdict != tf::Verdict::Agrees) std::cerr << file << " -> " << to << ": " << r.detail.substr(0, 1500) << std::endl;
    CB_CHECK(r.verdict == tf::Verdict::Agrees);
    std::error_code ec;
    stdfs::remove_all(work, ec);
}
}  // namespace

CB_TEST("translate.managed.c_to_csharp.control", [] { mt_c_agrees("control.c"); });
CB_TEST("translate.managed.c_to_java.control", [] { mt_c_agrees("control.c", "java"); });
CB_TEST("translate.managed.c_to_java.numbers", [] { mt_c_agrees("numbers.c", "java"); });
CB_TEST("translate.managed.c_to_java.pointers_and_floats_through_the_emulated_memory", [] { mt_c_agrees("refused.c", "java"); });   // (what C# declines, Java's emulated memory carries)
CB_TEST("translate.managed.c_to_csharp.numbers", [] { mt_c_agrees("numbers.c"); });

CB_TEST("translate.managed.c_to_csharp.pointers_through_unsafe_code", [] { mt_c_agrees("pointers.c"); });
CB_TEST("translate.managed.c_to_java.pointers_through_the_emulated_memory", [] { mt_c_agrees("pointers.c", "java"); });

CB_TEST("translate.managed.c_to_csharp.a_function_pointer_a_float_and_a_goto_are_refused_with_their_reasons", [] {
    const cap::Path* path = cap::find_path("c", "csharp");
    if (path == nullptr) return;
    if (const std::string missing = cap::missing_tool(*path); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = mt_work("managed-c-refused");
    cb::translate::translation_score::Environment environment{cb::config::Config::load(cb::testing::data_path("..")), {}};
    const tf::Result r = tf::run(*path, mt_corpus("c_csharp/unsupported.c"), work / "out", work / "scratch", environment);
    if (r.verdict == tf::Verdict::Refused) std::cerr << r.detail << std::endl;
    CB_CHECK(r.verdict == tf::Verdict::Refused);
    CB_CHECK(r.files.empty());
    for (const char* what : {"function pointer", "floating-point", "goto"}) CB_CHECK(r.detail.find(what) != std::string::npos);
    std::error_code ec;
    stdfs::remove_all(work, ec);
});

// What Java cannot carry is refused, and the reasons name it; nothing is handed over.
CB_TEST("translate.managed.what_java_cannot_carry_is_refused_with_its_reasons", [] {
    for (const char* to : {"java", "c"}) {
        const cap::Path* path = cap::find_path("csharp", to);
        if (path == nullptr || !cap::missing_tool(*path).empty()) continue;
        const tf::Result r = mt_run(to, mt_corpus("csharp_java/Refused.cs"), "Refused");
        CB_CHECK(r.verdict == tf::Verdict::Refused);
        CB_CHECK(r.files.empty());
        for (const char* what : {"struct", "Dictionary", "unsigned", "floating-point"}) CB_CHECK(r.detail.find(what) != std::string::npos);
    }
});

// The suite's rows for these two paths: every C# program of the conformance corpus written as Java and as C and run beside the reference. None may be wrong or
// fail to compile (a program the rule set cannot carry is refused with its reason), and the constructs the rule set carries agree.
CB_TEST("translate.managed.the_conformance_suite_has_rows_for_csharp_as_java_and_as_c", [] {
    namespace cf = cb::translate::conform;
    for (const char* tool : {"dotnet", "jdk", "cc"})
        if (const std::string missing = cf::missing_tool(tool); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const cf::Environment environment{cb::config::Config::load(cb::testing::data_path(".."))};
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment.config));
    cf::Options options;
    options.backends = {"java", "c"};
    options.langs = {"csharp"};
    options.jobs = 4;
    options.work = mt_work("conform-managed");
    const std::vector<cf::Result> results = cf::run(environment, corpus, cb::translate::registry::standard(), options);
    std::size_t agrees[2] = {0, 0};
    for (const cf::Result& r : results) {
        if (r.verdict != cf::Verdict::Agrees) std::cerr << r.case_id << " -> " << r.target << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 300) << std::endl;
        CB_CHECK(r.verdict == cf::Verdict::Agrees || r.verdict == cf::Verdict::Refused);
        if (r.verdict == cf::Verdict::Agrees) ++agrees[r.target == "java" ? 0 : 1];
    }
    std::cerr << "csharp as java: " << agrees[0] << " agree, as c: " << agrees[1] << " agree, of " << results.size() / 2 << std::endl;
    CB_CHECK(agrees[0] > 0 && agrees[1] > 0);
});

// Python as Java and as C: a module's run_* functions answered by CPython and by the translation.
namespace {
tf::Result mt_python(const std::string& to, const std::string& file, const std::string& tag) {
    const cap::Path* path = cap::find_path("python", to);
    if (path == nullptr) throw cb::testing::Skipped("needs a python to " + to + " path");
    if (const std::string missing = cap::missing_tool(*path); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const stdfs::path work = mt_work("managed-py-" + to + "-" + tag);
    cb::translate::translation_score::Environment environment{cb::config::Config::load(cb::testing::data_path("..")), {}};
    const tf::Result r = tf::run(*path, mt_corpus("python_java/" + file), work / "out", work / "scratch", environment);
    if (r.verdict != tf::Verdict::Agrees) std::cerr << file << " -> " << to << ": " << r.detail.substr(0, 1500) << std::endl;
    std::error_code ec;
    stdfs::remove_all(work, ec);
    return r;
}
}  // namespace

CB_TEST("translate.managed.python_to_java.basics", [] { CB_CHECK(mt_python("java", "Basics.py", "basics").verdict == tf::Verdict::Agrees); });
CB_TEST("translate.managed.python_to_c.basics", [] { CB_CHECK(mt_python("c", "Basics.py", "basics").verdict == tf::Verdict::Agrees); });
CB_TEST("translate.managed.python_to_java_refuses_a_float_and_a_dict_with_reasons", [] {
    const cap::Path* path = cap::find_path("python", "java");
    if (path == nullptr) return;
    if (const std::string missing = cap::missing_tool(*path); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const tf::Result r = mt_python("java", "Refused.py", "refused");
    CB_CHECK(r.verdict == tf::Verdict::Refused);
    CB_CHECK(r.files.empty());
    CB_CHECK(!r.detail.empty());
});

// Java as C# in the conformance suite: Integer.MIN_VALUE / -1 wraps in Java and used to throw OverflowException in C#; the integer widths program is the other
// one that did not compile.
CB_TEST("translate.managed.java_as_csharp_integer_overflow_and_widths_agree_in_the_suite", [] {
    namespace cf = cb::translate::conform;
    for (const char* tool : {"dotnet", "jdk"})
        if (const std::string missing = cf::missing_tool(tool); !missing.empty()) throw cb::testing::Skipped("needs " + missing);
    const cf::Environment environment{cb::config::Config::load(cb::testing::data_path(".."))};
    const cf::Corpus corpus = cf::Corpus::load(cf::Corpus::default_root(environment.config));
    for (const char* construct : {"integer_overflow", "integer_widths"}) {
        cf::Options options;
        options.backends = {"csharp"};
        options.langs = {"java"};
        options.constructs = {construct};
        options.jobs = 2;
        options.refresh = true;
        options.work = mt_work(std::string("conform-java-cs-") + construct);
        const std::vector<cf::Result> results = cf::run(environment, corpus, cb::translate::registry::standard(), options);
        for (const cf::Result& r : results) {
            if (r.verdict != cf::Verdict::Agrees) std::cerr << r.case_id << " -> " << r.target << ": " << cf::word(r.verdict) << " " << r.detail.substr(0, 600) << std::endl;
            CB_CHECK(r.verdict == cf::Verdict::Agrees);
        }
        CB_CHECK(!results.empty());
    }
});
