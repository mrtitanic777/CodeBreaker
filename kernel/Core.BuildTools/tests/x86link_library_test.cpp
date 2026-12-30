// x86link (docs/design/compiler-tools.md, "x86link: the linker") and the libraries it reads after the memory of its first pass is given back.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "build/front/library_dictionary.hpp"
#include "build/tools.hpp"
#include "build/x86link/base/cache_check.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "link/small_objects.hpp"

namespace {

namespace stdfs = std::filesystem;
namespace front = cb::build::front;
namespace linking = cb::build::linking;
using cb::Bytes;
using small_objects::Object;

constexpr std::size_t kFunctions = 20, kSize = 1000;    // (more than two of the 8 KB pages in which a library is read)

std::string name_of(std::size_t function) { return "function_" + std::to_string(function); }
Bytes code_of(std::size_t function) { return Bytes(kSize, static_cast<std::uint8_t>(function + 1)); }

// Each function in an object and a segment of its own, and the dictionary that leads to them.
Bytes library() {
    constexpr std::size_t kPage = 16;
    Bytes out{0xF0, kPage - 3, 0};
    linking::fill_up_to(out, kPage);
    std::vector<std::pair<std::string, std::uint32_t>> places;
    for (std::size_t i = 0; i < kFunctions; ++i) {
        places.emplace_back(name_of(i), static_cast<std::uint32_t>(out.size() / kPage));
        Object object(name_of(i));
        object.defines(name_of(i), object.code("TEXT_" + std::to_string(i), code_of(i)), 0);
        cb::append(out, object.done());
        linking::fill_up_to(out, kPage);
    }
    const std::size_t end = out.size(), dictionary = (end + 3 + front::kDictionaryBlock - 1) / front::kDictionaryBlock * front::kDictionaryBlock;
    out.push_back(0xF1);
    linking::put(out, static_cast<std::uint32_t>(dictionary - end - 3), 2);
    out.resize(dictionary);
    const Bytes table = front::library_dictionary(places);
    linking::put_at(out, 3, static_cast<std::uint32_t>(dictionary), 4);
    linking::put_at(out, 7, static_cast<std::uint32_t>(table.size() / front::kDictionaryBlock), 2);
    cb::append(out, table);
    return out;
}

// It begins with the far addresses of all functions of the library.
Bytes caller() {
    Object object("caller");
    const int code = object.segment("MAIN_TEXT", "CODE", 4 * kFunctions);
    std::vector<int> externals;
    for (std::size_t i = 0; i < kFunctions; ++i) externals.push_back(object.external(name_of(i)));
    object.data(code, Bytes(4 * kFunctions));
    for (std::size_t i = 0; i < kFunctions; ++i) object.refers(static_cast<std::uint32_t>(4 * i), 3, externals[i]);
    return object.done(code);
}

std::size_t word(const Bytes& in, std::size_t at) { return static_cast<std::size_t>(in.at(at)) | static_cast<std::size_t>(in.at(at + 1)) << 8; }

}  // namespace

// OPTION ELIMINATE and OPTION UNUSEDCOMDATS give the memory of the first pass back while the libraries are still read.
CB_TEST("build.x86link_library.a_library_is_read_after_the_first_pass_is_given_back", [] {
    const stdfs::path folder = cb::testing::work_path("x86link-library-test");
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    stdfs::create_directories(folder);
    cb::fs::write_file(folder / "a.obj", caller());
    cb::fs::write_file(folder / "many.lib", library());

    // This one does not hang on what the memory is used for next, as the links below do.
    CB_CHECK(cb_wlink::page_table_outlives_pass1(cb::fs::to_text(folder / "many.lib")));

    for (const std::string option : {"", ",eliminate", ",likelink,unusedcomdats"}) {
        const auto run = cb::build::tools::link({"format", "dos", "option", "quiet,nodefaultlibs" + option, "name", "t.exe", "file", "a.obj", "library", "many.lib"}, folder, {{"CB_WLINK", "x86link"}});
        CB_CHECK_EQ(run.exit_code, 0);
        if (run.exit_code != 0) {
            std::cout << run.out << run.err;
            continue;
        }
        const Bytes program = cb::fs::read_file(folder / "t.exe");
        const std::size_t image = 16 * word(program, 8);
        for (std::size_t i = 0; i < kFunctions; ++i) {
            const std::size_t at = image + 16 * word(program, image + 4 * i + 2) + word(program, image + 4 * i);
            const Bytes code = code_of(i);
            CB_CHECK(at + kSize <= program.size() && std::equal(code.begin(), code.end(), program.begin() + static_cast<std::ptrdiff_t>(at)));
        }
    }
});
