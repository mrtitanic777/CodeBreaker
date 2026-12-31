// Each directive by itself, in every format: testdata/directives.txt has the list and what comes of it.
#include "small_objects.hpp"

#include <algorithm>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "build/tools.hpp"
#include "core/crypto.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/text.hpp"

using namespace small_objects;

namespace {

namespace stdfs = std::filesystem;

constexpr std::string_view kResult = " => ";

// The start, with a call into the other object and a use of its data.
Bytes main_object(bool is_32) {
    Object o("main");
    constexpr std::uint8_t k32 = 1;                                             // (USE32, in the byte of the alignment)
    const std::uint8_t kind = static_cast<std::uint8_t>(Object::kWord | (is_32 ? k32 : 0));
    const Bytes code = is_32 ? Bytes{0xE8, 0, 0, 0, 0, 0xA1, 0, 0, 0, 0, 0xC3} : Bytes{0xE8, 0, 0, 0xA1, 0, 0, 0xC3};
    const int text = o.segment("_TEXT", "CODE", static_cast<std::uint32_t>(code.size()), kind), data = o.segment("_DATA", "DATA", 4, kind);
    o.group("DGROUP", {data});
    const int added = o.external("add_"), value = o.external("_value");
    o.defines("start_", text, 0);
    o.defines("_value", data, 2);
    o.data(text, code);
    constexpr int kOffset16 = 1, kOffset32 = 9;
    o.refers(1, is_32 ? kOffset32 : kOffset16, added, true);
    o.refers(is_32 ? 6 : 4, is_32 ? kOffset32 : kOffset16, value);
    o.data(data, Bytes{1, 2, 3, 4});
    return o.done(text);
}

Bytes extra_object(bool is_32) {
    Object o("extra");
    const Bytes code{0x90, 0xC3, 0x40, 0xC3};
    const int text = o.segment("_TEXT", "CODE", static_cast<std::uint32_t>(code.size()), static_cast<std::uint8_t>(Object::kWord | (is_32 ? 1 : 0)));
    o.defines("add_", text, 0);
    o.defines("exported_", text, 2);
    o.data(text, code);
    return o.done();
}

// Without the time of the link, wherever the program has it.
Bytes without_time(Bytes b) {
    constexpr std::size_t kNewHeader = 0x3C, kTime = 8;
    if (b.size() < kNewHeader + 4) return b;
    const std::size_t pe = b[0] == 'P' ? 0 : linking::number_at(b, kNewHeader, 4);      // (option nostub: no program for DOS in front)
    if (b[0] != 'P' && b[0] != 'M') return b;
    if (pe + kTime + 4 > b.size() || b[pe] != 'P') return b;
    const std::uint32_t time = linking::number_at(b, pe + kTime, 4);
    for (std::size_t at = pe; at + 4 <= b.size(); ++at)
        if (linking::number_at(b, at, 4) == time) linking::put_at(b, at, 0, 4);
    return b;
}

std::string made(const stdfs::path& folder, const std::string& format, const std::string& directive) {
    for (const auto& f : stdfs::directory_iterator(folder)) stdfs::remove(f.path());
    const bool is_32 = format.find("nt") != std::string::npos || format.find("vxd") != std::string::npos || format.find("raw") != std::string::npos;
    cb::fs::write_file(folder / "main.obj", main_object(is_32));
    cb::fs::write_file(folder / "extra.obj", extra_object(is_32));
    cb::fs::write_file(folder / "extra16.obj", extra_object(false));
    cb::fs::write_file(folder / "main16.obj", main_object(false));
    cb::fs::write_text(folder / "case.lnk", format + "\nname out\noption start=start_\noption map\nfile main.obj, extra.obj\n" + directive + "\n");
    const auto run = cb::build::tools::link({"@case.lnk"}, folder);

    std::string out = std::to_string(run.exit_code);
    std::vector<std::string> files;
    for (const auto& f : stdfs::directory_iterator(folder)) files.push_back(cb::fs::to_text(f.path().filename()));
    std::ranges::sort(files);
    for (const std::string& name : files) {
        if (name.ends_with(".obj") || name == "case.lnk") continue;
        constexpr std::size_t kShown = 16;
        Bytes bytes = without_time(cb::fs::read_file(folder / name));
        if (name.ends_with(".dbg")) linking::put_at(bytes, 0, 0, 4);            // (it begins with the time)
        const auto sum = cb::crypto::sha256(bytes);
        out += ", " + name + (name.ends_with(".map") ? "" : " " + cb::crypto::to_hex(ByteView(sum.data(), sum.size())).substr(0, kShown));
    }
    std::string said = run.out + run.err;
    while (said.ends_with('\n')) said.pop_back();
    if (!said.empty()) out += " | " + cb::text::replace_all(said, "\n", " / ");
    return out;
}

}  // namespace

CB_TEST("link.each_directive.makes_what_is_recorded", [] {
    const stdfs::path list = cb::testing::data_path("../kernel/Core.BuildTools/tests/link/testdata/directives.txt"), folder = cb::testing::work_path("each-directive-test");
    std::error_code error;
    stdfs::remove_all(folder, error);
    stdfs::create_directories(folder);
    std::string format, now;
    int cases = 0;
    const std::string recorded = cb::text::replace_all(cb::fs::read_text(list), "\r\n", "\n");
    for (const std::string_view line : cb::text::lines(recorded)) {
        const std::size_t cut = line.starts_with("#") ? std::string_view::npos : ("" + std::string(line)).find(kResult.substr(line.starts_with("=> ") ? 1 : 0));
        if (line.starts_with("[")) format = line.substr(1, line.find(']') - 1);
        if (cut == std::string_view::npos) {
            (now += line) += '\n';
            continue;
        }
        const std::string directive(line.substr(0, cut));
        const std::string result = directive + (directive.empty() ? "=> " : std::string(kResult)) + made(folder, format, directive);
        ++cases;
        if (!cb::testing::regold_requested() && result != line) CB_CHECK_EQ("[" + format + "] " + result, "[" + format + "] " + std::string(line));
        (now += result) += '\n';
    }
    CB_CHECK(cases > 500);
    if (cb::testing::regold_requested()) cb::fs::write_text(list, now);
});
