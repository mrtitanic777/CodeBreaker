#include "formats/capture/capture_command.hpp"

#include <charconv>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "formats/capture/capture.hpp"
#include "formats/capture/image_to_pe.hpp"

namespace cb::formats::capture {

namespace {

constexpr const char* kUsage =
    "usage: capture <program> [args...] [--out FILE] [--wait MS] [--oep RVA]\n"
    "       capture --pid <N> [--out FILE] [--oep RVA]";

std::optional<std::uint32_t> parse_u32(const std::string& s) {
    std::uint32_t v = 0;
    const int base = (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? 16 : 10;
    const char* begin = s.data() + (base == 16 ? 2 : 0);
    const auto [p, ec] = std::from_chars(begin, s.data() + s.size(), v, base);
    if (ec != std::errc() || p != s.data() + s.size()) return std::nullopt;
    return v;
}

}  // namespace

int run_command(std::span<const std::string> argv) {
    std::vector<std::string> args(argv.begin(), argv.end());
    if (args.size() == 1 && (args[0] == "--help" || args[0] == "-h")) { out("{}\n", kUsage); return kExitOk; }

    CaptureOptions o;
    std::filesystem::path out_file;
    std::optional<std::uint32_t> oep;
    std::vector<std::string> positional;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        const auto value = [&](const char* flag) -> std::string {
            if (i + 1 >= args.size()) throw UsageError(std::string(flag) + " needs a value");
            return args[++i];
        };
        if (a == "--out") out_file = fs::from_text(value("--out"));
        else if (a == "--pid") { const auto n = parse_u32(value("--pid")); if (!n) throw UsageError("--pid needs a number"); o.pid = n; }
        else if (a == "--wait") { const auto n = parse_u32(value("--wait")); if (!n) throw UsageError("--wait needs milliseconds"); o.wait_ms = *n; }
        else if (a == "--oep") { oep = parse_u32(value("--oep")); if (!oep) throw UsageError("--oep needs an rva"); }
        else if (a.rfind("--", 0) == 0 && !o.pid && positional.empty()) throw UsageError(kUsage);
        else positional.push_back(a);
    }

    if (!o.pid) {
        if (positional.empty()) throw UsageError(kUsage);
        o.program = fs::from_text(positional[0]);
        o.args.assign(positional.begin() + 1, positional.end());
    }

    const CaptureResult c = capture(o);
    out("capture: {}\n", c.note);

    if (c.image.regions.empty() && c.image.virtual_image.empty()) {
        if (c.exited)
            out("capture: nothing was read -- the program exited before its code was in memory. A protection that needs the\n"
                "         original disc or a kernel driver (StarForce, SecuROM, SafeDisc) stops here; a copy without that\n"
                "         protection is the one to decompile.\n");
        else
            out("capture: nothing was read from the process.\n");
        return kExitUsage;
    }
    if (!c.known_disk && !o.pid)
        out("capture: could not read the program's on-disk bytes to tell a decrypted image from an unchanged one\n");
    if (c.known_disk && !c.changed)
        out("capture: the image never differed from the file on disk -- it may not be protected; the file itself is the one to decompile\n");
    if (!c.settled)
        out("capture: the image had not settled when the wait ran out; try a longer --wait, or --pid once the program is past its loading screen\n");

    const Reconstructed r = reconstruct(c.image, oep);
    out("capture: reconstructed PE -- {}\n", r.note);

    std::filesystem::path written = out_file;
    if (written.empty())
        written = o.pid ? std::filesystem::path("pid" + std::to_string(*o.pid) + ".captured.exe")
                        : std::filesystem::path(o.program).concat(".captured.exe");
    fs::write_file(written, r.file);
    out("capture: wrote {} bytes to {}\n", r.file.size(), fs::to_text(written));
    if (r.imports_rebuilt)
        out("capture: rebuilt {} import(s) into a .cbimp directory -- calls to other modules resolve to names\n", r.imports_rebuilt);
    else
        out("capture: imports were not rebuilt -- calls to other modules show as raw addresses\n");
    out("capture: decompile it with `codebreaker decompile {}`\n", fs::to_text(written.filename()));
    return kExitOk;
}

}  // namespace cb::formats::capture
