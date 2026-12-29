// The linker and what is seldom in the objects of Open Watcom's compiler: COMDATs whose segment the linker is to choose
// (Microsoft's C++ compiler and ours write the inline functions of the medium and large models so), and segments of a
// part of an object. The objects are written here, record by record.
#include "build/x86link/x86link.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"

namespace cb::build {
namespace {

namespace stdfs = std::filesystem;

stdfs::path fresh(const std::string& name) {
    const stdfs::path folder = testing::work_path("x86link-comdat-test") / name;
    std::error_code ec;
    stdfs::remove_all(folder, ec);
    stdfs::create_directories(folder);
    return folder;
}

constexpr std::uint8_t far_code = 0x11; // (any of several equal ones is taken; the low digit is the kind of segment)
constexpr std::uint8_t far_data = 0x12;

struct Comdat {
    std::string_view name;
    std::uint8_t place = far_code;
    std::vector<std::size_t> pieces; // the bytes in the first record and in those that go on with it
    std::uint8_t fill = 0;
    bool is_static = false;
    std::uint8_t added = 0; // to its first byte, by a record that follows it (Microsoft C writes jumps so)
};

void append_word(Bytes& to, std::size_t value) {
    to.push_back(static_cast<std::uint8_t>(value));
    to.push_back(static_cast<std::uint8_t>(value >> 8));
}

void append_record(Bytes& object, std::uint8_t type, const Bytes& content) {
    object.push_back(type);
    append_word(object, content.size() + 1);
    object.insert(object.end(), content.begin(), content.end());
    object.push_back(0); // (no checksum)
}

void append_name(Bytes& to, std::string_view name) {
    to.push_back(static_cast<std::uint8_t>(name.size()));
    to.insert(to.end(), name.begin(), name.end());
}

// An object with a segment SEGMENT of the class CODE that holds far pointers to `wanted`, then a function `start` when
// `starts`; behind it the comdats.
Bytes object_of(std::string_view segment, const std::vector<std::string_view>& wanted, bool starts,
                const std::vector<Comdat>& comdats) {
    Bytes object, names, header;
    append_name(header, segment);
    append_record(object, 0x80, header);
    for (const std::string_view name : {std::string_view(), segment, std::string_view("CODE")})
        append_name(names, name);
    append_record(object, 0x96, names);
    for (const Comdat& c : comdats) {
        Bytes name;
        append_name(name, c.name);
        append_record(object, c.is_static ? 0xCA : 0x96, name);
    }

    const std::size_t pointers = 4 * wanted.size();
    Bytes definition = {0x68}; // on a paragraph, public
    append_word(definition, pointers + 1);
    definition.insert(definition.end(), {2, 3, 1});
    append_record(object, 0x98, definition);
    if (starts) {
        Bytes start = {0, 1};
        append_name(start, "start");
        append_word(start, pointers);
        start.push_back(0);
        append_record(object, 0x90, start);
    }
    Bytes data = {1, 0, 0}, fixups;
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        Bytes external;
        const auto own = std::ranges::find_if(comdats, [&](const Comdat& c) { return c.is_static && c.name == wanted[i]; });
        if (own != comdats.end()) external.push_back(static_cast<std::uint8_t>(own - comdats.begin() + 4)); // (by the number of its name)
        else append_name(external, wanted[i]);
        external.push_back(0);
        append_record(object, own != comdats.end() ? 0xBC : 0x8C, external);
        data.insert(data.end(), 4, std::uint8_t{0});
        fixups.insert(fixups.end(), {0xCC, static_cast<std::uint8_t>(4 * i), 0x56,
                                     static_cast<std::uint8_t>(i + 1)}); // the far address of the external
    }
    data.push_back(0xC3);
    append_record(object, 0xA0, data);
    if (!wanted.empty()) append_record(object, 0x9C, fixups);
    for (std::size_t i = 0; i < comdats.size(); ++i) {
        std::size_t offset = 0;
        for (const std::size_t size : comdats[i].pieces) {
            Bytes comdat = {static_cast<std::uint8_t>((offset == 0 ? 0 : 1) | (comdats[i].is_static ? 4 : 0)), comdats[i].place, 0};
            append_word(comdat, offset);
            comdat.insert(comdat.end(), {0, static_cast<std::uint8_t>(i + 4)});
            comdat.insert(comdat.end(), size, comdats[i].fill);
            append_record(object, 0xC2, comdat);
            offset += size;
        }
        if (comdats[i].added != 0) append_record(object, 0xC8, {0, static_cast<std::uint8_t>(i + 4), 0, 0, comdats[i].added, 0});
    }
    append_record(object, 0x8A, {0});
    return object;
}

struct Linked {
    int exit_code = -1;
    Bytes image; // the program behind its header
    std::string map;
};

Linked link_dos(const stdfs::path& folder, const std::vector<Bytes>& objects, const std::string& option = {}) {
    std::vector<std::string> arguments = {
        "format", "dos", "option", "quiet,nodefaultlibs,map,packcode=1,packdata=1,start=start" + option, "name", "t.exe"};
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const std::string name = std::string(1, static_cast<char>('a' + i)) + ".obj";
        fs::write_file(folder / name, objects[i]);
        arguments.insert(arguments.end(), {"file", name});
    }
    Linked made;
    const x86link::Run run = x86link::link(arguments, folder, {});
    made.exit_code = run.exit_code;
    if (run.exit_code != 0) std::cout << run.out << run.err;
    std::error_code ec;
    if (stdfs::is_regular_file(folder / "t.exe", ec)) {
        const Bytes program = fs::read_file(folder / "t.exe");
        const std::size_t header =
            (static_cast<std::size_t>(program.at(8)) | static_cast<std::size_t>(program.at(9)) << 8) * 16;
        made.image.assign(program.begin() + static_cast<std::ptrdiff_t>(header), program.end());
        made.map = fs::read_text(folder / "t.map");
    }
    return made;
}

// The segment and the offset that the far pointer at `at` holds.
std::pair<std::size_t, std::size_t> pointer(const Bytes& image, std::size_t at) {
    const auto word = [&](std::size_t i) {
        return static_cast<std::size_t>(image.at(i)) | static_cast<std::size_t>(image.at(i + 1)) << 8;
    };
    return {word(at + 2), word(at)};
}

bool holds(const Bytes& image, std::pair<std::size_t, std::size_t> place, std::size_t size, std::uint8_t fill) {
    const std::size_t from = place.first * 16 + place.second;
    if (from + size > image.size()) return false;
    for (std::size_t i = 0; i < size; ++i)
        if (image[from + i] != fill) return false;
    return true;
}

CB_TEST("build.x86link.functions_without_a_segment_share_one_of_the_linkers", [] {
    if (!x86link::available()) return;
    const stdfs::path folder = fresh("shared");
    const Linked made = link_dos(
        folder,
        {object_of("ONE_TEXT", {"both", "one"}, true, {{"both", far_code, {3}, 0x11}, {"one", far_code, {5}, 0x22}}),
         object_of("TWO_TEXT", {"both", "two"}, false, {{"both", far_code, {3}, 0x11}, {"two", far_code, {7}, 0x33}})});
    CB_CHECK_EQ(made.exit_code, 0);
    const auto both = pointer(made.image, 0), one = pointer(made.image, 4);
    CB_CHECK(pointer(made.image, 16) == both); // (the second object's own is left out)
    const auto two = pointer(made.image, 20);
    CB_CHECK(holds(made.image, both, 3, 0x11));
    CB_CHECK(holds(made.image, one, 5, 0x22));
    CB_CHECK(holds(made.image, two, 7, 0x33));
    CB_CHECK(both.first == one.first && one.first == two.first && both.first != 0);
    CB_CHECK_EQ(both.second, std::size_t{0});
    CB_CHECK_EQ(one.second, std::size_t{4}); // (each at an even place)
    CB_CHECK_EQ(two.second, std::size_t{10});
    CB_CHECK(made.map.find("COMDAT_SEG1") != std::string::npos);
    CB_CHECK(made.map.find("COMDAT_SEG2") == std::string::npos);
});

// The third fits at first and no more when its next record comes: it moves to a segment of its own.
CB_TEST("build.x86link.functions_without_a_segment_get_another_one_after_64_kb", [] {
    if (!x86link::available()) return;
    const stdfs::path folder = fresh("64k");
    const Linked made = link_dos(
        folder, {object_of("ONE_TEXT", {"first", "second", "third", "fourth"}, true,
                           {{"first", far_code, {20000, 10000}, 0x11},
                            {"second", far_code, {30000}, 0x22},
                            {"third", far_code, {5000, 1000}, 0x33},
                            {"fourth", far_code, {8}, 0x44}}),
                 object_of("TWO_TEXT", {"first", "fifth"}, false,
                           {{"first", far_code, {20000, 10000}, 0x11}, {"fifth", far_code, {40000, 19490}, 0x55}})});
    CB_CHECK_EQ(made.exit_code, 0);
    const auto first = pointer(made.image, 0), second = pointer(made.image, 4), third = pointer(made.image, 8),
               fourth = pointer(made.image, 12);
    CB_CHECK(holds(made.image, first, 30000, 0x11));
    CB_CHECK(holds(made.image, second, 30000, 0x22));
    CB_CHECK(holds(made.image, third, 6000, 0x33));
    CB_CHECK(holds(made.image, fourth, 8, 0x44));
    // the pointers of the second object; its own `first` takes no room, so that `fifth` fits behind `fourth`
    CB_CHECK(pointer(made.image, 32) == first);
    CB_CHECK(holds(made.image, pointer(made.image, 36), 59490, 0x55));
    CB_CHECK(pointer(made.image, 36).first == third.first);
    CB_CHECK(first.first == second.first && third.first != first.first && fourth.first == third.first);
    CB_CHECK_EQ(second.second, std::size_t{30000});
    CB_CHECK_EQ(third.second, std::size_t{0});
});

CB_TEST("build.x86link.data_without_a_segment_is_far_data", [] {
    if (!x86link::available()) return;
    const stdfs::path folder = fresh("data");
    const Linked made = link_dos(folder, {object_of("ONE_TEXT", {"code", "data"}, true,
                                                    {{"code", far_code, {4}, 0x11}, {"data", far_data, {6}, 0x22}})});
    CB_CHECK_EQ(made.exit_code, 0);
    const auto code = pointer(made.image, 0), data = pointer(made.image, 4);
    CB_CHECK(holds(made.image, code, 4, 0x11));
    CB_CHECK(holds(made.image, data, 6, 0x22));
    CB_CHECK(code.first != data.first);
    CB_CHECK(made.map.find("FAR_DATA") != std::string::npos);
});

// (as Microsoft C writes `static` functions with /Gy)
CB_TEST("build.x86link.a_static_function_of_its_own_is_the_objects", [] {
    if (!x86link::available()) return;
    const stdfs::path folder = fresh("static");
    const Linked made = link_dos(
        folder, {object_of("ONE_TEXT", {"own"}, true, {{"own", far_code, {4}, 0x11, true}}),
                 object_of("TWO_TEXT", {"own", "own"}, false, {{"own", far_code, {6, 2}, 0x22, true}}),
                 object_of("SIX_TEXT", {"own"}, false, {{"own", far_code, {10}, 0x33}})});
    CB_CHECK_EQ(made.exit_code, 0);
    CB_CHECK(holds(made.image, pointer(made.image, 0), 4, 0x11));
    CB_CHECK(holds(made.image, pointer(made.image, 16), 8, 0x22));
    CB_CHECK(pointer(made.image, 20) == pointer(made.image, 16));
    CB_CHECK(holds(made.image, pointer(made.image, 32), 10, 0x33));
});

// LINK 5.60 looks at names alone: what an object names stays, whether or not what names it does.
CB_TEST("build.x86link.a_function_that_no_object_names_is_left_out", [] {
    if (!x86link::available()) return;
    const stdfs::path folder = fresh("named");
    const std::vector<Bytes> objects = {
        object_of("ONE_TEXT", {"used"}, true, {{"used", far_code, {4}, 0x11, false, 1}, {"alone", far_code, {4}, 0x22, false, 1}, {"alone", far_code, {4}, 0x33, true, 1}}),
        object_of("TWO_TEXT", {"own"}, false, {{"own", far_code, {4}, 0x44, true, 1}})};
    const auto has = [](const Linked& made, std::uint8_t fill) { return std::ranges::find(made.image, fill) != made.image.end(); };
    const Linked all = link_dos(folder, objects), named = link_dos(folder, objects, ",likelink,unusedcomdats");
    CB_CHECK_EQ(all.exit_code, 0);
    CB_CHECK_EQ(named.exit_code, 0);
    for (const std::uint8_t fill : Bytes{0x11, 0x12, 0x44, 0x45}) CB_CHECK(has(all, fill) && has(named, fill));
    for (const std::uint8_t fill : Bytes{0x22, 0x23, 0x33, 0x34}) CB_CHECK(has(all, fill) && !has(named, fill));
});

// Microsoft's compiler writes the two halves of a far address with a fixup each, both with the displacement of what is
// addressed: the segment is that of the target all the same.
CB_TEST("build.x86link.the_segment_of_a_part_of_an_object_is_the_objects", [] {
    if (!x86link::available()) return;
    Bytes object, header, names, start = {0, 1};
    append_name(header, "one");
    append_record(object, 0x80, header);
    for (const std::string_view name : {"", "ONE_TEXT", "CODE", "ONE_DATA", "FAR_DATA"}) append_name(names, name);
    append_record(object, 0x96, names);
    append_record(object, 0x98, {0x68, 5, 0, 2, 3, 1});
    append_record(object, 0x98, {0x68, 40, 0, 4, 5, 1});
    append_name(start, "start");
    start.insert(start.end(), {4, 0, 0});
    append_record(object, 0x90, start);
    append_record(object, 0xA0, {1, 0, 0, 0, 0, 0, 0, 0xC3});
    // the offset and the segment of the second segment + 34
    append_record(object, 0x9C, {0xC4, 0, 0x50, 2, 34, 0, 0xC8, 2, 0x50, 2, 34, 0});
    Bytes data(43, std::uint8_t{0x55});
    data[0] = 2, data[1] = data[2] = 0;
    append_record(object, 0xA0, data);
    append_record(object, 0x8A, {0});
    const Linked made = link_dos(fresh("part"), {object});
    CB_CHECK_EQ(made.exit_code, 0);
    CB_CHECK(pointer(made.image, 0) == (std::pair<std::size_t, std::size_t>{1, 34}));
});

// A file that ends too early is refused by a message, at whatever byte it ends and whatever it was to be.
struct Refused {
    int exit_code = -1;
    std::string said;
};
Refused link_piece(const stdfs::path& folder, const std::string& format, const Bytes& whole, std::size_t length,
                   bool is_library) {
    // (a library is only looked at when a name is missing)
    const std::vector<std::string_view> wanted(is_library ? 1 : 0, "name");
    const Bytes main = object_of("MAIN_TEXT", wanted, true, {});
    fs::write_file(folder / "main.obj", main);
    const std::string name = is_library ? "cut.lib" : "cut.obj";
    fs::write_file(folder / name, Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(length)));
    std::vector<std::string> arguments = {"format", format};
    if (format == "windows") arguments.push_back("nt");
    arguments.insert(arguments.end(), {"option", "quiet,start=start", "name", "t.exe", "file", "main.obj",
                                       is_library ? "library" : "file", name});
    const x86link::Run run = x86link::link(arguments, folder, {});
    return {run.exit_code, run.out + run.err};
}

// An archive with one index and one member, the index saying that it has `count` names.
Bytes archive_of(std::uint32_t count, std::string_view names) {
    Bytes out;
    const auto put = [&](std::string text, std::size_t size) {
        text.resize(size, ' ');
        out.insert(out.end(), text.begin(), text.end());
    };
    put("!<arch>\n", 8);
    put("/", 48);
    put(std::to_string(4 + names.size()), 10);
    put("`\n", 2);
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(count >> shift));
    out.insert(out.end(), names.begin(), names.end());
    return out;
}

CB_TEST("build.x86link.a_file_that_ends_too_early_is_refused", [] {
    if (!x86link::available()) return;
    const stdfs::path folder = fresh("cut");
    const Bytes whole = object_of("CUT_TEXT", {"one"}, false, {{"one", far_code, {5}, 0x22}});
    for (std::size_t length = 1; length < whole.size(); ++length)
        for (const bool is_library : {false, true}) {
            const Refused cut = link_piece(folder, "dos", whole, length, is_library);
            CB_CHECK(!cut.said.empty() || cut.exit_code == 0);
        }
    CB_CHECK(link_piece(folder, "dos", whole, 8, false).exit_code != 0);
    CB_CHECK_EQ(link_piece(folder, "dos", whole, whole.size(), false).exit_code, 0);
});

CB_TEST("build.x86link.an_archive_with_a_wrong_index_is_refused", [] {
    if (!x86link::available()) return;
    const stdfs::path folder = fresh("archive");
    for (const Bytes& archive : {archive_of(0x40000000, "abcd"), archive_of(1, {"\0\0\0\x08name", 8}), archive_of(2, {"\0\0\0\x08name", 9})}) {
        const Refused made = link_piece(folder, "windows", archive, archive.size(), true);
        CB_CHECK(made.exit_code != 0);
        CB_CHECK(made.said.find("cut.lib") != std::string::npos);
    }
    const Bytes whole = archive_of(1, {"\0\0\0\x08name", 9});
    for (std::size_t length = 1; length < whole.size(); ++length) link_piece(folder, "windows", whole, length, true);
});

} // namespace
} // namespace cb::build
