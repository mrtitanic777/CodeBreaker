// Tests of DotNet.dll through its client (dotnet_client/dotnet_client.hpp): what comes back through the DLL's C functions is what the .NET
// library itself gives, which these tests call beside it.
#include "dotnet_client/dotnet_client.hpp"

#include <sstream>
#include <thread>

#include <nlohmann/json.hpp>

#include "CbDotNet.h"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "dotnet/decompiler/csharp/l2_syntax_builder.hpp"
#include "dotnet/decompiler/ilspycmd/ilspycmd_program.hpp"
#include "dotnet/decompiler/metadata/metadata_file.hpp"
#include "l2/l2.hpp"
#include "translate/rules/java_csharp.hpp"

using namespace cb;

namespace {

namespace stdfs = std::filesystem;
namespace ir = cb::translate::ir;
namespace csharp = cb::dotnet::decompiler::csharp;

stdfs::path dc_sample() { return testing::data_path("dotnet/testdata/inputs/Sample.dll"); }

// The same units written by the library and through the DLL. How many files there were.
std::size_t dc_same_csharp(const stdfs::path& documents, const translate::l2::Restater& restate, const stdfs::path& runtime_dir) {
    Arena arena;
    std::vector<ir::Node*> units;
    for (const Json& doc : json::load(documents)) units.push_back(translate::l2::from_json(arena, doc));
    const dotnet_client::CSharp through = dotnet_client::write_csharp(units, {restate, runtime_dir});
    csharp::L2CSharpProgram direct(units, {restate, runtime_dir});
    CB_CHECK_EQ(through.files.size(), direct.files().size());
    for (std::size_t i = 0; i < through.files.size() && i < direct.files().size(); ++i) {
        CB_CHECK_EQ(through.files[i].name, direct.files()[i].name);
        CB_CHECK(through.files[i].text == direct.files()[i].text);
    }
    CB_CHECK_EQ(through.declined.size(), direct.ledger().size());
    for (std::size_t i = 0; i < through.declined.size() && i < direct.ledger().size(); ++i) {
        const csharp::L2Gap& gap = direct.ledger()[i];
        CB_CHECK_EQ(through.reasons()[i], gap.where + " " + gap.kind + ": " + gap.why);
    }
    return through.files.size();
}

std::size_t dc_each_document(const stdfs::path& folder, std::string_view prefix, const translate::l2::Restater& restate) {
    std::size_t programs = 0;
    for (const stdfs::directory_entry& e : stdfs::directory_iterator(folder)) {
        const std::string name = fs::to_text(e.path().filename());
        if (!e.is_regular_file() || !name.starts_with(prefix) || !name.ends_with(".l2.json")) continue;
        if (dc_same_csharp(e.path(), restate, testing::data_path("../config/translate/dotnet/runtime")) != 0) ++programs;
    }
    return programs;
}

}  // namespace

CB_TEST("dotnet_client.csharp_is_the_librarys_own", [] { CB_CHECK(dc_each_document(testing::data_path("translate/testdata"), "csharp_", {}) >= 10); });

CB_TEST("dotnet_client.java_restated_here_is_written_there", [] {
    const java::apimap::Registry registry = java::apimap::Registry::load(testing::data_path("../config/java/api_maps"));
    CB_CHECK(dc_each_document(testing::data_path("translate/testdata/csharp_java"), "", translate::rules::java_csharp::csharp_restater(registry)) >= 9);
});

CB_TEST("dotnet_client.the_decompiler_says_what_the_library_says", [] {
    for (const std::vector<std::string>& options : {std::vector<std::string>{}, {"-l", "c"}, {"-il"}, {"--no-such-option"}}) {
        std::vector<std::string> args = options;
        args.push_back(fs::to_text(dc_sample()));
        std::ostringstream out, err;
        const int code = dotnet::decompiler::ilspycmd::run_ilspycmd(args, out, err);
        const dotnet_client::Decompiled ran = dotnet_client::run_decompiler(args);
        CB_CHECK_EQ(ran.exit_code, code);
        CB_CHECK(ran.out == out.str());
        CB_CHECK(ran.err == err.str());
    }
});

CB_TEST("dotnet_client.an_assembly_is_read_from_a_file_and_from_memory", [] {
    CB_CHECK_EQ(dotnet_client::assembly_name(dc_sample()), std::string("Sample"));
    const Bytes image = fs::read_file(dc_sample());
    CB_CHECK_EQ(dotnet_client::assembly_name("other.dll", image), std::string("Sample"));
    CB_CHECK(!dotnet_client::assembly_references(dc_sample()).empty());
    bool circle = false;
    for (const dotnet_client::TypeName& t : dotnet_client::assembly_types(dc_sample())) circle |= t.name_space == "Sample" && t.name == "Circle";
    CB_CHECK(circle);
});

CB_TEST("dotnet_client.an_error_inside_the_dll_is_the_same_error_here", [] {
    const auto told = [](const auto& call) -> std::pair<std::string, std::string> {
        try {
            call();
        } catch (const Error& e) {
            try {
                e.raise();   // (a stored error is thrown again as what it was)
            } catch (const Error& again) {
                CB_CHECK_EQ(exit_code_of(again), exit_code_of(e));
                return {std::string(again.kind()), again.what()};
            }
        }
        return {};
    };
    const stdfs::path missing = "no-such-folder/no-such.dll";
    const auto direct = told([&] { (void)dotnet::decompiler::metadata::PEFile::open(missing); });
    CB_CHECK(!direct.first.empty());
    CB_CHECK(told([&] { (void)dotnet_client::assembly_name(missing); }) == direct);
    CB_CHECK(told([&] { dotnet_client::read_resources(missing, [](const std::string&, std::optional<ByteView>) {}); }) == direct);
    const Bytes nothing;
    CB_CHECK(told([&] { (void)dotnet_client::assembly_name("empty.dll", nothing); }) ==
             told([&] { (void)dotnet::decompiler::metadata::PEFile::from_bytes("empty.dll", {}); }));
});

CB_TEST("dotnet_client.several_threads_at_once", [] {
    const std::vector<std::string> args{fs::to_text(dc_sample())};
    const std::string expected = dotnet_client::run_decompiler(args).out;
    std::vector<std::string> got(4);
    {
        std::vector<std::jthread> threads;
        for (std::string& g : got) threads.emplace_back([&g, &args] { g = dotnet_client::run_decompiler(args).out; });
    }
    for (const std::string& g : got) CB_CHECK(!g.empty() && g == expected);
});
