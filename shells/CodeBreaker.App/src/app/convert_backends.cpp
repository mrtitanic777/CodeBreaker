// app/convert_backends.cpp -- the routes of the conversion pipeline (convert.hpp): which stages each kind of file passes through, and the
// writers and the decompiler each calls.
//
//   Windows 32-bit (PE, x86), Windows 16-bit (NE), drivers (LE/LX), DOS     Opening, Disassembling (the NASM / MASM-style source that builds back
//                                                                           into the original: source/pe_writer ...), Decompiling (C)
//   Windows 64-bit (PE32+, x64)                                             Opening, Decompiling (C, or C++ for a program written in C++),
//                                                                           Checking (the source built with Visual C++ x64 and each function run beside
//                                                                           the original, as `check` does: convert_judge.hpp, for any route whose lane judges)
//   a Windows program packed by UPX (32- or 64-bit)                         Unpacking (formats/upx: the program as `upx -d` gives it back,
//                                                                           kept as unpacked/<name>), then the route of the program it held
//   a .NET program (a PE with a CLR header, 32- or 64-bit)                  Opening, Decompiling (its C#: ILSpy, after de4dot when it was
//                                                                           obfuscated; xna/run)
//   a console cartridge, disc executable or snapshot of a registered lane   Opening, Disassembling (its machine's assembly source)
//   a disc image, floppy or hard-disk image, cabinet                        Unpacking (its programs taken out), Disassembling (each program through
//                                                                           the route of its own kind)
//
//   a C# or Python source file, with a language asked for                   Opening, Translating (through the hub), Checking (both run, outputs compared)
//   a Java game's folder: a project's workspace (or any folder inside it), Opening (the source root, jar, libraries and entry found: java/port.hpp),
//   a decompiled game folder with its source, a Java source tree            Translating (the whole source to C++03 for PC, with Content: `java port`),
//                                                                           Writing, then Building (CMake, in the output folder: the program)
//
// Anything else is Unsupported, with what identification says it is.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <fstream>
#include <optional>
#include <set>
#include <stdexcept>

#include "app/convert.hpp"
#include <utility>
#include "app/convert_judge.hpp"
#include "app/parts.hpp"
#include "base/config.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/cpp_program.hpp"
#include "decompile/decompiler.hpp"
#include "engine/lane_kit.hpp"
#include "engine/lane_registry.hpp"
#include "engine/machine_lanes.hpp"
#include "files/files.hpp"
#include "formats/language.hpp"
#include "formats/cab.hpp"
#include "formats/dell_bios.hpp"
#include "formats/detect.hpp"
#include "formats/pe.hpp"
#include "formats/rust_places.hpp"
#include "symbols/cpp_classes.hpp"
#include "formats/upx.hpp"
#include "naming/workbench.hpp"
#include "source/assembly_parts.hpp"
#include "source/dos_writer.hpp"
#include "source/le_writer.hpp"
#include "source/ne_writer.hpp"
#include "source/pe_writer.hpp"
#include "conform/translate_file.hpp"
#include "verify/lanes/image_lane.hpp"

namespace cb::app::convert {

namespace stdfs = std::filesystem;

namespace {

constexpr std::uint16_t kCvMachineX86 = 0x014C;
constexpr std::uint16_t kCvMachineX64 = 0x8664;

// ---- the tools every route finds the same way the commands do ------------------------------------------------------------------

struct CvTools {
    config::Config config;

    explicit CvTools(const config::Config& c) : config(c) {}
    source::dos_writer::Options dos_options() const {
        return source::dos_writer::options_for(config.state() / "assembly_probes.json");
    }
    source::FindStub stub_finder() const { return source::dos_writer::stub_finder(dos_options()); }
};

std::string cv_lower(std::string_view s) { return text::lower(s); }

// Writer output goes into a folder of its own; the source (not the program the writer rebuilt to check itself) is kept in the work folder.
stdfs::path cv_scratch(const stdfs::path& work) {
    stdfs::path scratch = work / ".build";
    stdfs::create_directories(scratch);
    return scratch;
}

// The writers of whole Windows files assemble with a line `[map symbols <path>]` at the top, naming the map file in their scratch folder; in the kept
// source it names the map by its file name alone, as the assembler would write it beside the source (the scratch folder goes away). A file it
// pulls in from the scratch folder (`incbin` of a DOS stub) is kept beside it and named the same way, so the kept source builds on its own.
void cv_keep(const stdfs::path& source, const stdfs::path& work) {
    const Bytes raw = fs::read_file(source);   // (bytes as the writer wrote them: its source text is Latin-1)
    std::string text(reinterpret_cast<const char*>(raw.data()), raw.size());
    const std::string marker = "[map symbols ";
    const std::size_t at = text.find(marker);
    if (at != std::string::npos && at < 8) {
        const std::size_t end = text.find(']', at);
        if (end != std::string::npos) {
            const std::string name = fs::to_text(fs::from_text(text.substr(at + marker.size(), end - at - marker.size())).filename());
            text = text.substr(0, at + marker.size()) + name + text.substr(end);
        }
    }
    const std::string pulled = "incbin \"" + fs::to_text(source.parent_path()) + "/";
    for (std::size_t in = text.find(pulled); in != std::string::npos; in = text.find(pulled, in + 1)) {
        const std::size_t from = in + 8, close = text.find('"', from);
        if (close == std::string::npos) break;
        const stdfs::path file = fs::from_text(text.substr(from, close - from));
        stdfs::copy_file(file, work / file.filename(), stdfs::copy_options::overwrite_existing);
        text.replace(from, close - from, fs::to_text(file.filename()));
    }
    fs::write_file(work / source.filename(), ByteView(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

// What a DOS program's source needs to build alone (`build --dos`): its .build.json, header, link script, overlay and its unpacker's folder. Not what a build makes again.
void cv_keep_dos_side_files(const stdfs::path& scratch, const stdfs::path& work) {
    std::error_code ec;
    for (stdfs::recursive_directory_iterator it(scratch, ec), end; !ec && it != end; it.increment(ec)) {
        const stdfs::path relative = it->path().lexically_relative(scratch);
        if (it->is_directory(ec)) {
            if (relative == "file") it.disable_recursion_pending();
            continue;
        }
        const std::string extension = cv_lower(fs::to_text(relative.extension()));
        if (extension == ".obj" || extension == ".map" || extension == ".err" || cv_lower(fs::to_text(relative.stem())) == "probe") continue;
        if (extension == ".asm" && relative.parent_path().empty()) continue;   // (the sources are kept by cv_keep)
        if ((extension == ".exe" || extension == ".com" || extension == ".bin") && stdfs::exists(stdfs::path(it->path()).replace_extension(".asm"), ec)) continue;
        stdfs::create_directories((work / relative).parent_path());
        stdfs::copy_file(it->path(), work / relative, stdfs::copy_options::overwrite_existing);
    }
}

// What came of assembling the source again, for a program whose built copy is not kept: one that came out the same is the file it was made from.
Compiled cv_assembled(bool built, bool same) {
    if (!built) return {Compiled::State::Failed, {}, "The assembly source did not assemble into a program, so there is no program to run."};
    return {Compiled::State::Built, {}, same ? "The source was assembled again and is your original file byte for byte, so no second copy was kept: run the original."
                                             : "The source was assembled again, but some bytes differ from the original, so it may not run and was not kept."};
}

// The program the writer assembled from its source to check itself, kept as the conversion's built program: <work>/build/<the input's own
// name>, with BUILD.txt saying how it was made, whether it is the original byte for byte, and what it still needs to run. Nothing when the
// assembler built nothing.
void cv_keep_built(Reporter& r, const std::optional<stdfs::path>& image, bool same, const stdfs::path& input, const stdfs::path& work) {
    if (!image || !stdfs::is_regular_file(*image)) {
        r.compiled(cv_assembled(false, false));
        return;
    }
    r.compiled({Compiled::State::Built, stdfs::path("build") / input.filename(),
                same ? "Ready to run: it is the original byte for byte. It needs the files the original has beside it (DLLs, data)."
                     : "It may not be ready to run: some of its bytes differ from the original's (build/BUILD.txt)."});
    const stdfs::path folder = work / "build";
    stdfs::create_directories(folder);
    const std::string name = fs::to_text(input.filename());
    const std::string asm_name = cv_lower(name) + ".asm";
    stdfs::copy_file(*image, folder / input.filename(), stdfs::copy_options::overwrite_existing);
    std::string note = std::format("{} in this folder was assembled from {}, the program's reconstructed assembly source beside this folder,\n"
                                   "by CodeBreaker's assembler at the end of the conversion.\n\n",
                                   name, asm_name);
    note += same ? "It is the original program byte for byte: it runs exactly as the original does.\n"
                 : "It is NOT the original byte for byte: the assembler built it, but some bytes differ, so it may not run as the original does.\n";
    note += std::format("\nTo build it again, in the folder above this one:\n\n    codebreaker nasm -f bin -o build\\{} {}\n\n", name, asm_name);
    note += "To run it, it needs what the original needs beside it: the DLLs it loads and any plugin folders (a Qt program's platforms\\, for\n"
            "one), copied from where the original is installed.\n\n"
            "The .c files are a readable reconstruction of the same program. They are not what this program was built from, and they do not\n"
            "build it yet.\n";
    fs::write_text(folder / "BUILD.txt", note);
}

// ---- Windows and DOS programs ------------------------------------------------------------------------------------------------

enum class CvMz { Pe, Ne, Le, Dos };

// A 64-bit program, or a large 32-bit one: only its C or C++ is written.
Compiled cv_not_compiled() {
    return {Compiled::State::NotTried, {}, "The C or C++ is there to read: it does not build into the whole program yet, so there is nothing to run. "
                                           "`codebreaker convert FILE --asm` writes assembly source that is built again (slow for a large program)."};
}

// The words under the progress bar while the decompiler works: which job, how far, and once it has taken a while, for how long.
std::string cv_decompile_words(std::string_view phase, std::size_t done, std::size_t total, std::chrono::steady_clock::duration taken) {
    std::string words = phase == "large" ? std::format("Large functions, retried: {} of {}", done, total) : std::format("{} of {} functions", done, total);
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(taken).count();
    if (seconds >= 20 && done < total) words += seconds < 60 ? std::format(" \xC2\xB7 {} s", seconds) : std::format(" \xC2\xB7 {} min {} s", seconds / 60, seconds % 60);
    return words;
}

// A 32-bit program's files that were assembly, as its symbol file lists them, by the name each is written under; and the linker's names.
struct CvAssembly {
    std::vector<source::assembly_parts::File> files;
    source::assembly_parts::Names names;
    std::set<std::uint64_t> functions;
    std::string listing;   // the program's own, with a label where each of them begins and ends
};

CvAssembly cv_assembly_files(const config::Config& config, const stdfs::path& input) {
    CvAssembly out;
    try {
        engine::LaneKit kit(config);
        naming::Workbench bench(symbols::Environment{&kit.corpus(), &kit.config()});
        const naming::names::AssemblyFiles& known = bench.namer().assembly_files(input);
        std::map<std::string, source::assembly_parts::File> by_name;   // (a file may be listed once for each piece of it)
        for (const naming::names::LinkedObject& file : known.files) {
            const std::string name = cv_lower(file.name.substr(file.name.find_last_of("\\/") + 1));
            source::assembly_parts::File& whole = by_name.try_emplace(name, source::assembly_parts::File{name, {}}).first->second;
            for (const auto& [at, size] : file.spans) whole.spans.emplace_back(at, static_cast<std::uint32_t>(size));
        }
        for (auto& [name, file] : by_name) out.files.push_back(std::move(file));
        out.names.program = fs::to_text(input.filename());
        for (const auto& [at, name] : known.linker_names) out.names.linker.emplace(at, name);
        out.names.shared.insert(known.shared.begin(), known.shared.end());
        out.functions.insert(known.functions.begin(), known.functions.end());
    } catch (const Error&) {   // (a file the namer cannot read: nothing is known of it)
        out.files.clear();
    }
    return out;
}

// The functions decompiled, as the decompiler counts them, reach the reporter. `assembly`: the files that can be written in assembly are, and are no C.
void cv_decompile(Reporter& r, const config::Config& config, const stdfs::path& input, const stdfs::path& work, CvAssembly assembly = {}) {
    engine::LaneKit kit(config);
    decompile::decompiler::Decompiler& decompiler = kit.decompiler();
    std::optional<source::assembly_parts::Listing> listing;
    std::string cannot;   // the files of assembly that are written as C all the same, and why
    if (!assembly.files.empty()) {
        listing.emplace(assembly.listing);
        std::set<std::string> can;
        for (const source::assembly_parts::File& file : assembly.files) {
            r.check();
            const source::assembly_parts::Cut made = source::assembly_parts::cut(*listing, file, assembly.names);
            if (!made.text.empty()) can.insert(file.name);
            else cannot += std::format("{:<16}  {}\n", file.name, made.why.substr(0, made.why.find('\n')));
        }
        decompiler.set_assembly_apart(std::move(can));
    }
    std::string phase;
    auto since = std::chrono::steady_clock::now();
    std::size_t last_total = 0;
    decompiler.set_phase([&](std::string_view p) {
        phase = std::string(p);
        since = std::chrono::steady_clock::now();
    });
    decompiler.set_progress([&](std::size_t done, std::size_t total) {
        if (total != last_total) {   // (another run of the decompiler: its own clock)
            last_total = total;
            since = std::chrono::steady_clock::now();
        }
        r.count(done, total, cv_decompile_words(phase, done, total, std::chrono::steady_clock::now() - since));
    });
    const decompile::decompiler::AsC c = decompiler.as_c(input);
    decompiler.set_progress(nullptr);
    decompiler.set_phase(nullptr);
    r.check();
    if (c.files.empty()) fs::write_text(work / (cv_lower(fs::to_text(input.stem())) + ".c"), c.text);
    for (const auto& [name, text] : c.files)   // (a program as the source files it was made of)
        fs::write_text(work / name, name == "SOURCE_FILES.txt" && !cannot.empty() ? text + "\nwere assembly too, and are C here:\n" + cannot : text);
    assembly.names.functions.insert(c.assembly.functions.begin(), c.assembly.functions.end());
    for (const auto& [at, size, name] : c.assembly.variables) assembly.names.variables.push_back({static_cast<std::uint64_t>(at), size, name});
    for (const auto& apart : c.assembly.files)
        for (const auto& [at, size] : apart.spans) assembly.names.assembly.emplace_back(static_cast<std::uint64_t>(at), static_cast<std::uint64_t>(at) + size);
    for (const auto& apart : c.assembly.files) {
        source::assembly_parts::File file{apart.name, {}};
        for (const auto& [at, size] : apart.spans) file.spans.emplace_back(static_cast<std::uint64_t>(at), size);
        const source::assembly_parts::Cut made = source::assembly_parts::cut(*listing, file, assembly.names);
        if (made.text.empty()) throw FormatError("convert", file.spans.front().first, file.name + " could not be written in assembly: " + made.why);
        fs::write_text(work / file.name, made.text);
    }
    std::string words = std::format("{} of {} functions", c.decompiled, std::max(c.found, c.decompiled));
    if (!c.files.empty() && c.files.front().first.ends_with(".rs")) words += std::format(" ({} written as Rust)", c.written);
    else if (c.written > 0) words += std::format(" ({} written as C++, {} of them kept as C, {} raw)", c.written, c.kept_as_c, c.kept_raw);   // (a C++ program: what became of each function)
    r.count(c.decompiled, std::max(c.found, c.decompiled), words);
}

std::optional<std::string> cv_packed(const stdfs::path& input);

// The most code (bytes in executable sections, as they are in the file) a 32-bit Windows program's route still writes whole as
// assembly source for: 2 MB, three minutes of the assembler's rounds.
constexpr std::uint64_t kCvWholeFileCode = 2u << 20;
std::uint64_t cv_code_bytes(const stdfs::path& input) {
    try {
        const formats::pe::Image image = formats::pe::Image::open(input);
        std::uint64_t n = 0;
        for (const formats::pe::Section& s : image.sections())
            if (s.is_code()) n += s.raw_size;
        return n;
    } catch (const std::exception&) {
        return 0;
    }
}

// `whole_file`: the program is also written whole as assembly source that builds back into it (a 32-bit Windows program's only
// while its code is small: the assembler takes every round over all of it, about 90 s a megabyte; `convert --asm` makes it for any).
Route cv_mz_route(CvMz kind, std::string route_name, bool whole_file = true) {
    Route route;
    route.name = std::move(route_name);
    route.stages = whole_file ? std::vector<State>{State::Opening, State::Disassembling, State::Decompiling} : std::vector<State>{State::Opening, State::Decompiling};
    route.run = [kind, whole_file](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        const config::Config& config = config::current();
        const CvTools tools(config);
        r.enter(State::Opening);
        if (kind == CvMz::Pe) {
            const formats::pe::Image image = formats::pe::Image::open(input);
            if (image.header().machine != kCvMachineX86) {
                const char* label = formats::pe::machine_label(image.header().machine);
                throw NotConvertible(std::format("This is a Windows program for the {} processor. CodeBreaker converts Windows programs for 32-bit x86 and x64.",
                                                 label != nullptr ? label : std::format("{:#06x}", image.header().machine)));
            }
            if (const std::optional<std::string> packed = cv_packed(input)) throw NotConvertible(*packed);
        }
        r.count(1, 1, fs::to_text(input.filename()));
        if (!whole_file) {
            r.compiled(cv_not_compiled());
            r.enter(State::Decompiling);
            cv_decompile(r, config, input, work);
            return;
        }

        r.enter(State::Disassembling);
        const stdfs::path scratch = cv_scratch(work);
        const auto say = [&r](std::string_view) { r.check(); };
        CvAssembly assembly;
        switch (kind) {
            case CvMz::Pe: {
                source::pe_writer::Options o;
                o.find_stub = tools.stub_finder();
                o.say = say;
                assembly = cv_assembly_files(config, input);
                o.marks = source::assembly_parts::marks(assembly.files, assembly.names.linker);
                if (!assembly.files.empty()) o.functions = assembly.functions;
                const source::pe_writer::Result done = source::pe_writer::reconstruct(input, scratch, o);
                assembly.names.imports = done.imports;
                if (!assembly.files.empty()) assembly.listing = fs::read_text(done.source);
                cv_keep(done.source, work);
                cv_keep_built(r, done.image, done.same, input, work);
                break;
            }
            case CvMz::Ne: {
                source::ne_writer::Options o;
                o.find_stub = tools.stub_finder();
                o.say = say;
                const source::ne_writer::Result done = source::ne_writer::reconstruct(input, scratch, o);
                cv_keep(done.source, work);
                cv_keep_built(r, done.image, done.same, input, work);
                break;
            }
            case CvMz::Le: {
                source::le_writer::Options o;
                o.say = say;
                const source::le_writer::Result done = source::le_writer::reconstruct(input, scratch, o);
                cv_keep(done.source, work);
                cv_keep_built(r, done.image, done.same, input, work);
                break;
            }
            case CvMz::Dos: {
                const source::dos_writer::Result done = source::dos_writer::reconstruct(input, scratch, tools.dos_options());
                if (done.sources.empty()) throw NotConvertible("No source could be written for this DOS program.");
                for (const stdfs::path& s : done.sources) cv_keep(s, work);
                r.compiled(cv_assembled(done.linked, done.file_same.value_or(done.same)));
                cv_keep_dos_side_files(scratch, work);
                break;
            }
        }
        r.count(1, 1);
        std::error_code ec;
        stdfs::remove_all(scratch, ec);

        r.enter(State::Decompiling);
        cv_decompile(r, config, input, work, std::move(assembly));
    };
    return route;
}

// Why a program's code is not on disk to read, when it is packed: the entry point is outside its largest code section, and that
// section's bytes are compressed or encrypted (near 8 bits of entropy a byte; machine code is near 6). Its code exists only in
// memory, after the loader at the entry point has unpacked it.
std::optional<std::string> cv_packed(const stdfs::path& input) {
    const formats::pe::Image image = formats::pe::Image::open(input);
    const formats::pe::Section* code = nullptr;
    for (const formats::pe::Section& s : image.sections())
        if (s.is_code() && (code == nullptr || s.virtual_size > code->virtual_size)) code = &s;
    if (code == nullptr || code->raw_size < 0x10000) return std::nullopt;
    const std::uint32_t entry = image.optional_header().entry_point;
    if (entry >= code->virtual_address && entry < code->virtual_address + std::max(code->virtual_size, code->raw_size)) return std::nullopt;
    const Bytes bytes = fs::read_file(input);
    if (static_cast<std::uint64_t>(code->raw_ptr) + code->raw_size > bytes.size()) return std::nullopt;
    std::array<std::uint64_t, 256> counts{};
    const std::size_t n = std::min<std::size_t>(code->raw_size, 8u << 20);
    for (std::size_t k = 0; k < n; ++k) ++counts[bytes[code->raw_ptr + k]];
    double entropy = 0;
    for (const std::uint64_t c : counts)
        if (c != 0) entropy -= static_cast<double>(c) / static_cast<double>(n) * std::log2(static_cast<double>(c) / static_cast<double>(n));
    if (entropy < 7.5) return std::nullopt;
    std::string loader = "a section of its own";
    for (const formats::pe::Section& s : image.sections())
        if (entry >= s.virtual_address && entry < s.virtual_address + std::max(s.virtual_size, s.raw_size))
            loader = s.name.empty() ? std::format("the section at RVA {:#x}", s.virtual_address) : "its " + s.name + " section";
    return std::format("This program's code is packed: it starts in a loader ({}), and its code section ({} MB in memory, {} MB on disk) holds "
                       "compressed or encrypted bytes ({:.2f} bits of entropy a byte), not instructions. The code exists only in memory, once the "
                       "loader has run; CodeBreaker reads programs as they are on disk.",
                       loader, code->virtual_size >> 20, code->raw_size >> 20, entropy);
}

// A 64-bit Windows program: its C or C++ (as it was written), judged (the win64 lane). Its whole-file NASM source is `convert --asm`'s:
// the decompiler reads the program itself, and for a large one the source is hundreds of megabytes assembled whole, round after round.
Route cv_pe64_route() {
    Route route;
    route.name = "pe64";
    route.stages = {State::Opening, State::Decompiling};
    route.run = [](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        r.enter(State::Opening);
        if (const std::optional<std::string> packed = cv_packed(input)) throw NotConvertible(*packed);
        r.count(1, 1, fs::to_text(input.filename()));
        r.compiled(cv_not_compiled());

        r.enter(State::Decompiling);
        cv_decompile(r, config::current(), input, work);
    };
    return judged(std::move(route));   // (the win64 lane judges it: convert_judge.hpp)
}

// A Windows program packed by UPX: unpacked first (formats/upx, as `upx -d` gives it back) into <work>/unpacked/<its name>,
// then converted by the route of the program it held.
bool cv_upx_packed(const stdfs::path& input) {
    try {
        return formats::upx::find_pack_header(fs::read_file(input)).has_value();
    } catch (const std::exception&) {
        return false;
    }
}

Route cv_upx_route(Route inner) {
    Route route = std::move(inner);
    route.name = "upx+" + route.name;
    route.stages.insert(route.stages.begin(), State::Unpacking);
    route.run = [run = std::move(route.run)](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        r.enter(State::Unpacking);
        const formats::upx::Unpacked u = formats::upx::unpack(fs::read_file(input));
        const stdfs::path program = work / "unpacked" / input.filename();
        stdfs::create_directories(program.parent_path());
        fs::write_file(program, u.file);
        r.count(1, 1, std::format("unpacked from UPX: {} bytes", u.file.size()));
        r.check();
        run(r, program, work);
    };
    return route;
}

// A .NET program: its C#, as ILSpy writes it (a project: .csproj and a .cs file per class), after de4dot when an obfuscator was over it. The
// assemblies a Costura-packed program carries are unpacked first and given to ILSpy (they lie in references/ beside the project), the project
// is made to build (xna/buildable.hpp), and the Building stage builds it with the .NET SDK and sets its types beside the original's.
// Is it a PE32+ for x64? (Read from the headers; anything unreadable is not.)
bool cv_is_pe64(const stdfs::path& input) {
    try {
        const formats::pe::Image image = formats::pe::Image::open(input);
        return image.header().is_plus && image.header().machine == kCvMachineX64;
    } catch (const std::exception&) {
        return false;
    }
}

// ---- consoles --------------------------------------------------------------------------------------------------------------------

std::string cv_machine_of(const stdfs::path& input) {
    std::string name = engine::machine_of_file(input);
    if (name.empty()) name = engine::machine_lanes().name_of_file(input);
    return name;
}

Route cv_machine_route(std::string machine) {
    Route route;
    route.name = "machine:" + machine;
    route.stages = {State::Opening, State::Disassembling};
    route.run = [machine](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        engine::register_all_lanes();
        r.enter(State::Opening);
        engine::LaneKit kit(config::current());
        const std::shared_ptr<const verify::lanes::Kind> lane = kit.machine_lane(machine);
        if (!lane) throw NotConvertible("The tools for this machine are not set up on this computer.");
        r.count(1, 1, fs::to_text(input.filename()));

        r.enter(State::Disassembling);
        const stdfs::path scratch = cv_scratch(work);
        const std::unique_ptr<verify::lanes::Prepared> prepared = lane->prepare(input, scratch);
        r.check();
        const auto* image = dynamic_cast<const verify::lanes::ImageLane::PreparedImage*>(prepared.get());
        const stdfs::path source_file = image != nullptr ? image->written.source : stdfs::path();
        if (source_file.empty()) throw NotConvertible("No source could be written for this program.");
        // everything the writer wrote beside its source, except the program it built again to check itself
        std::error_code ec;
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(source_file.parent_path(), ec)) {
            if (!e.is_regular_file(ec)) continue;
            if (image != nullptr && e.path() == image->written.built) continue;
            cv_keep(e.path(), work);
        }
        r.compiled(cv_assembled(image->written.linked, image->written.same));
        const std::size_t functions = image->written.functions.size();
        r.count(functions, functions, std::format("{} functions", functions));
        stdfs::remove_all(scratch, ec);
    };
    return route;
}

// ---- containers ------------------------------------------------------------------------------------------------------------------

bool cv_program_name(const std::string& path, const std::set<std::string>& lane_extensions) {
    static const std::set<std::string> kExecutable = {".exe", ".dll", ".com", ".sys", ".vxd", ".drv", ".cpl", ".ocx", ".scr", ".386", ".xex", ".xbe"};
    const std::string ext = cv_lower(fs::to_text(stdfs::path(fs::from_text(path)).extension()));
    return kExecutable.contains(ext) || lane_extensions.contains(ext);
}

constexpr std::uint64_t kCvLargestProgram = 256ull << 20;
constexpr std::size_t kCvMostPrograms = 200;

// What a route passes to a program inside a container: stage changes are not shown (the container's own stages are), counts are dropped.
class cv_InnerReporter final : public Reporter {
public:
    explicit cv_InnerReporter(Reporter& outer) : outer_(outer) {}
    void enter(State) override { outer_.check(); }
    void count(std::uint64_t, std::uint64_t, std::string_view) override { outer_.check(); }
    void check() override { outer_.check(); }
    void compiled(Compiled c) override { last_ = std::move(c); }
    // What the program just converted came to; then nothing, for the next one.
    Compiled take_compiled() { return std::exchange(last_, Compiled{}); }

private:
    Reporter& outer_;
    Compiled last_;
};

Plan cv_plan(const stdfs::path& input);

// Whether the file is a Windows cabinet, by its first bytes (a disc image is not read whole for it).
bool cv_is_cabinet(const stdfs::path& input) {
    std::ifstream in(input, std::ios::binary);
    char head[4] = {};
    return in.read(head, sizeof head) && std::string_view(head, sizeof head) == "MSCF";
}

// The programs of a container written under `unpacked`; their source goes to `work/<program>/`.
void cv_container_run(Reporter& r, const stdfs::path& input, const stdfs::path& work) {
    const stdfs::path unpacked = work / ".unpacked";
    stdfs::create_directories(unpacked);
    std::set<std::string> lane_extensions;
    for (const std::string& e : engine::lane_program_extensions()) lane_extensions.insert(e);

    r.enter(State::Unpacking);
    std::vector<stdfs::path> programs;
    if (cv_is_cabinet(input)) {
        r.count(0, 1, "cabinet");
        const auto files = formats::cab::extract(input, unpacked);
        std::uint64_t n = 0;
        for (const auto& f : files) {
            r.count(++n, files.size(), f.name);
            if (cv_program_name(f.name, lane_extensions) && programs.size() < kCvMostPrograms) programs.push_back(f.path);
        }
    } else {
        for (const files::Volume& volume : files::volumes(input)) {
            std::vector<const files::Entry*> wanted;
            for (const files::Entry& e : volume.files())
                if (!e.is_dir && e.size > 0 && e.size <= kCvLargestProgram && cv_program_name(e.path, lane_extensions)) wanted.push_back(&e);
            std::sort(wanted.begin(), wanted.end(), [](auto* a, auto* b) { return a->size < b->size; });   // the small ones first: the most programs
            std::uint64_t n = 0;
            for (const files::Entry* e : wanted) {
                if (programs.size() >= kCvMostPrograms) break;
                r.count(n++, wanted.size(), e->path);
                const stdfs::path target = unpacked / std::format("{:03}", programs.size()) / fs::from_text(e->path).filename();
                fs::make_dirs(target.parent_path());
                fs::write_file(target, volume.read(*e));
                programs.push_back(target);
            }
            r.count(wanted.size(), wanted.size());
        }
    }
    if (programs.empty()) throw NotConvertible("There are no programs in this file that CodeBreaker can read.");

    r.enter(State::Disassembling);
    std::uint64_t done = 0, converted = 0, built = 0, failed = 0;
    std::string left_out;
    cv_InnerReporter inner(r);
    for (const stdfs::path& program : programs) {
        r.count(done, programs.size(), fs::to_text(program.filename()));
        Plan plan = cv_plan(program);
        if (plan.route && plan.route->name != "container") {
            const stdfs::path target = unique_output_folder(work, fs::to_text(program.stem()));
            stdfs::create_directories(target);
            try {
                (void)inner.take_compiled();
                plan.route->run(inner, program, target);
                ++converted;
                const Compiled c = inner.take_compiled();
                if (c.state == Compiled::State::Built) ++built;
                if (c.state == Compiled::State::Failed) ++failed;
            } catch (const NotConvertible& e) {
                left_out += fs::to_text(program.filename()) + ": " + e.what() + "\n";
                std::error_code ec;
                stdfs::remove_all(target, ec);
            } catch (const Cancelled&) {
                throw;
            } catch (const std::exception& e) {
                left_out += fs::to_text(program.filename()) + ": " + e.what() + "\n";
                std::error_code ec;
                stdfs::remove_all(target, ec);
            }
        } else {
            left_out += fs::to_text(program.filename()) + ": CodeBreaker cannot convert this kind of file.\n";
        }
        r.count(++done, programs.size(), fs::to_text(program.filename()));
    }
    std::error_code ec;
    stdfs::remove_all(unpacked, ec);
    if (converted == 0) throw NotConvertible("None of the programs inside this image could be converted.\n" + left_out);
    if (!left_out.empty()) fs::write_text(work / "not_converted.txt", left_out);
    r.compiled({built > 0 ? Compiled::State::Built : failed > 0 ? Compiled::State::Failed : Compiled::State::NotTried, {},
                std::format("Of the {} programs converted, {} were built again from their source, {} failed to build, and for {} it was not attempted. A Windows program "
                            "that was built is in its folder's build folder.",
                            converted, built, failed, converted - built - failed)});
}

Route cv_container_route() {
    Route route;
    route.name = "container";
    route.stages = {State::Unpacking, State::Disassembling};
    route.weights = {{State::Unpacking, 20}, {State::Disassembling, 70}};
    route.run = cv_container_run;
    return route;
}

// ---- which route a file takes ----------------------------------------------------------------------------------------------------

// Whether a 32- or 64-bit Windows program was written in C++ (decompile/cpp_program: its run-time type information, its imports of the C++ runtime, a
// decorated name): the decompiler then writes it as C++ (decompile/cpp_l2, the C++17 back end's rules for native programs) whatever its size, and this says the
// same: both ask the one function. Without those it comes back as C.
bool cv_has_native_classes(const stdfs::path& input) {
    try {
        return decompile::cpp_program::written_in_cpp(formats::pe::Image::open(input));
    } catch (const std::exception&) {
        return false;
    }
}

// What a program was written in, and the back end that follows from it (formats/language.hpp). The C back end is the one that writes native
// programs; the C++17 back end writes a C++ program that has classes of its own (cv_has_native_classes); another language's is said plainly
// not to be wired yet. Empty when detection says nothing.
std::string cv_language_note(const stdfs::path& input) {
    try {
        const formats::language::Verdict verdict = formats::language::detect(input);
        if (verdict.primary() == nullptr) return {};
        const bool classes = cv_has_native_classes(input);
        const bool rust = verdict.primary()->language == "rust" && cv_is_pe64(input) && !formats::rust_places::find(formats::pe::Image::open(input)).empty();
        std::string note = formats::language::back_end(verdict, formats::language::Table::standard(),
                                                       [&](std::string_view id) { return id == "c" || (id == "cpp17" && classes) || (id == "rust" && rust); }).note;
        const std::string unwired = "back end for native programs is not wired yet, so it comes back as C.";
        if (note.find(unwired) != std::string::npos && verdict.primary()->language == "cpp")
            note = note.substr(0, note.find(": the ")) + ": it has no class of its own (no run-time type information to read one from), so it comes back as C.";
        return note;
    } catch (const std::exception&) {
        return {};
    }
}

// A part's plan for the file (base/part.hpp), the first there is.
std::optional<Plan> cv_claimed(const cb::convert::File& file, bool last) {
    for (const cb::parts::Part* part : parts()) {
        const auto claim = last ? part->claim_last : part->claim;
        if (claim == nullptr) continue;
        if (std::optional<Plan> plan = claim(file)) return plan;
    }
    return std::nullopt;
}

Plan cv_plan(const stdfs::path& input) {
    engine::register_all_lanes();
    Plan plan;
    std::vector<formats::detect::Detected> identified;
    try {
        identified = formats::detect::identify(input);
    } catch (const std::exception&) {   // unreadable: an ordinary "unknown"
    }
    if (!identified.empty()) plan.what = identified.front().format;
    const cb::convert::File file{input, "original", plan.what};
    if (std::optional<Plan> claimed = cv_claimed(file, false)) return std::move(*claimed);

    if (formats::dell_bios::find(input)) {   // (the BIOS and its option ROMs, and the program that writes them into the chip)
        plan.route = cv_container_route();
        return plan;
    }

    std::optional<formats::detect::Lane> lane;
    try {
        lane = formats::detect::kind(input);
    } catch (const std::exception&) {
    }
    if (lane) {
        plan.language = cv_language_note(input);
        if (plan.what.empty()) plan.what = std::string("Windows or DOS program (") + formats::detect::lane_name(*lane) + ")";
        switch (*lane) {
            case formats::detect::Lane::Pe: {
                Route route = cv_is_pe64(input) ? cv_pe64_route() : cv_mz_route(CvMz::Pe, "pe", cv_code_bytes(input) <= kCvWholeFileCode);
                if (cv_upx_packed(input)) {
                    plan.what += ", packed by UPX";
                    route = cv_upx_route(std::move(route));
                }
                plan.route = std::move(route);
                break;
            }
            case formats::detect::Lane::Ne: plan.route = cv_mz_route(CvMz::Ne, "ne"); break;
            case formats::detect::Lane::Le: plan.route = cv_mz_route(CvMz::Le, "le"); break;
            case formats::detect::Lane::Dos: plan.route = cv_mz_route(CvMz::Dos, "dos"); break;
        }
        return plan;
    }
    std::string machine;
    try {
        machine = cv_machine_of(input);
    } catch (const std::exception&) {
    }
    if (!machine.empty()) {
        if (plan.what.empty()) plan.what = "console program (" + machine + ")";
        plan.route = cv_machine_route(machine);
        return plan;
    }
    if (std::optional<Plan> claimed = cv_claimed(file, true)) return std::move(*claimed);
    // a container: a cabinet, or an image with volumes of files
    try {
        if (cv_is_cabinet(input)) {
            plan.route = cv_container_route();
            return plan;
        }
        if (!files::volumes(input).empty()) {
            if (plan.what.empty()) plan.what = "disc, disk image or archive";
            plan.route = cv_container_route();
            return plan;
        }
    } catch (const std::exception&) {
    }
    return plan;
}

// ---- translating source code through the hub ---------------------------------------------------------------------------------------------

namespace cap = cb::translate::capability;
namespace tf = cb::translate::translate_file;

// The sentence for a translation that did not come out right, by the verdict. The translation is never kept unless both programs were run and agreed.
[[noreturn]] void cv_translation_failed(const tf::Result& result, const std::string& from, const std::string& to) {
    switch (result.verdict) {
        case tf::Verdict::Refused:
            throw NotConvertible("CodeBreaker cannot translate this " + from + " program to " + to + " yet: " + result.detail);
        case tf::Verdict::BadInput:
            throw std::runtime_error("The " + from + " program itself does not build or run, so there is nothing to compare a translation with: " + result.detail);
        case tf::Verdict::CompileFailed:
            throw std::runtime_error("The " + to + " written for this program does not build, so it was not kept: " + result.detail);
        default:
            throw std::runtime_error("The " + to + " translation does not behave like the " + from + " program, so it was not kept. " + result.detail);
    }
}

// Reads the source file, translates it along `path` and proves the result; the files go into `work`. The stages are Opening, Translating, Checking.
Route cv_translate_route(const cap::Path& path, std::string from_name, std::string to_name) {
    Route route;
    route.name = "translate:" + path.from + ":" + path.to;
    route.stages = {State::Opening, State::Translating, State::Checking};
    route.weights = {{State::Opening, 2}, {State::Translating, 30}, {State::Checking, 55}};
    route.run = [path, from_name = std::move(from_name), to_name = std::move(to_name)](Reporter& r, const stdfs::path& input, const stdfs::path& work) {
        r.enter(State::Opening);
        if (fs::read_file(input).empty()) throw std::runtime_error("The file is empty.");   // (it must be readable before anything is started)
        r.count(1, 1, fs::to_text(input.filename()));

        r.enter(State::Translating);
        translate::translation_score::Environment environment{config::current(), {}};
        bool checking = false;
        environment.observer.translating = [&r](std::uint64_t done, std::uint64_t total, std::string_view what) {
            r.count(done, total, total > 0 ? std::format("{} of {} functions", done, total) : std::string(what));
        };
        environment.observer.checking = [&r, &checking](std::uint64_t done, std::uint64_t total, std::string_view what) {
            if (!checking) {
                checking = true;
                r.enter(State::Checking);
            }
            r.count(done, total, what.empty() ? std::format("{} of {} steps", done, total) : std::string(what));
        };
        const stdfs::path scratch = work / ".translate";
        const tf::Result result = tf::run(path, input, work, scratch, environment);
        std::error_code ec;
        stdfs::remove_all(scratch, ec);
        if (result.verdict != tf::Verdict::Agrees) cv_translation_failed(result, from_name, to_name);
        r.note(result.checked);
        r.compiled({Compiled::State::Built, {}, "The translation was compiled and run to check it. That copy was not kept: compile the source to have a program to run."});
    };
    return route;
}

// The plan for a source file the translator reads, when `target` is a translation (not "original").
Plan cv_plan_source(const cap::Language& language, const std::string& target) {
    Plan plan;
    plan.what = language.name + " source code";
    const std::vector<cap::Target> list = cap::targets_for_source(language.id);
    const cap::Target* t = cap::find_target(list, target);
    if (t == nullptr) {
        plan.refusal = "CodeBreaker does not know a language called \"" + target + "\".";
    } else if (!t->supported) {
        plan.refusal = t->reason + ".";
        if (t->id == "original") plan.refusal = "This is " + plan.what + " already, so there is nothing to turn back into source.";
        const std::string choices = cap::supported_names(list);
        plan.refusal += choices.empty() ? " CodeBreaker cannot translate " + plan.what + " yet."
                                        : " Choose one of the languages CodeBreaker can write from " + plan.what + ": " + choices + ".";
    } else {
        const cap::Path* path = cap::find_path(language.id, t->id);
        plan.route = cv_translate_route(*path, language.name, t->name);
        plan.folder_suffix = "_" + t->id;
    }
    return plan;
}

// The plan with a language asked for.
Plan cv_plan_for(const stdfs::path& input, const std::string& target) {
    const bool original = target.empty() || cv_lower(target) == "original";
    std::error_code ec;
    if (stdfs::is_directory(input, ec))
        if (std::optional<Plan> claimed = cv_claimed({input, target, {}}, false)) return std::move(*claimed);
    if (const cap::Language* language = cap::language_of_file(input)) return cv_plan_source(*language, original ? std::string("original") : target);
    Plan plan = cv_plan(input);
    if (original || !plan.route) return plan;   // (Original is today's behaviour; a file with no route is refused as before)
    const std::vector<cap::Target> list = targets_for(input);
    const cap::Target* t = cap::find_target(list, target);
    const std::string reason = t != nullptr && !t->supported ? t->reason : "Translating a decompiled program is not available yet";
    plan.route.reset();
    plan.refusal = reason + ". This program can be written back as its Original source.";
    return plan;
}

}  // namespace

std::vector<cap::Target> targets_for(const stdfs::path& file) {
    if (file.empty()) return cap::targets();   // (no file chosen yet)
    if (cap::language_of_file(file) != nullptr) return cap::targets_for_file(file);
    std::optional<formats::detect::Lane> lane;
    try {
        lane = formats::detect::kind(file);
    } catch (const std::exception&) {
    }
    return cap::targets_for_decompiled(lane ? "c" : "");   // (Windows and DOS programs are decompiled to C; the rest come back as assembly)
}

std::vector<std::string> program_extensions() {
    engine::register_all_lanes();
    std::vector<std::string> out = {".exe", ".dll", ".com", ".sys", ".vxd", ".drv", ".cpl", ".ocx", ".scr", ".386", ".xex", ".xbe", ".cab", ".zip", ".iso", ".img", ".bin"};
    for (const std::string& e : engine::lane_program_extensions())
        if (std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
    for (const std::string& e : cap::source_extensions())
        if (std::find(out.begin(), out.end(), e) == out.end()) out.push_back(e);
    return out;
}

std::string drop_hint() {
    std::string sources;
    for (const std::string& e : cap::source_extensions()) sources += (sources.empty() ? "" : " ") + e;
    return ".exe, .dll, ROMs, disc images, archives, source code (" + sources + ")";
}

Planner standard_planner(const std::string& target) {
    return [target](const stdfs::path& input) { return cv_plan_for(input, target); };
}

std::string platform_summary() {
    engine::register_all_lanes();
    return std::format("Windows \xC2\xB7 DOS \xC2\xB7 Xbox \xC2\xB7 {} consoles \xC2\xB7 Java \xC2\xB7 .NET", engine::registered_lanes().size());
}

}  // namespace cb::app::convert
