// Tests of files/files.hpp: files opened through the kernel beside this program. The volumes are compared with what the readers under the
// drivers give (formats/media.hpp); a driver CodeBreaker does not ship, registered here for a made-up format, answers for its own files
// and for no others.
#include "files/files.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "files/kernel.hpp"
#include "formats/media.hpp"
#include "formats/zip.hpp"

using namespace cb;
namespace inspect = cb::formats::inspect;

namespace {

// ---- a driver for "ACME" files: a program of one section with an entry point, an export, two imports and a resource; the bytes after
// the magic say whether it is a 16-bit one ("ACME16")
struct AcmeImage {
    std::size_t size;
    bool segmented;
};
AcmeImage& acme(CbDriverImage image) { return *reinterpret_cast<AcmeImage*>(image); }

template <std::size_t N>
void say(char (&target)[N], const char* text) { std::snprintf(target, N, "%s", text); }

CbStatus CB_CALL acme_probe(const std::uint8_t* bytes, std::size_t size, std::uint32_t* confidence) {
    *confidence = size >= 6 && std::memcmp(bytes, "ACME", 4) == 0 ? 100 : 0;
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_open(const std::uint8_t* bytes, std::size_t size, CbDriverImage* image) {
    *image = reinterpret_cast<CbDriverImage>(new AcmeImage{size, std::memcmp(bytes, "ACME16", 6) == 0});
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_query(CbDriverImage image, CbImageInfo* info) {
    info->sectionCount = 1;
    info->functionCount = 2;
    info->addressBits = acme(image).segmented ? 16 : 32;
    info->imageBase = acme(image).segmented ? 0 : 0x400000;
    info->entryPoint = acme(image).segmented ? 0x00010004 : 0x401004;
    say(info->format, "ACME");
    say(info->machine, "x86");
    say(info->moduleName, "ROCKET");
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_sections(CbDriverImage image, std::uint32_t index, CbSectionInfo* section) {
    if (index > 0) return CB_STATUS_NO_MORE_ENTRIES;
    section->flags = CB_SECTION_CODE | CB_SECTION_READABLE;
    section->address = acme(image).segmented ? 0x00010000 : 0x401000;
    section->memorySize = section->fileSize = acme(image).size;
    say(section->name, "all");
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_read(CbDriverImage, std::uint64_t, void*, std::size_t, std::size_t* read) {
    *read = 0;
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_functions(CbDriverImage image, std::uint32_t index, CbFunctionInfo* function) {
    if (index > 1) return CB_STATUS_NO_MORE_ENTRIES;
    function->flags = index == 0 ? CB_FUNCTION_ENTRY_POINT : CB_FUNCTION_EXPORTED;
    function->ordinal = index == 0 ? 0 : 7;
    function->address = (acme(image).segmented ? 0x00010004 : 0x401004) + index * 4;
    say(function->name, index == 0 ? "start" : "Launch");
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_imports(CbDriverImage, std::uint32_t index, CbImportInfo* import) {
    if (index > 1) return CB_STATUS_NO_MORE_ENTRIES;
    import->flags = index == 0 ? 0 : CB_IMPORT_BY_ORDINAL;
    import->ordinal = index == 0 ? 0 : 12;
    import->address = 0x402000 + index * 4;
    say(import->module, "FUEL");
    say(import->name, index == 0 ? "Burn" : "");
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_resources(CbDriverImage, std::uint32_t index, CbResourceInfo* resource) {
    if (index > 0) return CB_STATUS_NO_MORE_ENTRIES;
    resource->typeId = 3;
    resource->nameId = 42;
    resource->fileOffset = 6;
    resource->fileSize = 2;
    resource->type[0] = resource->name[0] = '\0';
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_close(CbDriverImage image) {
    delete &acme(image);
    return CB_STATUS_SUCCESS;
}
CbStatus CB_CALL acme_entry(CbDriverDispatch* dispatch) {
    dispatch->version = CB_DRIVER_VERSION;
    say(dispatch->name, "Formats.Acme.dll");
    dispatch->Probe = acme_probe;
    dispatch->OpenImage = acme_open;
    dispatch->QueryImage = acme_query;
    dispatch->ListSections = acme_sections;
    dispatch->ReadBytes = acme_read;
    dispatch->ListFunctions = acme_functions;
    dispatch->ListImports = acme_imports;
    dispatch->ListResources = acme_resources;
    dispatch->CloseImage = acme_close;
    return CB_STATUS_SUCCESS;
}

const files::Kernel& with_acme() {
    const files::Kernel* kernel = files::Kernel::get();
    if (kernel == nullptr) throw std::runtime_error("the kernel is not beside the test program");
    kernel->RegisterDriver(acme_entry);   // (again in a later test: refused, it is there)
    return *kernel;
}

std::filesystem::path media_data(const char* name) { return testing::data_path(std::string("formats/testdata/media/") + name); }

// The volumes of an image through the kernel are those formats/media.hpp reads: names, folders, dates and every byte.
void check_same_volumes(const std::filesystem::path& image) {
    const auto expected = formats::media::volumes(image);
    const std::vector<files::Volume> got = files::volumes(image);
    CB_CHECK(got.size() == expected.size());
    if (!(got.size() == expected.size())) return;
    for (std::size_t i = 0; i < got.size(); ++i) {
        CB_CHECK_EQ(got[i].kind(), std::string(formats::media::kind_name(expected[i]->kind())));
        CB_CHECK_EQ(got[i].where(), expected[i]->where());
        CB_CHECK_EQ(got[i].driver(), std::string("Formats.Media.dll"));
        const auto& files = expected[i]->files();
        CB_CHECK_EQ(got[i].label(), expected[i]->label());
        CB_CHECK(got[i].files().size() == files.size());
        if (!(got[i].files().size() == files.size())) return;
        for (std::size_t n = 0; n < files.size(); ++n) {
            const files::Entry& e = got[i].files()[n];
            CB_CHECK_EQ(e.path, files[n].path);
            CB_CHECK_EQ(e.is_dir, files[n].is_dir);
            CB_CHECK_EQ(e.when, files[n].when);
            if (e.is_dir) continue;
            CB_CHECK_EQ(e.size, files[n].size);
            CB_CHECK(got[i].read(e) == expected[i]->read(files[n]));
        }
    }
}

}  // namespace

CB_TEST("files.the_shipped_drivers_are_loaded", [] {
    const std::vector<std::string> names = files::drivers();
    for (const char* own : {"Formats.Archives.dll", "Formats.Consoles.dll", "Formats.Media.dll", "Formats.Windows.dll", "Formats.Xbox.dll"}) {
        CB_CHECK(std::ranges::find(names, own) != names.end());
        CB_CHECK(files::is_own_driver(own));
    }
});

CB_TEST("files.a_disc_and_floppies_are_what_their_reader_says", [] {
    for (const char* name : {"built.iso", "old.img", "alone.bin"}) check_same_volumes(media_data(name));
});

CB_TEST("files.an_archive_is_a_volume_and_its_files_are_written_out", [] {
    fs::ScopedTempDir dir;
    const auto bytes = [](std::string_view text) { return Bytes(text.begin(), text.end()); };
    formats::ZipWriter zip;
    zip.add("folder/read.txt", bytes("hello"));
    zip.add("data.bin", bytes("123"));
    fs::write_file(dir.path() / "a.zip", zip.finish());
    const std::vector<files::Volume> volumes = files::volumes(dir.path() / "a.zip");
    CB_CHECK(volumes.size() == 1);
    if (!(volumes.size() == 1)) return;
    CB_CHECK_EQ(volumes[0].kind(), std::string("zip"));
    CB_CHECK_EQ(volumes[0].driver(), std::string("Formats.Archives.dll"));
    const std::vector<std::string> only{"*.txt"};
    CB_CHECK_EQ(files::extract(dir.path() / "a.zip", dir.path() / "some", only), 1u);
    CB_CHECK_EQ(fs::read_text(dir.path() / "some" / "folder" / "read.txt"), std::string("hello"));
    CB_CHECK(!std::filesystem::exists(dir.path() / "some" / "data.bin"));
    CB_CHECK_EQ(files::extract(dir.path() / "a.zip", dir.path() / "every"), 2u);
});

CB_TEST("files.a_file_that_holds_no_files_is_refused", [] {
    fs::ScopedTempDir dir;
    fs::write_text(dir.path() / "note.txt", "only a note");
    CB_CHECK_THROWS_AS(FormatError, files::volumes(dir.path() / "note.txt"));
    CB_CHECK_THROWS_AS(NotFoundError, files::volumes(dir.path() / "gone.iso"));
});

CB_TEST("files.an_added_driver_describes_its_files", [] {
    with_acme();
    fs::ScopedTempDir dir;
    const std::filesystem::path file = dir.path() / "Moon.acme";
    fs::write_text(file, "ACME32..");
    const inspect::Description d = files::describe(file);
    CB_CHECK(d.ok);
    CB_CHECK_EQ(d.name, std::string("moon.acme"));
    CB_CHECK_EQ(d.size, 8u);
    CB_CHECK_EQ(d.format.value_or(""), std::string("ACME"));
    CB_CHECK_EQ(d.kind.value_or(""), std::string("Formats.Acme.dll"));
    CB_CHECK(d.summary.has_value());
    if (!(d.summary.has_value())) return;
    CB_CHECK_EQ(d.summary->machine, std::string("x86-32"));
    CB_CHECK_EQ(d.summary->module, std::string("ROCKET"));
    CB_CHECK_EQ(inspect::address_text(d.summary->entry), std::string("0x401004"));
    CB_CHECK(d.sections.size() == 1);
    if (!(d.sections.size() == 1)) return;
    CB_CHECK(d.sections[0].code && d.sections[0].size == 8);
    CB_CHECK(d.exports.symbols.size() == 1);
    if (!(d.exports.symbols.size() == 1)) return;
    CB_CHECK_EQ(d.exports.symbols[0].name.value_or(""), std::string("Launch"));
    CB_CHECK_EQ(d.exports.symbols[0].ordinal, 7u);
    CB_CHECK(d.imports.size() == 1 && d.imports[0].symbols.size() == 2);
    if (!(d.imports.size() == 1 && d.imports[0].symbols.size() == 2)) return;
    CB_CHECK_EQ(d.imports[0].symbols[0].slot.value_or(0), 0x2000u);
    CB_CHECK_EQ(d.imports[0].symbols[1].ordinal.value_or(0), 12u);
    CB_CHECK(d.resources.count() == 1);
    if (!(d.resources.count() == 1)) return;
    CB_CHECK_EQ(d.resources.types[0].type, std::string("ICON"));
    CB_CHECK_EQ(inspect::to_json(d)["summary"]["format"].get<std::string>(), std::string("ACME"));

    // from memory, a segmented one; two of a name are open at once
    const std::string text = "ACME16..";
    const inspect::Description m = files::describe(Bytes(text.begin(), text.end()), "Moon.acme");
    CB_CHECK(m.summary.has_value());
    if (!(m.summary.has_value())) return;
    CB_CHECK_EQ(m.summary->machine, std::string("x86-16"));
    CB_CHECK_EQ(inspect::address_text(m.summary->entry), std::string("1:0004"));
});

CB_TEST("files.a_file_of_our_own_drivers_keeps_our_readers_description", [] {
    with_acme();   // (with a driver added, Core is asked who reads it)
    const std::filesystem::path program = fs::executable_path().parent_path() / "Core.dll";
    if (!std::filesystem::exists(program)) return;
    CB_CHECK_EQ(json::dump(inspect::to_json(files::describe(program)), json::Style::Compact),
                json::dump(inspect::to_json(inspect::describe(program)), json::Style::Compact));
    CB_CHECK(!files::describe(fs::executable_path().parent_path() / "no such file.exe").ok);
});
