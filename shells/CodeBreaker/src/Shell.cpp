// The shell's commands: namespace, version and help.
#include "Shell.hpp"

#include "CodeBreaker.h"
#include "ImageCommand.hpp"
#include "ProcessorCommand.hpp"
#include "VolumeCommand.hpp"
#include "core/fs.hpp"
#include "core/parts.hpp"
#include "core/text.hpp"
#include "core/version.hpp"

#include <exception>
#include <filesystem>
#include <iomanip>
#include <string>

namespace Shell {
namespace {

constexpr const char* Usage =
    "usage: CodeBreaker <command>\n"
    "  namespace [<path>] [--depth <n>]   the namespace as a tree, from <path> (default \\)\n"
    "  drivers                            the drivers loaded\n"
    "  open <file> [--no-functions]       a program through its driver: sections, functions\n"
    "  disasm <file> [--address <hex>]    a program's instructions [--processor <p>] [--count <n>]\n"
    "  processors                         every processor CodeBreaker reads\n"
    "  list <file>                        the volumes in a disc, disk or package, and their files\n"
    "  extract-file <file> <path> <out>   one file out of a volume [--volume <n>]\n"
    "  version [--licenses]               the shell's and Core's versions; the licenses of what is in CodeBreaker\n"
    "  help                               this text\n";

struct TreePrinter {
    std::ostream* out;
};

// One line per object: its name indented by depth, then its type.
int PrintObject(void* context, const char* path, const CbObjectInfo* info, uint32_t depth) {
    std::ostream& out = *static_cast<TreePrinter*>(context)->out;
    std::string label = std::string(depth * 2, ' ') + (depth == 0 ? std::string(path) : std::string(info->name));
    out << std::left << std::setw(40) << label << ' ' << info->typeName << '\n';
    return 0;
}

int ListNamespace(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    std::string path = "\\";
    uint32_t depth = 64;
    for (std::size_t i = 1; i < arguments.size(); ++i) {
        if (arguments[i] == "--depth" && i + 1 < arguments.size()) {
            depth = static_cast<uint32_t>(std::stoul(arguments[++i]));
        } else if (!arguments[i].empty() && arguments[i][0] == '\\') {
            path = arguments[i];
        } else {
            errors << Usage;
            return 2;
        }
    }
    TreePrinter printer{&out};
    CbStatus status = CbSdk_WalkNamespace(path.c_str(), depth, PrintObject, &printer);
    if (CB_FAILED(status)) {
        errors << "CodeBreaker: " << path << ": " << CbSdk_GetStatusName(status) << '\n';
        return 1;
    }
    return 0;
}

int ShowVersion(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    if (arguments.size() > 1) {
        if (arguments.size() > 2 || arguments[1] != "--licenses") {
            errors << Usage;
            return 2;
        }
        const std::filesystem::path file = cb::parts::licenses();
        if (file.empty()) {
            errors << "CodeBreaker: this copy has no file with the licenses\n";
            return 1;
        }
        out << cb::text::replace_all(cb::fs::read_text(file), "\r\n", "\n");
        return 0;
    }
    uint32_t core = 0;
    KeGetVersion(&core);
    out << "CodeBreaker " << cb::kVersion << ", Core " << (core >> 16) << '.' << (core & 0xFFFF) << '\n';
    return 0;
}

int RunCommand(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    const std::string command = arguments.empty() ? "namespace" : arguments[0];
    if (command == "help" || (arguments.size() > 1 && (arguments[1] == "--help" || arguments[1] == "-h")) || command == "--help" || command == "-h") {
        out << Usage;
        return 0;
    }
    if (command == "namespace") {
        return ListNamespace(arguments, out, errors);
    }
    if (command == "drivers") {
        return ListNamespace({"namespace", "\\Drivers", "--depth", "1"}, out, errors);
    }
    if (command == "open") {
        return ShowImage(arguments, out, errors);
    }
    if (command == "disasm") {
        return Disassemble(arguments, out, errors);
    }
    if (command == "processors") {
        return ListProcessors(out);
    }
    if (command == "list") {
        return ListVolumes(arguments, out, errors);
    }
    if (command == "extract-file") {
        return ExtractEntry(arguments, out, errors);
    }
    if (command == "version") {
        return ShowVersion(arguments, out, errors);
    }
    errors << "CodeBreaker: unknown command '" << command << "'\n" << Usage;
    return 2;
}

}  // namespace

int RunShell(const std::vector<std::string>& arguments, std::ostream& out, std::ostream& errors) {
    CbStatus status = CbSdk_Start();
    if (CB_FAILED(status)) {
        errors << "CodeBreaker: cannot start: " << CbSdk_GetStatusName(status) << '\n';
        return 1;
    }
    int result = 2;
    try {
        result = RunCommand(arguments, out, errors);
    } catch (const std::exception& error) {
        errors << "CodeBreaker: " << error.what() << '\n' << Usage;
    }
    CbSdk_Stop();
    return result;
}

}  // namespace Shell
