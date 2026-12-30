#include "build/c_library.hpp"

#include <filesystem>
#include <string>
#include <vector>

#include "build/own_tools.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

using namespace cb;
namespace own_tools = cb::build::own_tools;

namespace {

// A folder with our headers in include, and one of our sources beside it.
std::filesystem::path folder_with(std::string_view name, std::string_view source) {
    const std::filesystem::path path = testing::work_path("c-library") / name;
    std::error_code error;
    std::filesystem::remove_all(path, error);
    for (const build::c_library::File& h : build::c_library::headers()) {
        const std::filesystem::path file = path / "include" / h.name;
        std::filesystem::create_directories(file.parent_path());
        fs::write_text(file, h.text);
    }
    fs::write_text(path / source, fs::read_text(testing::data_path("build/testdata/c_library") / source));
    return path;
}

}  // namespace

// (the sizes, offsets and limits are checked by the source itself)
CB_TEST("c_library.the_headers_without_functions", [] {
    if (!own_tools::available()) return;       // (the build tools are not in this system's kernel)
    const std::filesystem::path dir = folder_with("headers", "headers.c");
    const auto compiled = [&](build::Processor target, std::vector<std::string> words) {
        words.insert(words.begin(), {"/nologo", "/c", "/W3", "/WX"});
        words.push_back("headers.c");
        const build::ToolOutcome done = own_tools::run(own_tools::Tool::Compiler, target, words, dir, {{"INCLUDE", fs::to_text(dir / "include")}});
        CB_CHECK_EQ(done.out, "headers.c\n");
        CB_CHECK_EQ(done.exit_code, 0);
    };
    for (const char* language : {"/TC", "/TP"}) {
        for (const char* how : {"/Za", "/Gz", "/Gr", "/J"}) compiled(build::Processor::i386, {language, how});
        for (const char* how : {"/AS", "/AM", "/AC", "/AL", "/Za", "/Gc"}) compiled(build::Processor::i86, {language, how});
    }
});
