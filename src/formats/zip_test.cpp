// cb-unity: alone
// Tests of formats/zip.hpp's reading of the central directory without the archive: ZipArchive::read_central_directory.
#include "formats/zip.hpp"

#include <algorithm>
#include <cstring>

#include "core/fs.hpp"
#include "core/io.hpp"
#include "core/testing.hpp"

namespace cb::formats {
namespace {

Bytes sample_zip() {
    ZipWriter z;
    z.add("AppxManifest.xml", as_bytes("<Package/>"));
    z.add("bin/app.exe", Bytes(100, 0x5A));
    return z.finish();
}

bool has_name(const Bytes& directory, std::string_view name) { return as_text(directory).find(name) != std::string_view::npos; }

std::uint32_t u32_at(const Bytes& b, std::size_t at) { return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24; }

CB_TEST("formats.zip.central_directory_without_the_archive", [] {
    fs::ScopedTempDir dir("cb_zip_cd");
    Bytes zip = sample_zip();
    fs::write_file(dir.path() / "a.zip", zip);
    const auto cd = ZipArchive::read_central_directory(dir.path() / "a.zip", 1 << 20);
    CB_CHECK(cd.has_value());
    if (!cd) return;
    CB_CHECK(has_name(*cd, "AppxManifest.xml"));
    CB_CHECK(has_name(*cd, "bin/app.exe"));
    CB_CHECK(cd->size() == u32_at(zip, zip.size() - 22 + 12));   // exactly the directory the end record sizes
    // a comment after the end record is stepped over
    Bytes commented = zip;
    commented[commented.size() - 2] = 5;
    for (char c : std::string_view("hello")) commented.push_back(static_cast<std::uint8_t>(c));
    fs::write_file(dir.path() / "c.zip", commented);
    CB_CHECK(ZipArchive::read_central_directory(dir.path() / "c.zip", 1 << 20) == cd);
    // a directory larger than the limit, a file that is no zip, a file that is not there
    CB_CHECK(!ZipArchive::read_central_directory(dir.path() / "a.zip", 10));
    fs::write_file(dir.path() / "n.zip", Bytes(500, 7));
    CB_CHECK(!ZipArchive::read_central_directory(dir.path() / "n.zip", 1 << 20));
    CB_CHECK(!ZipArchive::read_central_directory(dir.path() / "missing.zip", 1 << 20));
});

CB_TEST("formats.zip.central_directory_follows_a_zip64_locator", [] {
    fs::ScopedTempDir dir("cb_zip_cd64");
    const Bytes zip = sample_zip();
    const std::size_t end = zip.size() - 22;
    const std::uint32_t size = u32_at(zip, end + 12), offset = u32_at(zip, end + 16);
    io::ByteWriter w;
    w.bytes(ByteView(zip).first(end));
    w.bytes(as_bytes("PK\x06\x06"));   // the zip64 end record: its size, versions, disks, counts, then the directory's size and place
    w.u64(44), w.u16(45), w.u16(45), w.u32(0), w.u32(0), w.u64(2), w.u64(2), w.u64(size), w.u64(offset);
    w.bytes(as_bytes("PK\x06\x07"));   // the locator: disk, the record's place, disks
    w.u32(0), w.u64(end), w.u32(1);
    w.bytes(as_bytes("PK\x05\x06"));   // the ordinary end record, with the markers
    w.u16(0), w.u16(0), w.u16(0xFFFF), w.u16(0xFFFF), w.u32(0xFFFFFFFF), w.u32(0xFFFFFFFF), w.u16(0);
    fs::write_file(dir.path() / "z.zip", w.take());
    const auto cd = ZipArchive::read_central_directory(dir.path() / "z.zip", 1 << 20);
    CB_CHECK(cd.has_value());
    if (!cd) return;
    CB_CHECK(has_name(*cd, "AppxManifest.xml"));
    CB_CHECK_EQ(cd->size(), std::uint64_t{size});
});

}  // namespace
}  // namespace cb::formats
