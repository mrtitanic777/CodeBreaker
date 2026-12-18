#include "formats/xbox/crypto/xdk_extract.hpp"

#include <algorithm>
#include <format>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/io.hpp"
#include "core/log.hpp"
#include "formats/pe.hpp"

namespace cb::formats::xbox::crypto::xdk_extract {

namespace {

constexpr std::array<std::uint8_t, 4> kCabMagic = {'M', 'S', 'C', 'F'};

}  // namespace

std::uint64_t end_of_image(ByteView exe) {
    const auto probed = pe::probe(exe);
    if (!probed) throw FormatError("xdk exe", 0, exe.size() >= 2 && exe[0] == 'M' && exe[1] == 'Z' ? "invalid or corrupt executable" : "invalid DOS header");
    if (probed->machine != pe::kMachineI386) throw FormatError("xdk exe", probed->pe_offset + 4ull, "the input file isn't an i386 executable");
    if (probed->section_table_end() > exe.size()) throw TruncatedError("xdk exe section", probed->section_table_at(), probed->section_table_end() - probed->section_table_at(), exe.size() > probed->section_table_at() ? exe.size() - probed->section_table_at() : 0);
    return pe::raw_extent(exe, *probed);
}

std::vector<Cabinet> find_cabinets(ByteView exe) {
    std::vector<Cabinet> cabinets;
    std::uint64_t at = end_of_image(exe);
    for (;;) {
        const auto head = io::try_range(exe, at, 12);
        if (!head || !std::equal(kCabMagic.begin(), kCabMagic.end(), head->begin())) break;
        io::ByteReader r(*head, "cabinet");
        r.skip(8);
        const std::uint32_t size = r.u32();
        if (size == 0) break;
        cabinets.push_back({at, size});
        at += size;
    }
    return cabinets;
}

std::vector<std::filesystem::path> extract(const std::filesystem::path& exe, const std::filesystem::path& out_dir, const std::string& prefix) {
    const fs::MappedFile file(exe);
    const ByteView data = file.view();
    fs::make_dirs(out_dir);
    cb::out("Start of data: 0x{:04X}\n", end_of_image(data));
    std::vector<std::filesystem::path> written;
    for (const Cabinet& cabinet : find_cabinets(data)) {
        const std::string name = std::format("{}_{}.cab", prefix, written.size());
        cb::out("Extracting \"{}\"...\n", name);
        // a cabinet that claims more than the file holds is written as far as the file goes
        const std::uint64_t end = std::min<std::uint64_t>(data.size(), cabinet.offset + cabinet.size);
        fs::write_file(out_dir / name, data.subspan(cabinet.offset, end - cabinet.offset));
        written.push_back(out_dir / name);
    }
    return written;
}

cli::Command command() {
    return cli::Command{"xdk_extract",
                        "extract the cabinets of an XDK installer (XDKRecovery.../XDKSetup...exe)",
                        {cli::Positional{"input", "the installer executable"}, cli::Positional{"output", "the folder to write the cabinets to"},
                         cli::Option{"--prefix", "-p", "the prefix of the cabinet file names (default data)", cli::Arg::Value, "PREFIX", "data"}},
                        [](const cli::Args& args) {
                            extract(fs::from_text(args.required("input")), fs::from_text(args.required("output")), args.required("prefix"));
                            return 0;
                        },
                        {},
                        "",
                        ""};
}

}  // namespace cb::formats::xbox::crypto::xdk_extract
