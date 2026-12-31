#include "core/data_file.hpp"

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace {

namespace data_file = cb::data_file;
namespace fs = cb::fs;
namespace stdfs = std::filesystem;

// The least a 64-bit DLL's header can be: one section of nothing.
std::string small_pe() {
    std::string f(0x400, '\0');
    const auto put = [&](std::size_t at, std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) f[at + static_cast<std::size_t>(i)] = static_cast<char>(value >> (8 * i) & 0xFF);
    };
    f.replace(0, 2, "MZ");
    put(0x3C, 0x80, 4);
    f.replace(0x80, 2, "PE");
    put(0x86, 1, 2);          // sections
    put(0x94, 0xF0, 2);       // the optional header's size
    put(0x98, 0x20B, 2);
    put(0x98 + 32, 0x1000, 4);
    put(0x98 + 36, 0x200, 4);
    put(0x98 + 56, 0x2000, 4);
    put(0x98 + 60, 0x400, 4);
    f.replace(0x188, 5, ".text");
    put(0x188 + 8, 0x10, 4);
    put(0x188 + 12, 0x1000, 4);
    return f;
}

// And a Linux library's, with `sections` empty sections.
std::string small_elf(bool wide, int sections) {
    std::string f("\x7F" "ELF");
    f += wide ? '\2' : '\1';
    f.resize(64 + static_cast<std::size_t>(sections) * (wide ? 64 : 40), '\0');
    f[wide ? 0x28 : 0x20] = 64;
    f[wide ? 0x3C : 0x30] = static_cast<char>(sections);
    return f;
}

// A downloaded CodeBreaker's folder: four files in its Core, none of them on the disk.
struct Download {
    fs::ScopedTempDir dir{"cb-data-file"};
    stdfs::path root = dir.path() / "CodeBreaker";
    stdfs::path core() const { return data_file::carrier(root); }
    Download() {
        const stdfs::path from = dir.path() / "from";
        fs::write_text(from / "config" / "tools" / "java.json", "{\"id\": 1}");
        fs::write_text(from / "config" / "tools" / "Go.json", "{\"id\": 2}");
        fs::write_text(from / "config" / "tools.txt", "beside the folder");
        fs::write_text(from / "config" / "empty.txt", "");
        fs::write_file(core(), cb::as_bytes(small_pe()));
        CB_CHECK_EQ(data_file::write(from, core()), std::size_t{4});
    }
};

}  // namespace

CB_TEST("core.data_file.its_files_are_read_as_if_they_lay_in_the_folder", [] {
    const Download d;
    const stdfs::path tools = d.root / "config" / "tools";
    CB_CHECK(data_file::is_root(d.root));
    CB_CHECK_EQ(fs::read_text(tools / "java.json"), "{\"id\": 1}");
    CB_CHECK_EQ(fs::read_text(tools / "go.JSON"), "{\"id\": 2}");   // (as Windows compares names)
    CB_CHECK_EQ(fs::read_text(d.root / "config" / "." / "tools.txt"), "beside the folder");
    CB_CHECK_EQ(fs::file_size(tools / "java.json"), std::uint64_t{9});
    CB_CHECK_EQ(fs::file_size(d.root / "config" / "empty.txt"), std::uint64_t{0});
    {
        fs::MappedFile first(tools / "java.json");
        fs::MappedFile second = std::move(first);
        CB_CHECK_EQ(cb::as_text(second.view()), "{\"id\": 1}");
    }
    CB_CHECK_EQ(fs::read_text(tools / "java.json"), "{\"id\": 1}");   // (a view that went took nothing with it)
    CB_CHECK(fs::last_write_time(tools) == fs::last_write_time(d.core()));

    CB_CHECK(fs::is_file(tools / "java.json") && !fs::is_folder(tools / "java.json"));
    CB_CHECK(fs::is_folder(tools) && !fs::is_file(tools) && fs::is_there(tools));
    CB_CHECK(!fs::is_there(d.root / "config" / "tool") && !fs::is_there(tools / "java.json" / "x"));
    CB_CHECK_THROWS_AS(cb::NotFoundError, fs::read_text(tools / "rust.json"));
    CB_CHECK(!stdfs::exists(d.root / "config"));   // nothing was unpacked
});

CB_TEST("core.data_file.a_file_on_the_disk_goes_first", [] {
    const Download d;
    const stdfs::path tools = d.root / "config" / "tools";
    CB_CHECK_EQ(fs::files_in(tools).size(), std::size_t{2});
    CB_CHECK_EQ(fs::files_in(d.root / "config", true).size(), std::size_t{4});
    CB_CHECK_EQ(fs::folders_in(d.root / "config").size(), std::size_t{1});
    fs::write_text(tools / "java.json", "mine");
    fs::write_text(tools / "new.json", "new");
    CB_CHECK_EQ(fs::read_text(tools / "java.json"), "mine");
    CB_CHECK_EQ(fs::files_in(tools).size(), std::size_t{3});
    CB_CHECK_EQ(fs::folders_in(d.root / "config").size(), std::size_t{1});
    fs::append_file(d.root / "config" / "tools.txt", cb::as_bytes(", and a line"));   // (what was there stays)
    CB_CHECK_EQ(fs::read_text(d.root / "config" / "tools.txt"), "beside the folder, and a line");
});

CB_TEST("core.data_file.the_same_files_give_the_same_bytes", [] {
    const Download a, b;
    CB_CHECK(fs::read_file(a.core()) == fs::read_file(b.core()));
    CB_CHECK_EQ(data_file::source_of(a.root / "config")->id, data_file::source_of(b.root / "config")->id);
    const stdfs::path other = a.dir.path() / "from", program = data_file::carrier(a.dir.path() / "other");
    fs::write_text(other / "config" / "empty.txt", "x");
    fs::write_file(program, cb::as_bytes(small_pe()));
    data_file::write(other, program);
    CB_CHECK(data_file::source_of(a.dir.path() / "other" / "config")->id != data_file::source_of(a.root / "config")->id);
});

CB_TEST("core.data_file.linux_libraries_hold_them_too", [] {
    const Download d;
    int folder = 0;
    for (const bool wide : {false, true})
        for (const int sections : {0, 3}) {
            const stdfs::path root = d.dir.path() / ("elf" + std::to_string(++folder)), program = data_file::carrier(root);
            fs::write_file(program, cb::as_bytes(small_elf(wide, sections)));
            CB_CHECK_EQ(data_file::write(d.dir.path() / "from", program), std::size_t{4});
            CB_CHECK_EQ(fs::read_text(root / "config" / "tools" / "java.json"), "{\"id\": 1}");
            CB_CHECK_THROWS_AS(cb::FormatError, data_file::write(d.dir.path() / "from", program));   // (once is enough)
        }
});

CB_TEST("core.data_file.a_core_without_files_is_passed_over", [] {
    const Download d;
    const stdfs::path inner = d.root / "build";
    fs::write_file(data_file::carrier(inner), cb::as_bytes(small_pe()));
    CB_CHECK(!data_file::is_root(inner));
    CB_CHECK(!data_file::find(inner / "config" / "tools.txt"));   // (nor is it the outer folder's config/tools.txt)
    CB_CHECK(data_file::is_root(d.root));
});

CB_TEST("core.data_file.a_damaged_one_is_refused", [] {
    const Download d;
    const cb::Bytes whole = fs::read_file(d.core());
    constexpr std::size_t kData = 0x400;   // where the section starts
    int folder = 0;
    const auto refused = [&](cb::Bytes bytes) {
        const stdfs::path root = d.dir.path() / ("bad" + std::to_string(++folder));
        fs::write_file(data_file::carrier(root), bytes);
        CB_CHECK_THROWS_AS(cb::FormatError, data_file::find(root / "config" / "tools.txt"));
    };
    for (const std::size_t at : {std::size_t{0}, std::size_t{11}, std::size_t{15}, std::size_t{19}, std::size_t{31}, std::size_t{39}}) {   // the magic, the counts, a record's fields
        cb::Bytes changed = whole;
        changed[kData + at] = 0x7F;
        refused(std::move(changed));
    }
    // A file cut short holds nothing: the section reaches past its end.
    const stdfs::path cut = d.dir.path() / "cut";
    fs::write_file(data_file::carrier(cut), cb::Bytes(whole.begin(), whole.begin() + kData + 40));
    CB_CHECK(!data_file::is_root(cut));
    CB_CHECK_THROWS_AS(cb::FormatError, data_file::write(d.dir.path() / "from", d.dir.path() / "from" / "config" / "tools.txt"));   // (not a program)
});
