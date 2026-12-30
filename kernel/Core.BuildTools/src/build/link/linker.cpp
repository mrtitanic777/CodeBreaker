#include "build/link/linker.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <system_error>
#include <utility>

#include "build/link/directives.hpp"
#include "build/link/fault.hpp"
#include "build/link/new_executable.hpp"
#include "build/link/omf_reader.hpp"
#include "build/link/program.hpp"
#include "core/fs.hpp"

namespace cb::build::linking {
namespace {

namespace stdfs = std::filesystem;

class Link {
public:
    Link(Run& run, const stdfs::path& folder) : run_(run), folder_(folder) {}

    void go(const std::vector<std::string>& arguments) {
        std::string text;
        for (const std::string& a : arguments) (text += a) += ' ';
        Plan plan = read_directives(text, [&](const std::string& name) { return read(name); });
        if (plan.format != Format::Windows && plan.format != Format::WindowsLibrary) throw Fault(fault::kNotSupported, "this linker does not know the format yet");
        std::vector<ObjectModule> modules;
        for (const std::string& name : plan.objects) {
            const auto file = read(name);
            if (!file) throw Fault(fault::kNotFound, "cannot open " + name);
            if (!is_omf(*file)) throw Fault(fault::kBadObject, name + " is not an object file");
            modules.push_back(read_omf(*file, name));
        }
        const std::set<int> disabled = plan.disabled;
        const Program program(std::move(plan), std::move(modules), [](const std::string&) { return std::optional<ObjectModule>(); }, [&](int number, const std::string& said) {
            if (!disabled.contains(number)) run_.err += std::format("Warning! W{:04}: {}\n", number, said);
        });
        if (const auto missing = program.undefined(); !missing.empty()) {
            const bool is_allowed = program.plan().allows_undefined;
            for (const Symbol* const s : missing) run_.err += std::format("{}{:04}: {} is an undefined reference\n", is_allowed ? "Warning! W" : "Error! E", is_allowed ? 1028 : fault::kUndefined, s->name);
            if (!is_allowed) {
                run_.exit_code = 1;
                return;
            }
        }
        const Bytes stub = needed(program.plan().stub), resources = needed(program.plan().resources);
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
