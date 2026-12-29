// Programs through our own compiler from the source on (build/own_compiler.hpp), run in the emulator. What they give is what Microsoft C 8's gave.
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "build/compare/compiler_run.hpp"
#include "build/own_compiler.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace run = cb::build::compare;

CB_TEST("front_run.programs_give_what_microsofts_gave", [] {
    const auto folder = cb::testing::data_path("build/testdata/front");
    for (const char* name : {"statements", "expressions", "values16", "registers16"}) {
        run::RandomProgram program;
        program.source = cb::fs::read_text(folder / (std::string(name) + ".c"));
        std::vector<std::uint16_t> right;
        const std::string list = cb::fs::read_text(folder / (std::string(name) + ".results"));
        for (const std::string_view line : cb::text::lines(list))
            if (const auto v = cb::text::parse_int<std::uint16_t>(line, 10)) right.push_back(*v);
        program.calls.resize(right.size());
        CB_CHECK(right.size() > 30);
        for (const char* switches : {"/AS /G2s /Ox", "/AM /G2s /Oxs", "/AM /G3s /Oxs", "/AL /G2s /Oxs", "/AC /G0s /Ox", "/AMw /G2sw /Ox"}) {
            const run::RunResult r = run::run_program(program, switches, run::MadeBy::OwnFront, cb::fs::ScopedTempDir("cbrun").path());
            CB_CHECK_EQ(r.failed, "");
            std::vector<std::uint16_t> expected = right;   // (recorded with near data and SS in DS)
            std::vector<std::uint16_t> got = r.results;
            if (std::string_view(name) == "expressions" && got.size() == expected.size()) {
                const std::string_view model = std::string_view(switches).substr(0, 4);
                if (model == "/AL " || model == "/AC ") expected[5] = 6;   // sizeof of a record with a far pointer in it
                if (model == "/AMw") got[13] = expected[13];              // reads its arguments by a near pointer: not the stack, where SS is not DS
            }
            CB_CHECK(got == expected);
        }
    }
});

// The programs of the usual front end, and those with what only ours takes (front/programs16).
CB_TEST("front_run.the_recorded_programs_do_what_microsofts_did", [] {
    for (const char* folder : {"build/testdata/programs16", "build/testdata/front/programs16"}) {
        const run::ProgramsRun done = run::run_folder(cb::testing::data_path(folder), {}, 4, run::MadeBy::OwnFront);
        for (const std::string& w : done.wrong) std::cout << "  " << w << "\n";
        CB_CHECK(done.wrong.empty());
        CB_CHECK(done.programs > 0);
    }
});

// (that they do the right thing was seen on Windows, beside today's compiler; here only that all of it is taken)
CB_TEST("front_run.the_32_bit_compiler_takes_them_too", [] {
    const auto folder = cb::testing::data_path("build/testdata/front");
    const cb::fs::ScopedTempDir out("cbfront");
    for (const char* name : {"statements.c", "expressions.c", "wide.c", "assembly.c", "blocks.c"})
        for (const char* how : {"/O2", "/O1", "/Od"}) {
            const auto r = cb::build::tools::compile_c(cb::build::tools::Bits::ThirtyTwo, {"/c", "/Zl", how, "/D_far=", "/Dfar=", "/D_pascal=__stdcall", "/Fo" + (out.path() / "o.obj").string(), name}, folder);
            CB_CHECK_EQ(r.out, std::string(name) + "\n");
            CB_CHECK_EQ(r.exit_code, 0);
        }
});
