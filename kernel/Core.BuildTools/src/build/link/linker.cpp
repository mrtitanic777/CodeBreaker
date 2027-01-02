#include "build/link/linker.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "build/link/coff_reader.hpp"
#include "build/link/debugger_records16.hpp"
#include "build/link/directives.hpp"
#include "build/link/dos_program.hpp"
#include "build/link/export_table.hpp"
#include "build/link/fault.hpp"
#include "build/link/library.hpp"
#include "build/link/linear_executable.hpp"
#include "build/link/map_file.hpp"
#include "build/link/new_executable.hpp"
#include "build/link/omf_reader.hpp"
#include "build/link/output.hpp"
#include "build/link/portable_executable.hpp"
#include "build/link/program.hpp"
#include "build/tool_files.hpp"
#include "core/dos_name.hpp"
#include "core/fs.hpp"

namespace cb::build::linking {
namespace {

namespace stdfs = std::filesystem;

// The program for DOS in front of a program for Windows when none was named: it says one line and ends.
Bytes usual_stub(const std::string& said) {
    constexpr std::size_t kHeader = 0x40;
    const std::string line = said + ".\r\n$";
    Bytes out = to_bytes("MZ");
    for (const int word : {0, 1, 0, 4, 0, 0xFFFF, 0, 0xB8, 0, 0, 0, 0x40}) put(out, static_cast<std::uint32_t>(word), 2);
    out.resize(kHeader);
    // push cs / pop ds / mov dx, 0Eh / mov ah, 9 / int 21h / mov ax, 4C01h / int 21h
    append(out, Bytes{0x0E, 0x1F, 0xBA, 0x0E, 0x00, 0xB4, 0x09, 0xCD, 0x21, 0xB8, 0x01, 0x4C, 0xCD, 0x21});
    append(out, as_bytes(line));
    constexpr std::size_t kParagraph = 16;
    out[2] = static_cast<std::uint8_t>((out.size() + kParagraph - 1) / kParagraph * kParagraph);
    return out;
}

bool has_ending(const std::string& name) { return !fs::from_text(name).extension().empty(); }

class Link {
public:
    Link(Run& run, const stdfs::path& folder, const std::vector<std::string>& library_folders) : run_(run), folder_(folder), library_folders_(library_folders) {}

    // A library in the place of an object: all that it has, as the start of a .com file (crtcom.lib) is given.
    static void take_all(const Library& library, std::vector<ObjectModule>& modules) {
        for (std::size_t i = 0; i < library.size(); ++i) modules.push_back(library.module(i));
    }

    void go(const std::vector<std::string>& arguments) {
        std::string text;
        for (const std::string& a : arguments) (text += a) += ' ';
        Plan plan = read_directives(text, [&](const std::string& name) { return read(name); });
        const bool is_nt = plan.format == Format::Nt || plan.format == Format::NtLibrary;
        disabled_ = plan.disabled;
        if (!plan.is_like_link && !plan.is_like_link_32) plan.library_folders.insert(plan.library_folders.end(), library_folders_.begin(), library_folders_.end());    // (LINK's command has looked there itself)
        complete(plan);
        std::vector<ObjectModule> modules;
        for (const std::string& name : plan.objects) {
            const std::string file = plan.keeps_names || has_ending(name) ? name : name + ".obj";
            const auto bytes = read(file);
            if (!bytes) throw Fault(fault::kNotFound, std::format("the object {} is not there", file));
            if (is_coff(*bytes)) modules.push_back(read_coff(*bytes, file));
            else if (is_omf(*bytes)) modules.push_back(read_omf(*bytes, file));
            else if (Library::is_one(*bytes)) take_all(Library(file, *bytes, plan.is_case_exact), modules);
            else throw Fault(fault::kBadObject, file + " is not an object file");
        }
        Libraries libraries([&](const std::string& name) { return read(name); }, plan.library_folders, plan.is_case_exact);
        Program program(std::move(plan), std::move(modules), libraries, [&](int number, const std::string& said) { say(number, said); });
        const Plan& p = program.plan();
        missing(program);
        if (p.format == Format::Windows || program.is_for_dos()) {
            if (p.format == Format::Windows ? !program.has_stack() : p.format != Format::DosCom && !program.stack()) say(fault::kNoStack, "the program has no stack");
            if (p.format == Format::Windows ? program.stack_size() < 512 : p.stack_size && *p.stack_size < 512) say(fault::kSmallStack, "the stack has less than 512 bytes");
            if (p.start.empty() && std::ranges::none_of(program.modules(), [](const ObjectModule& m) { return m.start.has_value(); })) say(fault::kNoStart, std::string("nothing says where the program starts, so it starts at ") + (p.format == Format::Windows ? "0001:0000" : p.format == Format::RawBinary ? "00000000" : "0000:0000"));
        }
        if (has_failed_) return;
        const Bytes stub = this->stub(p);
        if (is_nt) program.begin_at(first_address(program, stub.size()));
        if (p.map) write(*p.map, as_bytes(map_file(program, p.output, libraries.all())));
        for (const PlannedExport& e : p.exports)                // (LINK 2.50 says nothing of them and leaves them out)
            if (!e.passed_on.empty()) run_.err += std::format("LINK : warning: \"{}\" is passed on to {}; LINK 2.50 leaves such an export out\n", e.name, e.passed_on);
        if (!p.export_list.empty()) write(p.export_list, as_bytes(export_list(exports_of(program))));
        if (program.is_for_dos()) return write(p.output, for_debuggers(dos_program(program, [&](int number, const std::string& said) { say(number, said); }), program, libraries));
        if (program.is_driver()) return write(p.output, linear_executable(program, stub));
        const auto resources = p.resources.empty() ? Bytes() : read(p.resources);
        if (!resources) throw Fault(fault::kNoResource, std::format("the resources {} are not there", p.resources));
        const std::vector<std::string> paths(libraries.paths().begin(), libraries.paths().begin() + static_cast<std::ptrdiff_t>(std::min(program.libraries_searched(), libraries.paths().size())));
        write(p.output, is_nt ? portable_executable(program, stub, *resources, static_cast<std::uint32_t>(std::time(nullptr)), paths) : for_debuggers(new_executable(program, stub, *resources), program, libraries));
    }

private:
    // The program with the information for debuggers behind it. A .com file, which is loaded as it is, has it in a file of its own: the time, and the rest.
    Bytes for_debuggers(Bytes file, const Program& program, const Libraries& libraries) const {
        if (!program.plan().has_code_view) return file;
        std::vector<std::string> names;
        for (const Library& l : libraries.all()) names.push_back(l.name());
        const Bytes view = code_view_of_segments(program, std::move(names));
        if (program.plan().format == Format::DosCom) {
            Bytes own;
            put(own, static_cast<std::uint32_t>(std::time(nullptr)), 4);
            append(own, view);
            write(stdfs::path(program.plan().output).replace_extension(".dbg").string(), own);
            return file;
        }
        fill_up_to(file, 4);
        append(file, view);
        return file;
    }
    void say(int number, const std::string& said) {
        if (number >= fault::kFirstError) {
            has_failed_ = true;
            run_.exit_code = 1;
            run_.err += std::format("Error: {}\n", said);
        } else if (!disabled_.contains(number)) {
            run_.err += std::format("Warning {}: {}\n", number, said);
        }
    }
    // The names that were left to us.
    static void complete(Plan& plan) {
        const bool is_library = plan.format == Format::WindowsLibrary || plan.format == Format::NtLibrary;
        if (plan.output.empty() && !plan.objects.empty()) plan.output = fs::to_text(fs::from_text(plan.objects.front()).stem());
        if (!plan.keeps_names && !has_ending(plan.output)) plan.output += is_library ? ".dll" : plan.format == Format::DosCom ? ".com" : plan.format == Format::RawBinary ? ".bin" : plan.format == Format::WindowsDriver ? ".vxd" : ".exe";
        const stdfs::path output = fs::from_text(plan.output);
        if (plan.map && plan.map->empty()) plan.map = fs::to_text(output.stem()) + ".map";
        else if (plan.map && !has_ending(*plan.map)) *plan.map += ".map";
        if (plan.format == Format::Nt || plan.format == Format::NtLibrary) {
            if (plan.module_name.empty()) plan.module_name = fs::to_text(output.filename());
            return;
        }
        if (plan.module_name.empty()) plan.module_name = fs::to_text(output.stem()).substr(0, 8);      // (as long as names of files were)
        std::ranges::transform(plan.module_name, plan.module_name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (plan.description.empty() && plan.format != Format::WindowsDriver) plan.description = fs::to_text(output.filename());
    }
    void missing(const Program& program) {
        auto all = program.undefined();
        const Plan& p = program.plan();
        if (p.format == Format::Windows || p.format == Format::WindowsLibrary)
            std::erase_if(all, [&](const Symbol* const s) {     // (nobody but the export asks for it)
                const bool is_export = s->users.empty() && std::ranges::any_of(p.exports, [&](const PlannedExport& e) { return program.symbol(e.internal) == s; });
                if (is_export) say(fault::kNoExport, std::format("the export {} is nowhere", s->name));
                return is_export;
            });
        for (const Symbol* const s : all)
            for (const std::size_t m : s->users) run_.err += std::format("module {} asks for {}, which is nowhere\n", program.modules()[m].called(), s->name);
        for (const Symbol* const s : all) say(p.allows_undefined ? int{fault::kNowhere} : int{fault::kUndefined}, "nothing has the name " + s->name);
    }
    Bytes stub(const Plan& plan) {
        if (!plan.has_stub) return {};
        if (!plan.stub.empty()) {
            if (auto file = read(plan.stub)) return std::move(*file);
            say(fault::kNoStub, std::format("the stub {} is not there", plan.stub));
        }
        if (plan.is_like_link_32) return usual_stub("A program or library for Windows NT or 95");
        switch (plan.format) {
        case Format::Nt: return usual_stub("This needs Windows 95");
        case Format::NtLibrary: return usual_stub("This is a library for Windows NT or 95");
        case Format::WindowsDriver: return usual_stub("This is a driver for Windows");
        case Format::WindowsLibrary: return usual_stub("This is a library for " + plan.system_name);
        default: return usual_stub("This needs " + plan.system_name);
        }
    }
    stdfs::path there(const std::string& name) const { return fs::from_text(fs::dos_name(fs::to_text(folder_ / fs::from_text(name)))); }
    std::optional<Bytes> read(const std::string& name) const {
        const stdfs::path path = there(name);
        if (const std::string_view* const given = tool_files::find(fs::to_text(path))) return to_bytes(*given);
        std::error_code error;
        if (!stdfs::is_regular_file(path, error)) return std::nullopt;
        return fs::read_file(path);
    }
    void write(const std::string& name, ByteView bytes) const { fs::write_file(there(name), Bytes(bytes.begin(), bytes.end())); }

    Run& run_;
    stdfs::path folder_;
    const std::vector<std::string>& library_folders_;
    std::set<int> disabled_;
    bool has_failed_ = false;
};

}  // namespace

Run link(const std::vector<std::string>& arguments, const stdfs::path& folder, const std::vector<std::string>& library_folders) {
    Run run;
    run.exit_code = 0;
    try {
        Link(run, folder, library_folders).go(arguments);
    } catch (const Fault& f) {
        run.err += std::format("Error: {}\n", f.what());
        run.exit_code = 1;
    }
    return run;
}

}  // namespace cb::build::linking
