#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>

#include "build/own_compiler.hpp"
#include "build/rc/command.hpp"
#include "core/dos_name.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"

namespace cb::build::tools {

Run compile_resources(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const Environment& variables) {
    rc::Host host;
    host.read = [&folder](const std::string& name) -> std::optional<Bytes> {
        const std::filesystem::path path = fs::from_text(fs::dos_name(fs::to_text(folder / fs::from_text(name))));
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) return std::nullopt;
        std::ifstream file(path, std::ios::binary);
        if (!file) return std::nullopt;
        return Bytes(std::istreambuf_iterator<char>(file), {});
    };
    host.write = [&folder](const std::string& name, ByteView bytes) {
        std::ofstream file(folder / fs::from_text(name), std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return file.good();
    };
    if (const auto include = variables.find("INCLUDE"); include != variables.end())
        for (const std::string_view f : text::split(std::string_view(include->second), ';'))
            if (!f.empty()) host.folders.emplace_back(f);
    const rc::Ran ran = rc::run_command(arguments, bits == Bits::ThirtyTwo, host);
    Run run;
    run.exit_code = ran.exit_code;
    run.out = ran.out;
    return run;
}

}  // namespace cb::build::tools
