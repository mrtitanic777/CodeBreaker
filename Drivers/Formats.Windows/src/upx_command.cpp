#include "formats/upx_command.hpp"

#include <algorithm>
#include <filesystem>
#include <format>
#include <optional>
#include <vector>

#include "core/bytes.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "formats/upx.hpp"

namespace cb::formats::upx {

int run_command(std::span<const std::string> argv) {
    std::vector<std::string> args(argv.begin(), argv.end());
    const bool list = !args.empty() && args[0] == "list";
    if (!args.empty() && (args[0] == "list" || args[0] == "extract")) args.erase(args.begin());
    constexpr const char* usage = "usage: unpack list FILE | unpack [extract] FILE [OUT]";
    if (args.size() == 1 && (args[0] == "--help" || args[0] == "-h")) {   // (said on stdout, and a success, as every command's --help is)
        out("{}\n", usage);
        return kExitOk;
    }
    if (args.empty() || args.size() > 2) throw UsageError(usage);
    const std::filesystem::path input = fs::from_text(args[0]);
    const Bytes file = fs::read_file(input);
    if (list) {
        const std::optional<upx::PackHeader> h = upx::find_pack_header(file);
        if (!h) throw FormatError("upx", 0, fs::to_text(input.filename()) + " is not packed by UPX: no pack header");
        out("{}: packed by UPX (header version {}, format {}), method {}, level {}, filter {:#04x} (cto {:#04x})\n", fs::to_text(input.filename()),
            h->version, h->format, h->method, h->level, h->filter, h->filter_cto);
        out("  {} bytes packed, {} unpacked; the original file was {} bytes\n", h->c_len, h->u_len, h->u_file_size);
        return kExitOk;
    }
    if (!upx::find_pack_header(file))   // (a program its packer did not pack: nothing in it to take out)
        throw FormatError("upx", 0, fs::to_text(input.filename()) + " is not packed (no UPX pack header): there is nothing to unpack; `inspect` describes it");
    const upx::Unpacked u = upx::unpack(file);
    const std::filesystem::path folder = args.size() == 2 ? fs::from_text(args[1]) : std::filesystem::path(input).concat(".d");
    std::filesystem::create_directories(folder);
    const std::filesystem::path written = folder / input.filename();
    fs::write_file(written, u.file);
    const std::size_t program = std::min<std::size_t>(u.header.u_file_size, u.file.size());
    out("{}: unpacked, {} bytes{}: {}\n", fs::to_text(input.filename()), u.file.size(),
        u.file.size() > program ? std::format(" (the program {}, then the {} bytes of data after it, as they were)", program, u.file.size() - program) : "",
        fs::to_text(written));
    return kExitOk;
}

}  // namespace cb::formats::upx
