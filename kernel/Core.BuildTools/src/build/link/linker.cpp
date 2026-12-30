#include "build/link/linker.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

#include "build/link/directives.hpp"
#include "build/link/fault.hpp"
#include "build/link/new_executable.hpp"
#include "build/link/omf_reader.hpp"
#include "build/link/output.hpp"
#include "build/link/program.hpp"
#include "core/fs.hpp"

namespace cb::build::linking {
namespace {

namespace stdfs = std::filesystem;

// The program for DOS in front of a program for Windows when none was named: it says one line and ends.
Bytes usual_stub(bool is_library) {
    constexpr std::size_t kHeader = 0x40;
    const std::string_view line = is_library ? "This is a library for Microsoft Windows.\r\n$" : "This needs Microsoft Windows.\r\n$";
    Bytes out = to_bytes("MZ");
    for (const int word : {0, 1, 0, 4, 0, 0xFFFF, 0, 0xB8, 0, 0, 0, 0x40}) put(out, static_cast<std::uint32_t>(word), 2);
    out.resize(kHeader);
    // push cs / pop ds / mov dx, 0Eh / mov ah, 9 / int 21h / mov ax, 4C01h / int 21h
    append(out, Bytes{0x0E, 0x1F, 0xBA, 0x0E, 0x00, 0xB4, 0x09, 0xCD, 0x21, 0xB8, 0x01, 0x4C, 0xCD, 0x21});
    append(out, as_bytes(line));
    fill_up_to(out, 16);
    out[2] = out[0x3C] = static_cast<std::uint8_t>(out.size());
    return out;
}

class Link {
public:
    Link(Run& run, const stdfs::path& folder) : run_(run), folder_(folder) {}

    void go(const std::vector<std::string>& arguments) {
        std::string text;
        for (const std::string& a : arguments) (text += a) += ' ';
        Plan plan = read_directives(text, [&](const std::string& name) { return read(name); });
        if (plan.format != Format::Windows && plan.format != Format::WindowsLibrary) throw Fault(fault::kNotSupported, "this linker does not know the format yet");
        const std::string output = fs::from_text(plan.output).filename().string();
        if (plan.module_name.empty()) plan.module_name = fs::from_text(output).stem().string();
        std::ranges::transform(plan.module_name, plan.module_name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (plan.description.empty()) plan.description = output;
        std::vector<ObjectModule> modules;
        for (const std::string& name : plan.objects) {
            const auto file = read(name);
            if (!file) throw Fault(fault::kNotFound, "cannot open " + name);
            if (!is_omf(*file)) throw Fault(fault::kBadObject, name + " is not an object file");
            modules.push_back(read_omf(*file, name));
        }
        const auto warn = [&, disabled = plan.disabled](int number, const std::string& said) {
            if (!disabled.contains(number)) run_.err += std::format("Warning! W{:04}: {}\n", number, said);
        };
        const Program program(std::move(plan), std::move(modules), [](const std::string&) { return std::optional<ObjectModule>(); }, warn);
        if (const auto missing = program.undefined(); !missing.empty()) {
            const bool is_allowed = program.plan().allows_undefined;
            for (const Symbol* const s : missing) run_.err += std::format("{}{:04}: {} is an undefined reference\n", is_allowed ? "Warning! W" : "Error! E", is_allowed ? 1028 : fault::kUndefined, s->name);
            if (!is_allowed) {
                run_.exit_code = 1;
                return;
            }
        }
        if (program.plan().format == Format::Windows) {
            if (!program.has_stack()) warn(1014, "stack segment not found");
            if (program.stack_size() < 512) warn(1172, "stack size is less than 512 bytes");
            if (program.plan().start.empty() && std::ranges::none_of(program.modules(), [](const ObjectModule& m) { return m.start.has_value(); })) warn(1023, "no starting address found, using 0001:0000");
        }
        const Bytes stub = program.plan().stub.empty() ? usual_stub(program.plan().format == Format::WindowsLibrary) : needed(program.plan().stub), resources = needed(program.plan().resources);
        write(program.plan().output, new_executable(program, stub, resources));
    }

private:
    std::optional<Bytes> read(const std::string& name) const {
        const stdfs::path path = folder_ / fs::from_text(name);
        std::error_code error;
        if (!stdfs::is_regular_file(path, error)) return std::nullopt;
        return fs::read_file(path);
    }
    Bytes needed(const std::string& name) const {
        if (name.empty()) return {};
        auto file = read(name);
        if (!file) throw Fault(fault::kNotFound, "cannot open " + name);
        return std::move(*file);
    }
    void write(const std::string& name, const Bytes& bytes) const { fs::write_file(folder_ / fs::from_text(name), bytes); }

    Run& run_;
    stdfs::path folder_;
};

}  // namespace

Run link(const std::vector<std::string>& arguments, const stdfs::path& folder) {
    Run run;
    run.exit_code = 0;
    try {
        Link(run, folder).go(arguments);
    } catch (const Fault& f) {
        run.err += std::format("Error! E{:04}: {}\n", f.number(), f.what());
        run.exit_code = 1;
    }
    return run;
}

}  // namespace cb::build::linking
