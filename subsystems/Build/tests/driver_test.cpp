// Tests of the driver build: finding the source and the original, the linker script, the structural check on real VxDs
// (the pairs' notes are recorded), the report line, the command, and
// -- when the Windows 95 DDK's include folder is named in CB_DRIVER_KIT -- a real
// assemble, link and check of a small driver source.
//
// Notes:
//   * compare(): `same` counts a patched place only when it lies inside the object. The patched
//     places are found once per image, not once per service.
//   * build(): an original that is not a driver (it cannot be read) gives a note and no checks.
//   * a run of a tool that does not finish in 300 s gives "timed out after 300 s"; a tool that cannot be
//     started is a failed run with the system's message.
#include "toolchain/vxd/driver.hpp"
#include "toolchain/x86asm/x86asm.hpp"
#include "build/tools.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>

#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"

namespace {

using namespace cb;
using namespace cb::build::driver;
namespace stdfs = std::filesystem;
namespace le = cb::formats::le;
namespace drv = cb::build::driver;

le::Module vxd(const std::string& name) {
    return le::Module::open(testing::data_path("formats/testdata/" + name));
}

bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

// The script of directives a link wrote: the tool fails on `@script`, but the script is there.
std::string link_script(const stdfs::path& dir, const LinkOptions& options, std::string_view device = "VKD") {
    // (a program that rejects any argument: `where @script` is an invalid pattern)
    Tools tools;
    tools.linker = fs::from_text(env::get("SystemRoot").value_or("C:/Windows")) / "System32" / "where.exe";
    const ToolResult r = link(tools, dir / "vkd.obj", device, dir / "out" / "vkd.vxd", options);
    CB_CHECK(!r.file.has_value()); // it made no image
    return fs::read_text(dir / "out" / "vkd.lnk");
}

std::string paths_in(std::string s, const stdfs::path& dir) {
    std::string d = fs::to_text(dir);
    std::replace(d.begin(), d.end(), '/', '\\');
    return text::replace_all(s, d, "<D>");
}

} // namespace

// ---- finding the source and the original -----------------------------------------------------------------------

CB_TEST("build.driver.source_of", [] {
    fs::ScopedTempDir dir("drv");
    fs::write_text(dir.path() / "vkd" / "vkd.asm", "x");
    fs::make_dirs(dir.path() / "empty");
    fs::write_text(dir.path() / "other" / "thing.asm", "x");
    CB_CHECK(source_of(dir.path() / "vkd") == dir.path() / "vkd" / "vkd.asm");
    CB_CHECK(source_of(dir.path() / "vkd" / "vkd.asm") == dir.path() / "vkd" / "vkd.asm");
    CB_CHECK(source_of(fs::from_text(fs::to_text(dir.path() / "vkd") + "/")) ==
             fs::from_text(fs::to_text(dir.path() / "vkd") + "/") / "vkd.asm");
    CB_CHECK(source_of(dir.path() / "nodir") == dir.path() / "nodir"); // not a folder: as given
    CB_CHECK_THROWS_AS(UsageError, (void)source_of(dir.path() / "empty"));
    CB_CHECK_THROWS_AS(UsageError, (void)source_of(dir.path() / "other")); // the file must be named after the folder
});

CB_TEST("build.driver.original_of", [] {
    CB_WINDOWS_ONLY("it compares against a Windows corpus path");
    const std::vector<stdfs::path> corpus{"C:\\w95\\SYSTEM\\vmm.vxd", "C:\\w95\\SYSTEM\\VKD.VXD",
                                          "C:\\w95\\other\\vkd.386", "C:\\w95\\vpicd.vxd"};
    CB_CHECK(original_of("vkd.asm", corpus) ==
             stdfs::path("C:\\w95\\SYSTEM\\VKD.VXD")); // the first of that name, case aside
    CB_CHECK(original_of("C:\\x\\VPICD.ASM", corpus) == stdfs::path("C:\\w95\\vpicd.vxd"));
    CB_CHECK(!original_of("nothing.asm", corpus).has_value());
    CB_CHECK(!original_of("vkd.asm", {}).has_value());
    CB_CHECK(!original_of("vk.asm", corpus).has_value()); // whole stems only
});

CB_TEST("build.driver.kit_folder", [] {
    fs::ScopedTempDir dir("drv");
    // a kit whose path has no spaces is used where it is
    fs::write_text(dir.path() / "kit" / "VMM.INC", "a");
    CB_CHECK(kit_folder(dir.path() / "kit", dir.path() / "copy") == dir.path() / "kit");
    CB_CHECK(kit_folder({}, dir.path() / "copy").empty()); // no kit
    // one with spaces is copied (its .INC files only) to a folder without
    fs::write_text(dir.path() / "kit with spaces" / "VMM.INC", "vmm");
    fs::write_text(dir.path() / "kit with spaces" / "vmm.inc.bak", "no");
    fs::write_text(dir.path() / "kit with spaces" / "Other.inc", "other");
    fs::write_text(dir.path() / "kit with spaces" / "notes.txt", "text");
    const stdfs::path copy = dir.path() / "copy";
    const bool plain = fs::to_text(copy).find(' ') == std::string::npos;
    if (plain) { // (the temp folder's own path may have a space on a machine with a spaced user name)
        CB_CHECK(kit_folder(dir.path() / "kit with spaces", copy) == copy);
        CB_CHECK_EQ(fs::read_text(copy / "VMM.INC"), "vmm");
        CB_CHECK_EQ(fs::read_text(copy / "Other.inc"), "other");
        CB_CHECK(!stdfs::exists(copy / "notes.txt"));
        CB_CHECK(!stdfs::exists(copy / "vmm.inc.bak"));
        // made once: a second call leaves what is there
        fs::write_text(copy / "VMM.INC", "changed");
        CB_CHECK(kit_folder(dir.path() / "kit with spaces", copy) == copy);
        CB_CHECK_EQ(fs::read_text(copy / "VMM.INC"), "changed");
    }
    // nowhere without a space to copy to
    CB_CHECK(kit_folder(dir.path() / "kit with spaces", dir.path() / "copy with space").empty());
});

CB_TEST("build.driver.the_tools_are_our_own", [] {
    fs::ScopedTempDir dir("drv");
    const Tools tools = find_tools({}, dir.path() / "state");
    CB_CHECK_EQ(fs::to_text(tools.assembler), "cb_asm.exe");
    CB_CHECK_EQ(fs::to_text(tools.linker), "cb_link.exe");
    CB_CHECK(tools.kit.empty());
});

CB_TEST("build.driver.assemble_and_link_say_what_is_missing", [] {
    fs::ScopedTempDir dir("drv");
    Tools none;
    CB_CHECK_EQ(assemble(none, "x.asm", dir.path()).log, "no assembler");
    Tools no_kit;
    no_kit.assembler = "cb_asm.exe";
    const ToolResult r = assemble(no_kit, "x.asm", dir.path());
    CB_CHECK(!r.file.has_value());
    CB_CHECK_EQ(r.log, "the driver kit's include files were not found");
    CB_CHECK_EQ(link(none, "x.obj", "VKD", dir.path() / "x.vxd").log, "no linker");
});

CB_TEST("build.driver.a_tool_that_cannot_start_is_a_failed_run", [] {
    fs::ScopedTempDir dir("drv");
    Tools tools;
    tools.assembler = dir.path() / "no_such_assembler.exe";
    tools.kit = dir.path();
    const ToolResult r = assemble(tools, dir.path() / "x.asm", dir.path());
    CB_CHECK(!r.file.has_value());
    CB_CHECK(!r.log.empty());
});

CB_TEST("build.driver.link_script_default", [] {
    fs::ScopedTempDir dir("drv");
    const std::string script = paths_in(link_script(dir.path(), {}), dir.path());
    CB_CHECK_EQ(script, "format windows vxd\r\noption quiet\r\noption map=<D>\\out\\vkd.map\r\nname "
                        "<D>\\out\\vkd.vxd\r\nexport VKD_DDB\r\n"
                        "file <D>\\vkd.obj\r\nsegment class 'LCODE' preload\r\nsegment class 'MCODE' preload iopl\r\n"
                        "segment class 'ICODE' discardable\r\nsegment class 'PCODE' loadoncall\r\nsegment class "
                        "'PDATA' loadoncall shared\r\n"
                        "segment class 'SCODE' resident\r\nsegment class 'DBOCODE' preload conforming\r\n"
                        "segment class '16ICODE' preload discardable\r\n");
});

CB_TEST("build.driver.link_script_dynamic_unnamed_and_own_classes", [] {
    fs::ScopedTempDir dir("drv");
    LinkOptions options;
    options.dynamic = true;
    options.named = false;
    options.classes = {{"LCODE", "preload"}, {"PDATA", "resident"}};
    const std::string script = paths_in(link_script(dir.path(), options), dir.path());
    CB_CHECK_EQ(
        script,
        "format windows vxd virtdevice\r\noption quiet\r\noption map=<D>\\out\\vkd.map\r\nname <D>\\out\\vkd.vxd\r\n"
        "export VKD_DDB.1\r\nfile <D>\\vkd.obj\r\nsegment class 'LCODE' preload\r\nsegment class 'PDATA' resident\r\n");
});

CB_TEST("build.driver.link_script_from_a_definition_file", [] {
    fs::ScopedTempDir dir("drv");
    LinkOptions options;
    options.definitions = "LIBRARY VKD\r\nDESCRIPTION 'VKD Virtual Device\t(Version 4.0)'\r\nEXPORTS\r\n    VKD_DDB  "
                          "@1\r\n    VKD_Other @7 RESIDENT\r\n"
                          "  ;comment @3\r\nnot_an_export @9\r\n";
    const std::string script = paths_in(link_script(dir.path(), options), dir.path());
    CB_CHECK_EQ(script.substr(0, script.find("segment")),
                "format windows vxd\r\noption quiet\r\noption description 'VKD Virtual Device\t(Version 4.0)'\r\n"
                "option map=<D>\\out\\vkd.map\r\nname <D>\\out\\vkd.vxd\r\nexport VKD_DDB.1\r\nexport "
                "VKD_Other.7\r\nfile <D>\\vkd.obj\r\n");
    // a doubled quote stays doubled (the linker reads it as one); no EXPORTS: the device's descriptor
    LinkOptions quotes;
    quotes.definitions = "DESCRIPTION 'It''s a driver'\n";
    CB_CHECK(link_script(dir.path(), quotes).find("option description 'It''s a driver'\r\n") != std::string::npos);
    CB_CHECK(link_script(dir.path(), quotes).find("export VKD_DDB\r\n") != std::string::npos);
});

// ---- the structural check -----------------------------------------------------------------------------------------

CB_TEST("build.driver.structure_of_real_drivers", [] {
    const Structure splitter = structure(vxd("splitter.vxd"));
    CB_CHECK_EQ(splitter.objects.size(), 1u);
    CB_CHECK(splitter.objects[0] == (Structure::Object{1540, 8261}));
    CB_CHECK(splitter.descriptor.has_value());
    CB_CHECK_EQ(splitter.descriptor->name, "Splitter");
    CB_CHECK_EQ(splitter.descriptor->service_count, 5u);
    CB_CHECK_EQ(splitter.services.size(), 5u);
    CB_CHECK(splitter.services[0] == std::optional<le::Place>(le::Place{1, 315})); // the table of the recorded harness
    CB_CHECK(splitter.services[4] == std::optional<le::Place>(le::Place{1, 671}));
    CB_CHECK_EQ(splitter.exports.size(), 1u);
    CB_CHECK(splitter.exports[0].name == std::optional<std::string>("Splitter_DDB") &&
             splitter.exports[0].ordinal == 1);
    CB_CHECK(splitter.export_is_descriptor);
    CB_CHECK_EQ(splitter.module_flags, 0x38000u);
    CB_CHECK_EQ(splitter.references, 30u);

    const Structure bios = structure(vxd("bios.vxd"));
    CB_CHECK_EQ(bios.objects.size(), 4u);
    CB_CHECK_EQ(bios.module_flags, 0x28000u);
    CB_CHECK_EQ(bios.services.size(), 4u);
    CB_CHECK_EQ(bios.references, 270u);
});

CB_TEST("build.driver.an_image_agrees_with_itself", [] {
    for (const char* name : {"splitter.vxd", "srammtd.vxd", "bios.vxd"}) {
        const le::Module m = vxd(name);
        const Comparison c = compare(m, m);
        CB_CHECK(c.checks.all());
        CB_CHECK(c.notes.empty());
        CB_CHECK(c.same.has_value() && *c.same == 1.0);
    }
});

CB_TEST("build.driver.compare_names_each_difference", [] {
    const le::Module splitter = vxd("splitter.vxd"), srammtd = vxd("srammtd.vxd"), bios = vxd("bios.vxd");
    // the recorded notes of compare() for the same pairs
    const Comparison a = compare(splitter, srammtd);
    CB_CHECK(!a.checks.objects && !a.checks.descriptor && !a.checks.services && !a.checks.exports && a.checks.module);
    CB_CHECK_EQ(a.notes.size(), 5u);
    CB_CHECK_EQ(a.notes[0],
                "objects: 1 of 1 differ; object 1 is 0x604 bytes flags 0x2045, original 0x670 flags 0x2045");
    CB_CHECK_EQ(a.notes[1], "descriptor: name is 'Splitter', original 'SRAMMTD'");
    CB_CHECK_EQ(a.notes[2], "services: 5 services, the original has 0");
    CB_CHECK_EQ(a.notes[3], "exports: [('Splitter_DDB', 1)], original [('SRAMMTD_DDB', 1)]");
    CB_CHECK_EQ(a.notes[4], "places the loader patches: 30, original 47");
    CB_CHECK(!a.same.has_value()); // the objects' sizes differ: none pair up

    const Comparison b = compare(splitter, bios);
    CB_CHECK(!b.checks.module);
    CB_CHECK_EQ(b.notes[0], "objects: 1 objects, the original has 4");
    CB_CHECK_EQ(b.notes[3], "exports: [('Splitter_DDB', 1)], original [('BIOS_DDB', 1)]");
    CB_CHECK_EQ(b.notes[4], "module: module flags 0x38000, original 0x28000");
    CB_CHECK_EQ(b.notes[5], "places the loader patches: 30, original 270");
    const Comparison c = compare(bios, splitter);
    CB_CHECK_EQ(c.notes[2], "services: 4 services, the original has 5");
});

CB_TEST("build.driver.compare_counts_equal_bytes_outside_patched_places", [] {
    // the same driver with two code bytes changed: the share falls by just those, of the bytes outside the places the
    // loader patches (each a 32-bit address)
    const Bytes original = fs::read_file(testing::data_path("formats/testdata/splitter.vxd"));
    const le::Module a = le::Module::from_buffer(original);
    const std::uint64_t at = *a.file_offset(1, 100);
    Bytes changed = original;
    changed[at] ^= 0xFF;
    changed[at + 1] ^= 0xFF;
    const le::Module b = le::Module::from_buffer(changed);

    std::set<std::int64_t> patched;
    for (const le::Reference& r : a.references()) {
        for (std::int64_t i = 0; i < 4; ++i)
            patched.insert(r.at.offset + i);
    }
    CB_CHECK(!patched.contains(100) && !patched.contains(101)); // the changed bytes are code, not an address
    const double total = static_cast<double>(a.object_data(a.objects()[0]).size());
    const double outside = total - static_cast<double>(patched.size());

    const Comparison c = compare(b, a);
    CB_CHECK(c.checks.all()); // the structure is the same
    CB_CHECK(c.same.has_value());
    CB_CHECK(std::abs(*c.same - (outside - 2.0) / outside) < 1e-12);
});

// An address the loader writes elsewhere, or not at all, is told: the bytes compared leave those places out, so they are all right.
CB_TEST("build.driver.compare_tells_an_address_the_loader_writes_otherwise", [] {
    const Bytes original = fs::read_file(testing::data_path("formats/testdata/splitter.vxd"));
    const le::Module a = le::Module::from_buffer(original);
    const auto low = [](std::int64_t n) { return static_cast<std::uint8_t>(n & 0xFF); };
    std::size_t tried = 0;
    for (const le::Reference& r : a.references()) {
        const Bytes tail{low(r.at.offset), low((r.at.offset & 0xFFF) >> 8), low(r.target_object), low(r.target_offset), low(r.target_offset >> 8)};
        std::vector<std::size_t> found;
        for (std::size_t i = 0; i + 2 + tail.size() <= original.size(); ++i)
            if (original[i] == r.source && std::equal(tail.begin(), tail.end(), original.begin() + static_cast<std::ptrdiff_t>(i) + 2))
                found.push_back(i);
        if (found.size() != 1)
            continue;
        Bytes changed = original;
        changed[found.front() + 5] ^= 4; // another place is meant
        const Comparison c = compare(le::Module::from_buffer(changed), a);
        CB_CHECK(!c.checks.objects);
        CB_CHECK(!c.checks.all());
        const std::string told = std::format("places: the loader patches 1 otherwise than in the original, first {}:{:#x}", r.at.object, r.at.offset);
        CB_CHECK_EQ(std::ranges::count(c.notes, told), 1); // (a service table that is said to lie elsewhere is told a second time, as that)
        if (++tried == 3)
            break;
    }
    CB_CHECK_EQ(tried, 3u);
});

// ---- the whole build and its report
// ---------------------------------------------------------------------------------------

CB_TEST("build.driver.build_without_a_device_declaration", [] {
    fs::ScopedTempDir dir("drv");
    fs::write_text(dir.path() / "src" / "nodecl" / "nodecl.asm", ".386p\r\nend\r\n");
    BuildRequest request{.source = dir.path() / "src" / "nodecl", .work = dir.path() / "work"};
    const BuildResult r = drv::build(Tools{}, request);
    CB_CHECK_EQ(r.name, "nodecl");
    CB_CHECK(r.source == dir.path() / "src" / "nodecl" / "nodecl.asm");
    CB_CHECK(!r.assembled && !r.linked && !r.path);
    CB_CHECK_EQ(r.log, "the source declares no device (no Declare_Virtual_Device)");
    CB_CHECK(stdfs::is_directory(dir.path() / "work")); // the work folder is made
    CB_CHECK_EQ(report(r), "nodecl       does not assemble: the source declares no device (no Declare_Virtual_Device)");
});

CB_TEST("build.driver.build_finds_the_declaration_in_any_case", [] {
    fs::ScopedTempDir dir("drv");
    fs::write_text(dir.path() / "a.asm", "; header\r\n    declare_virtual_device  MINI, 1, 0\r\n");
    // with no assembler the build stops at the assembler -- after the declaration was found
    const BuildResult r = drv::build(Tools{}, {.source = dir.path() / "a.asm", .work = dir.path() / "w"});
    CB_CHECK_EQ(r.log, "no assembler");
    CB_CHECK_THROWS_AS(UsageError, (void)drv::build(Tools{}, {.source = dir.path(),
                                                              .work = dir.path() / "w"})); // a folder without a.asm
});

CB_TEST("build.driver.report_lines", [] {
    BuildResult r;
    r.name = "vkd";
    CB_CHECK_EQ(report(r), "vkd          does not assemble: ?");
    r.log = "first line of text\r\nsecond";
    CB_CHECK_EQ(report(r), "vkd          does not assemble: first line of text");
    r.assembled = true;
    CB_CHECK_EQ(report(r), "vkd          assembles, does not link: second");
    r.linked = true;
    CB_CHECK_EQ(report(r), "vkd          built (no original to check against)");
    r.notes = {"the rebuilt file could not be read: x"};
    CB_CHECK_EQ(report(r), "vkd          built (the rebuilt file could not be read: x)");
    r.checks = Checks{};
    r.checks->descriptor = false;
    r.same = 0.9876;
    CB_CHECK_EQ(report(r), "vkd          built  objects same descriptor DIFFERS services same exports same module same "
                           " 98.8% of paired bytes equal");
    r.same.reset();
    CB_CHECK_EQ(report(r),
                "vkd          built  objects same descriptor DIFFERS services same exports same module same");
    BuildResult wide;
    wide.name = "a_long_driver_name";
    wide.log = std::string(300, 'x');
    CB_CHECK_EQ(report(wide),
                "a_long_driver_name does not assemble: " + std::string(120, 'x')); // 120 columns of the message
});

CB_TEST("build.driver.command_declares_the_arguments", [] {
    Environment env;
    const cli::Command c = command(env);
    CB_CHECK_EQ(c.name, "driver-build");
    CB_CHECK_EQ(c.params.size(), 3u);
    const cli::Cli app("codebreaker", {c});
    CB_CHECK_THROWS_AS(UsageError, (void)app.parse({"driver-build"})); // a source is required
    const auto parsed = app.parse({"driver-build", "a", "b", "--original", "vkd.vxd", "--out", "d"});
    CB_CHECK_EQ(parsed.args.values("source").size(), 2u);
    CB_CHECK_EQ(parsed.args.value("original").value_or(""), "vkd.vxd");
    CB_CHECK_EQ(parsed.args.value("out").value_or(""), "d");
});

CB_TEST("build.driver.command_prints_a_line_per_source", [] {
    fs::ScopedTempDir dir("drv");
    fs::write_text(dir.path() / "good" / "good.asm",
                   "Declare_Virtual_Device GOOD, 1, 0\r\n"); // no tools: stops at the assembler
    fs::make_dirs(dir.path() / "bare");
    Environment env;
    env.state = dir.path() / "state";
    const cli::Command c = command(env);
    const cli::Cli app("codebreaker", {c});
    testing::CapturedStd captured;
    const int code = app.run({"driver-build", fs::to_text(dir.path() / "good"), fs::to_text(dir.path() / "bare")});
    const std::string out = captured.out();
    CB_CHECK_EQ(code, 1);
    CB_CHECK(out.find("good         does not assemble: no assembler\n") != std::string::npos);
    CB_CHECK(out.find("no bare.asm in it\n") != std::string::npos); // the folder without its source
    CB_CHECK(stdfs::is_directory(dir.path() / "state" / "driver_build" /
                                 "good")); // builds go in <state>/driver_build/<name>
});

// A source with the traits of those the decompiler writes: a name in another case than the include file's, the control
// procedure within another one, and labels used from other procedures. The include file is the test's own.
CB_TEST("build.driver.a_source_with_nested_procedures_assembles_without_the_kit", [] {
    fs::ScopedTempDir dir("drv");
    Tools tools = find_tools({}, dir.path() / "state");
    tools.kit = dir.path() / "kit";
    fs::write_text(tools.kit / "VMM.INC", "MINI_DEVICE_ID equ 7\r\n"
                                          "Device_Number macro who\r\n    dd who&_Device_ID\r\nendm\r\n"
                                          "BeginProc macro name\r\nname proc near\r\nendm\r\n"
                                          "EndProc macro name\r\nname endp\r\nendm\r\n");
    fs::write_text(dir.path() / "mini.asm", ".386p\r\ninclude vmm.inc\r\n"
                                            "_LTEXT segment dword public use32 'LCODE'\r\n"
                                            "Device_Number Mini\r\n"
                                            "BeginProc sub_1_0004\r\n    jz loc_1_000A\r\n"
                                            "BeginProc Mini_Control\r\n    clc\r\n    ret\r\nEndProc Mini_Control\r\n"
                                            "EndProc sub_1_0004\r\n"
                                            "BeginProc Mini_Service\r\n    nop\r\nloc_1_000A:\r\n    ret\r\nEndProc Mini_Service\r\n"
                                            "_LTEXT ends\r\nend\r\n");
    const ToolResult r = assemble(tools, dir.path() / "mini.asm", dir.path());
    CB_CHECK_EQ(r.log, "");
    CB_CHECK(r.file.has_value());
});

// ---- the real tools ------------------------------------------------------------------------------------------------

// With CB_DRIVER_KIT (the Windows 95 DDK's include folder) set, a small driver
// is assembled and linked, and the result checked against itself.
CB_TEST("build.driver.a_driver_is_built_with_the_kit", [] {
    const std::optional<std::string> kit = cb::testing::opt_in("CB_DRIVER_KIT", "the Windows 95 DDK include folder");
    fs::ScopedTempDir dir("drv");
    const Tools tools = find_tools(fs::from_text(*kit), dir.path() / "state");
    CB_CHECK(!tools.assembler.empty() && !tools.linker.empty() && !tools.kit.empty());
    fs::write_file(dir.path() / "mini" / "mini.asm", fs::read_file(testing::data_path("build/testdata/mini.asm")));
    const BuildResult r = drv::build(tools, {.source = dir.path() / "mini", .work = dir.path() / "out"});
    CB_CHECK(r.assembled);
    CB_CHECK(r.linked);
    CB_CHECK(r.path.has_value() && stdfs::is_regular_file(*r.path));
    CB_CHECK(!r.checks.has_value()); // no original: nothing to check against
    CB_CHECK(stdfs::is_regular_file(dir.path() / "out" / "mini.obj"));
    // the image it made reads back as a driver of the name the source declared, exporting its descriptor
    const le::Module built = le::Module::open(*r.path);
    const Structure s = structure(built);
    CB_CHECK(s.descriptor.has_value() && s.descriptor->name == "MINI");
    CB_CHECK(s.export_is_descriptor);
    CB_CHECK_EQ(s.exports.at(0).name.value_or(""), "MINI_DDB");
    // checked against itself it agrees
    BuildRequest again{.source = dir.path() / "mini", .work = dir.path() / "out2", .original = *r.path};
    const BuildResult r2 = drv::build(tools, again);
    CB_CHECK(r2.checks.has_value() && r2.checks->all());
    CB_CHECK(r2.same.has_value() && *r2.same > 0.99);
    // a source that does not assemble reports the assembler's message
    fs::write_text(dir.path() / "bad" / "bad.asm",
                   "Declare_Virtual_Device BAD, 1, 0\r\n  this is not an instruction\r\n");
    const BuildResult bad = drv::build(tools, {.source = dir.path() / "bad", .work = dir.path() / "out3"});
    CB_CHECK(!bad.assembled);
    CB_CHECK(!bad.log.empty());
});

// A driver written by hand, made with CodeBreaker's own assembler and linker (no OpenWatcom).
namespace {

Bytes masm_object(const std::string& source) {
    build::x86asm::Request request;
    request.cwd = "/m";
    request.args = {"--masm", "-f", "obj", "-o", "m.obj", "/m/m.asm"};
    request.files["/m/m.asm"] = Bytes(source.begin(), source.end());
    const auto made = build::x86asm::assemble(request);
    CB_CHECK_EQ(made.messages, std::string());
    return made.files.at("m.obj");
}

// The data of an object's first record of a kind (without its checksum).
std::string record(const Bytes& object, std::uint8_t kind) {
    for (std::size_t i = 0; i + 3 <= object.size();) {
        const std::size_t size = object[i + 1] | object[i + 2] << 8;
        if (object[i] == kind) return std::string(object.begin() + static_cast<std::ptrdiff_t>(i + 3), object.begin() + static_cast<std::ptrdiff_t>(i + 2 + size));
        i += 3 + size;
    }
    return "(none)";
}

std::string device(const std::string& group) {
    return ".386p\n"
           "_LTEXT segment dword public use32 'LCODE'\n_LTEXT ends\n"
           "_LDATA segment dword public use32 'LCODE'\n_LDATA ends\n" + group +
           "_LDATA segment\npublic TINY_DDB\nTINY_DDB dd 20 dup (0)\n_LDATA ends\n"
           "_LTEXT segment\ncontrol proc near\nmov eax, offset TINY_DDB\nret\ncontrol endp\n_LTEXT ends\nend\n";
}

}  // namespace

CB_TEST("build.driver.masm_segments_and_groups_reach_the_object", [] {
    const Bytes object = masm_object(device("_GROUP group _LTEXT, _LDATA\n"));
    // the names, each segment's class, and no segment the source does not have
    CB_CHECK_EQ(record(object, 0x96), std::string("\0\6_LTEXT\5LCODE\6_LDATA\5LCODE\6_GROUP", 34));
    CB_CHECK_EQ(static_cast<int>(static_cast<std::uint8_t>(record(object, 0x98)[0])), 0xA9);   // dword, public, 32-bit
    CB_CHECK_EQ(record(object, 0x9A), std::string("\6\xFF\1\xFF\2", 5));   // both segments are in the group
});

CB_TEST("build.driver.a_far_procedure_returns_far_and_end_names_the_start", [] {
    const Bytes object = masm_object(".286\n_TEXT segment word public use16 'CODE'\n"
                                     "near_one proc near\nret\nnear_one endp\n"
                                     "far_one proc far\nret\nfar_one endp\n"
                                     "after proc\nret 2\nafter endp\n"
                                     "_TEXT ends\nend far_one\n");
    CB_CHECK_EQ(record(object, 0xA0), std::string("\1\0\0\xC3\xCB\xC2\2\0", 8));
    CB_CHECK_EQ(record(object, 0x8A), std::string("\xC1\0\1\1\1\0", 6));   // a main module that starts at _TEXT:1
});

CB_TEST("build.driver.masm_text_as_a_number_has_its_first_character_highest", [] {
    const Bytes object = masm_object(".386p\n_T segment dword public use32 'CODE'\n"
                                     "db 'Prev'\ndd 'Prev'\ndw 'AB'\ndd 'AB'\nmov eax, 'Prev'\n_T ends\nend\n");
    CB_CHECK_EQ(record(object, 0xA0), std::string("\1\0\0PrevverPBABA\0\0\xB8verP", 22));
});

CB_TEST("build.driver.a_group_without_the_code_segment_links", [] {
    if (!build::tools::available()) return;
    for (const char* group : {"_GROUP group _LTEXT, _LDATA\n", "_GROUP group _LDATA\n", "_GROUP group _LTEXT\n", ""}) {
        fs::ScopedTempDir dir("drv");
        fs::write_file(dir.path() / "tiny.obj", masm_object(device(group)));
        const auto ran = build::tools::link({"option", "quiet", "format", "windows", "vxd", "dynamic", "name", "tiny.vxd", "file", "tiny.obj", "option",
                                             "nodefaultlibs,modname=TINY", "export", "TINY_DDB.1", "segment", "CLASS", "LCODE", "PRELOAD", "NONDISCARDABLE"},
                                            dir.path());
        CB_CHECK_EQ(ran.exit_code, 0);
        CB_CHECK_EQ(ran.out + ran.err, std::string());
        CB_CHECK(le::Module::open(dir.path() / "tiny.vxd").objects().size() >= 1);
    }
});
