#include "build/own_compiler.hpp"

#include <fstream>
#include <iterator>
#include <optional>

#include "build/codegen16/codegen16.hpp"
#include "build/codegen32/codegen32.hpp"
#include "build/front/compile.hpp"
#include "build/front/cplusplus/cplusplus.hpp"

namespace cb::build::tools {

Run compile_c(Bits bits, const std::vector<std::string>& arguments, const std::filesystem::path& folder, const std::vector<std::string>& include_folders) {
    front::Host host;
    host.read = [&](const std::string& name) -> std::optional<std::string> {
        const std::filesystem::path path = folder / name;
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) return std::nullopt;
        std::ifstream file(path, std::ios::binary);
        if (!file) return std::nullopt;
        return std::string(std::istreambuf_iterator<char>(file), {});
    };
    host.write = [&](const std::string& name, const std::vector<std::uint8_t>& bytes) {
        std::ofstream file(folder / name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return file.good();
    };
    host.standard_folders = include_folders;
    host.generators_16.optimizing = [](codegen16::Function& f) { return codegen16::generate(f); };
    host.generators_32.optimizing = [](codegen16::Function& f) { return codegen32::generate(f); };
    host.generators_32.whole = [](codegen32::whole::Function& f) { return codegen32::whole::generate(f); };
    host.cpp = [](front::Unit& u, const std::string& source) { return front::cplusplus::make_cpp_parts(u, source); };
    const front::Compiled made = front::compile(front::CommandLine::parse(arguments, bits == Bits::Sixteen ? front::Machine::Bits16 : front::Machine::Bits32, host.read), host);
    Run run;
    run.exit_code = made.exit_code;
    run.out = made.out;
    return run;
}

}  // namespace cb::build::tools
