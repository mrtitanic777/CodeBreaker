// decompile/describe_flat.cpp -- the flat modules: PE (x86 and PowerPC), LE drivers, real-mode programs, NES cartridges
// (see describe.hpp).
// cb-unity: alone

#include <algorithm>
#include <array>
#include <map>

#include "analyze/conventions.hpp"
#include "core/fs.hpp"
#include "core/intmath.hpp"
#include "core/log.hpp"
#include "decompile/describe_internal.hpp"
#include "formats/pe_x64_arguments.hpp"
#include "formats/pe_x64_flow.hpp"
#include "formats/read.hpp"
#include "symbols/api_arguments.hpp"
#include "symbols/cpp_eh.hpp"
#include "symbols/demangle.hpp"

namespace cb::decompile::describe {

using namespace detail;

namespace {

constexpr std::string_view kPe = "describe32", kDos = "describe_dos";

std::filesystem::path native_path(const std::filesystem::path& p) {
    return std::filesystem::absolute(p).lexically_normal().make_preferred();
}

// name -> rva as the export directory gives it (a name met twice takes the later rva), in name order
std::map<std::string, std::uint32_t> exports_by_name(const formats::pe::Image& image) {
    std::map<std::string, std::uint32_t> out;
    for (const formats::pe::Export& e : image.exports())
        if (e.name && !e.name->empty()) out[*e.name] = e.rva;
    return out;
}

// the module's name with its extension cut ("KERNEL32.DLL" -> "KERNEL32"), then upper case
std::string stem_upper(std::string_view dll) {
    const std::size_t sep = dll.find_last_of("/\\"), dot = dll.rfind('.');
    if (dot != std::string_view::npos && (sep == std::string_view::npos || dot > sep)) {
        const std::size_t first = sep == std::string_view::npos ? 0 : sep + 1;
        // (a name of dots alone has no extension)
        if (dll.find_first_not_of('.', first) < dot) dll = dll.substr(0, dot);
    }
    return text::upper(dll);
}

// What a function of an x64 module reads as its caller left it, as an `args` line says it: `RCX:8,EDX:4,XMM2_Qa:8,s28:4`.
std::string x64_arguments_text(const formats::pe_x64_arguments::Arguments& a) {
    using formats::pe_x64_arguments::Convention;
    static constexpr std::array<std::string_view, 4> kC = {"CL", "CX", "ECX", "RCX"}, kD = {"DL", "DX", "EDX", "RDX"}, k8 = {"R8B", "R8W", "R8D", "R8"}, k9 = {"R9B", "R9W", "R9D", "R9"},
                                                     kDi = {"DIL", "DI", "EDI", "RDI"}, kSi = {"SIL", "SI", "ESI", "RSI"};
    static constexpr std::array<std::array<std::string_view, 4>, 6> kWindows = {kC, kD, k8, k9, {}, {}}, kSystemV = {kDi, kSi, kD, kC, k8, k9};
    const auto& names = a.convention == Convention::SystemV ? kSystemV : kWindows;
    const std::uint32_t in_registers = a.convention == Convention::SystemV ? 6 : 4;
    std::string out;
    const auto add = [&](const std::string& where, int bytes) { out += std::format("{}{}:{}", out.empty() ? "" : ",", where, bytes); };
    for (std::size_t k = 0; k < in_registers; ++k)
        if (const int n = a.integer[k]; n != 0) add(std::string(names[k][n == 1 ? 0 : n == 2 ? 1 : n == 4 ? 2 : 3]), n);
    for (std::size_t k = 0; k < a.floating.size(); ++k)   // (16 bytes are passed by their address: a whole register read holds a number all the same)
        if (const int n = a.floating[k]; n != 0) add(std::format("XMM{}_{}", k, n == 4 ? "Da" : "Qa"), n == 4 ? 4 : 8);
    for (const auto& [number, bytes] : a.stack) add(std::format("s{:x}", formats::pe_x64_arguments::first_on_stack(a.convention) + 8 * static_cast<std::int64_t>(number - in_registers)), bytes == 3 ? 4 : bytes > 4 ? 8 : bytes);
    return out;
}

// The argument registers a function of the System V convention is known not to read as its caller left them: `RDX,RCX,XMM0_Qa`. Empty where that is not known.
std::string x64_no_arguments_text(const formats::pe_x64_arguments::Arguments& a) {
    if (a.handed || a.own_convention) return {};
    const std::span<const std::string_view> names = formats::pe_x64_arguments::integer_registers(a.convention);
    std::string out;
    const auto add = [&](const std::string& where) { out += (out.empty() ? "" : ",") + where; };
    for (std::size_t k = 0; k < names.size(); ++k)
        if (a.integer[k] == 0 && (a.maybe_integer >> k & 1) == 0) add(std::string(names[k]));
    for (std::size_t k = 0; k < a.floating.size(); ++k)
        if (a.floating[k] == 0 && (a.maybe_floating >> k & 1) == 0) add(std::format("XMM{}_Qa", k));
    return out;
}

// A file of at least `size` zero bytes in `outdir`, for describing memory the file does not hold.
std::string zeros_file(const std::filesystem::path& outdir, std::int64_t size) {
    const std::filesystem::path path = outdir / "zeros.bin";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || static_cast<std::int64_t>(std::filesystem::file_size(path, ec)) < size)
        fs::write_file(path, Bytes(static_cast<std::size_t>(std::max<std::int64_t>(size, 1 << 20)), 0));
    return native_path(path).string();
}

// The pieces that destroy a function's objects (its exception table names them) and that work on the frame of the function they are part of:
// Visual C++ 2 and 4 call them from that function as well, where it ends. Read as functions of their own they take an EBP nobody gave them.
// (Not one that jumps to what is not among `functions`: the destructor there would be shown as a part of each function that has such an object.)
std::set<std::uint64_t> pieces_on_frame(const formats::pe::Image& image, std::span<const Va> functions) {
    std::set<std::uint64_t> pieces = symbols::cpp_eh::x86::cleanups(image);
    if (pieces.empty()) return pieces;
    const std::set<std::uint64_t> known(functions.begin(), functions.end());
    const std::map<std::uint64_t, std::uint64_t> jumps = symbols::cpp_eh::x86::destructors(image);
    std::erase_if(pieces, [&](std::uint64_t va) {
        if (const auto to = jumps.find(va); to != jumps.end() && !known.contains(to->second)) return true;
        const auto code = image.read_rva(va - image.header().image_base, 2);
        if (!code || code->size() < 2) return true;
        const std::uint8_t op = (*code)[0], modrm = (*code)[1];
        const bool on_frame = (modrm & 7) == 5 && ((modrm >> 6) == 1 || (modrm >> 6) == 2);   // ([ebp + n])
        return !(on_frame && (op == 0x8B || op == 0x8D || op == 0xFF || op == 0x83 || op == 0xF6));
    });
    return pieces;
}

std::int64_t get32(const Bytes& img, std::int64_t off) {
    std::int64_t v = 0;
    for (int k = 3; k >= 0; --k) v = (v << 8) | img[static_cast<std::size_t>(off) + k];
    return v;
}
void put32(Bytes& img, std::int64_t off, std::int64_t v) {
    for (int k = 0; k < 4; ++k) img[static_cast<std::size_t>(off) + k] = static_cast<std::uint8_t>((v >> (8 * k)) & 0xFF);
}

void write_lines(const std::filesystem::path& path, const std::vector<std::string>& lines) {
    std::string out;
    for (const std::string& l : lines) {
        out += l;
        out += '\n';
    }
    fs::write_text(path, out);
}

}  // namespace

// {va: name} -- an export's own name, else sub_<rva>. A name also used by an import of this module stays with the import
// (the call has to bind to it).
std::map<Va, std::string> function_names(const formats::pe::Image& image, std::span<const Va> functions, const std::set<std::string>& imported) {
    std::map<std::uint32_t, std::string> by_rva;
    for (const auto& [name, rva] : exports_by_name(image))
        if (text::is_identifier(name) && !imported.contains(name)) by_rva.try_emplace(rva, name);
    const Va base = static_cast<Va>(image.header().image_base);
    std::map<Va, std::string> out;
    for (Va va : functions) {
        const Va rva = va - base;
        const auto it = rva >= 0 && rva <= 0xFFFFFFFFLL ? by_rva.find(static_cast<std::uint32_t>(rva)) : by_rva.end();
        out[va] = it != by_rva.end() ? it->second : "sub_" + hex_upper(rva, 6);
    }
    return out;
}

// {address: linker name} for the functions a module exports under a name that is not a C name -- a C++ function's decorated
// name. In the C text such a function is sub_<address>; this is the symbol it must be linked as, and the demangler makes
// it a declaration.
std::map<Va, std::string> decorated_names(const formats::pe::Image& image) {
    std::map<Va, std::string> out;
    for (const auto& [name, rva] : exports_by_name(image))
        if (!text::is_identifier(name)) out.try_emplace(static_cast<Va>(image.header().image_base) + rva, name);
    return out;
}

// ---- a 64-bit module's imports, typed from the headers ------------------------------------------------------------------

namespace {

// A C type of the Win32 headers as the native program's <type> on x64 (pointers and handles 8 bytes, `long` 4: LLP64); nullopt
// for one this does not know (a structure passed by value, a TCHAR form), which leaves the whole prototype to the analysis.
std::optional<std::string> x64_type(std::string_view written) {
    // The SDK's annotations go first: every parenthesised group (`_Out_writes_bytes_(n)`'s argument), then the words that are
    // annotations (`_In_`, `_Out_opt_`, `__out_data_source`) or qualifiers -- none of them says anything of the size.
    std::string plain;
    int depth = 0;
    for (const char c : written) {
        if (c == '(') ++depth;
        else if (c == ')') depth = std::max(depth - 1, 0);
        else if (depth == 0) plain += c == '\t' || c == '\n' || c == '\r' ? ' ' : c;
    }
    std::vector<std::string> words;
    for (std::string_view word : text::split(plain, ' ')) {
        if (word.empty() || word == "const" || word == "CONST" || word == "FAR" || word == "far" || word == "NEAR" || word == "near" ||
            word == "volatile" || word == "__RPC_FAR" || word == "IN" || word == "OUT" || word == "OPTIONAL" || word == "UNALIGNED" ||
            word.starts_with("__") || (word.size() > 2 && word.front() == '_' && word.back() == '_'))
            continue;
        words.emplace_back(word);
    }
    // (the reader leaves a one-letter name such as CreateWindowEx's `int X` on its type: a last word that is not a type is dropped)
    if (words.size() > 1 && words.back().find('*') == std::string::npos && std::islower(static_cast<unsigned char>(words.front()[0])) != 0 &&
        words.back().size() == 1)
        words.pop_back();
    std::string t;
    for (const std::string& w : words) t += (t.empty() || w == "*" ? "" : " ") + w;
    if (const std::size_t star = t.find('*'); star != std::string::npos) {
        const std::string to(text::trim(std::string_view(t).substr(0, star)));
        if (to == "char" || to == "CHAR") return "*1i";
        if (to == "wchar_t" || to == "WCHAR") return "*2u";
        return "8p";
    }
    static const std::map<std::string, std::string, std::less<>> kSized = {
        {"char", "1i"}, {"CHAR", "1i"}, {"signed char", "1i"}, {"BYTE", "1u"}, {"UCHAR", "1u"}, {"BOOLEAN", "1u"}, {"unsigned char", "1u"},
        {"short", "2i"}, {"SHORT", "2i"}, {"WORD", "2u"}, {"USHORT", "2u"}, {"WCHAR", "2u"}, {"wchar_t", "2u"}, {"ATOM", "2u"}, {"LANGID", "2u"},
        {"unsigned short", "2u"},
        {"int", "4i"}, {"INT", "4i"}, {"long", "4i"}, {"LONG", "4i"}, {"BOOL", "4i"}, {"HRESULT", "4i"}, {"NTSTATUS", "4i"}, {"HFILE", "4i"},
        {"LSTATUS", "4i"}, {"INT32", "4i"}, {"DWORD", "4u"}, {"UINT", "4u"}, {"ULONG", "4u"}, {"unsigned", "4u"}, {"unsigned int", "4u"},
        {"unsigned long", "4u"}, {"COLORREF", "4u"}, {"LCID", "4u"}, {"UINT32", "4u"}, {"ACCESS_MASK", "4u"}, {"REGSAM", "4u"}, {"MMRESULT", "4u"},
        {"LONG_PTR", "8i"}, {"INT_PTR", "8i"}, {"SSIZE_T", "8i"}, {"LPARAM", "8i"}, {"LRESULT", "8i"}, {"LONGLONG", "8i"}, {"INT64", "8i"},
        {"__int64", "8i"}, {"ULONG_PTR", "8u"}, {"UINT_PTR", "8u"}, {"SIZE_T", "8u"}, {"WPARAM", "8u"}, {"DWORD_PTR", "8u"}, {"ULONGLONG", "8u"},
        {"UINT64", "8u"}, {"DWORD64", "8u"}, {"ULONG64", "8u"}, {"LONG64", "8i"}, {"ULONG32", "4u"}, {"LONG32", "4i"}, {"DWORDLONG", "8u"}, {"unsigned __int64", "8u"},
        {"float", "4f"}, {"FLOAT", "4f"}, {"double", "8f"}, {"DOUBLE", "8f"},
        {"LPSTR", "*1i"}, {"LPCSTR", "*1i"}, {"PSTR", "*1i"}, {"PCSTR", "*1i"}, {"LPWSTR", "*2u"}, {"LPCWSTR", "*2u"}, {"PWSTR", "*2u"}, {"PCWSTR", "*2u"},
        {"HANDLE", "8p"}, {"FARPROC", "8p"}, {"PROC", "8p"}};
    if (const auto it = kSized.find(t); it != kSized.end()) return it->second;
    const auto upper_after = [&t](std::size_t at) { return t.size() > at && std::isupper(static_cast<unsigned char>(t[at])) != 0; };
    const bool all_name = !t.empty() && std::ranges::all_of(t, [](char c) {
        return std::isupper(static_cast<unsigned char>(c)) != 0 || std::isdigit(static_cast<unsigned char>(c)) != 0 || c == '_';
    });
    if (all_name && t.find("TSTR") == std::string::npos) {
        if (t.starts_with("LP") && upper_after(2)) return "8p";   // LPVOID, LPRECT, LPSECURITY_ATTRIBUTES
        if (t.starts_with("P") && upper_after(1)) return "8p";    // PVOID, PHANDLE, PLARGE_INTEGER
        if (t.starts_with("H") && upper_after(1)) return "8p";    // HWND, HMODULE, HKEY, HGLOBAL (HRESULT and HFILE are above)
        if (t.ends_with("PROC")) return "8p";                     // WNDPROC, DLGPROC, TIMERPROC
    }
    return std::nullopt;
}

// The `P` line's result and arguments for a declaration, every type known; nullopt otherwise.
std::optional<std::string> x64_prototype(const std::optional<Declared>& declared) {
    if (!declared) return std::nullopt;
    std::string result = "void";
    const std::string_view returns = text::trim(declared->returns);
    if (returns != "void" && returns != "VOID") {
        const auto r = x64_type(returns);
        if (!r) return std::nullopt;
        result = *r;
    }
    std::string args;
    for (const auto& [type, name] : declared->parameters) {
        const auto a = x64_type(type);
        if (!a) return std::nullopt;
        if (!args.empty()) args += ',';
        args += *a;
        if (text::is_identifier(name)) args += ":" + name;
    }
    if (declared->varargs) args += args.empty() ? "..." : ",...";
    return result + "\t" + (args.empty() ? "void" : args);
}

}  // namespace

std::optional<std::string> x64_prototype_of_decorated(std::string_view decorated) {
    const std::optional<symbols::demangle::Declaration> d = symbols::demangle::parse64(decorated);
    if (!d || d->kind != symbols::demangle::Kind::Function) return std::nullopt;
    // (a free function outside the C++ library: operator new and delete, the runtime's own. The library's members and functions are written
    // as the library's calls by the native C++ route (config/symbols/std_calls.txt), which reads them as the analysis left them: typed
    // here, std::string's growth in strings_x64_Od's main no longer came back as C++)
    if (!d->owner.empty() || d->name.starts_with("std::")) return std::nullopt;
    // C++'s types as the headers' C writes them: a reference is a pointer, `bool` a byte, __int64 the header's name for it (the
    // header reader drops every `__` word as an annotation)
    const auto as_c = [](std::string t) {
        t = text::replace_all(text::replace_all(t, "&", "*"), "unsigned __int64", "ULONGLONG");
        t = text::replace_all(t, "__int64", "LONGLONG");
        return text::trim(t) == "bool" ? std::string("unsigned char") : t;
    };
    Declared declared;
    declared.returns = d->returns.empty() ? "void" : as_c(d->returns);
    if (!d->access.empty() && !d->is_static) declared.parameters.push_back({"void *", "this"});   // (a method's object, in RCX)
    for (const std::string& p : d->parameters) {
        if (p == "...") declared.varargs = true;
        else declared.parameters.push_back({as_c(p), ""});
    }
    return x64_prototype(declared);
}

bool caller_cleans(std::string_view name) {
    if (!name.starts_with('?')) return false;
    const std::optional<symbols::demangle::Declaration> d = symbols::demangle::parse(name);
    return d && d->kind == symbols::demangle::Kind::Function && d->convention == "__cdecl";
}

// Write the description of a PE module for the native program: its processor, where its bytes sit in memory, and the facts
// about `functions` (addresses) and its imports.
PeDescription describe32(const std::filesystem::path& module, const formats::pe::Image& image, std::span<const Va> functions,
                         const std::filesystem::path& outdir, Knowledge& knowledge, const PowerPcFacts* ppc, bool fold_pieces) {
    const formats::pe::Header& header = image.header();
    const std::optional<std::string_view> arch = language_of_machine(header.machine);
    if (!arch) throw UnsupportedError(kPe, 0, std::format("{}: no language for machine type {:#x}", module.filename().string(), header.machine));
    const bool x86 = arch->starts_with("x86:");
    // A 64-bit module has one calling convention (the callee pops nothing; the arguments are in RCX, RDX, R8, R9, then the stack) and the
    // analyses below read 32-bit code, so it takes none of them: its functions are named by its exports, its imports by their names.
    const bool x64 = header.machine == formats::pe::kMachineX64;
    PeDescription out;
    out.path = outdir / "description.txt";
    const std::set<std::string> imported = x86 && !x64 ? knowledge.imported_names(module) : std::set<std::string>{};
    if (x64) {
        out.names = function_names(image, functions, imported);
    } else if (x86) {
        out.names = function_names(image, functions, imported);
        // A function in a virtual table reads as its class and slot (MainWindow__vf_3), not sub_<address>; only the sub_ defaults
        // are replaced, so an export keeps its own name. Isolated: a module whose class analysis fails keeps the sub_ names.
        try {
            const std::map<Va, std::string> methods = knowledge.class_method_names(module);
            if (!methods.empty())
                for (auto& [va, name] : out.names)
                    if (name.starts_with("sub_"))
                        if (const auto it = methods.find(va); it != methods.end()) name = it->second;
        } catch (const std::exception& e) {
            log::warn(std::format("describe32: {}: class names not found ({}); methods are named sub_<address>", module.filename().string(), e.what()));
        }
        // A name the namer recovered (Sexy::Widget::Draw) takes the place of a default -- sub_<address>, or a table slot's <Class>__vf_<n> -- as
        // <Class>__<method> (Widget__Draw): a C name the decompiler can print, which the C++ writer reads back as the class's method.
        std::set<std::string> taken;
        for (const auto& [va, name] : out.names) taken.insert(name);
        const auto is_stub = [&](Va va) {   // (`jmp [import]`: a call of it is a call of the import)
            const auto code = image.read_rva(static_cast<std::uint32_t>(va - static_cast<Va>(header.image_base)), 2);
            return code && (*code)[0] == 0xFF && (*code)[1] == 0x25;
        };
        for (const auto& [va, given] : knowledge.recovered_names(module)) {
            const auto at = out.names.find(va);
            if (at == out.names.end() || !(at->second.starts_with("sub_") || at->second.find("__vf_") != std::string::npos)) continue;
            std::vector<std::string> parts;
            for (std::string_view p : text::split(given, "::")) parts.emplace_back(p);
            if (parts.empty()) continue;
            std::string name = parts.size() >= 2 ? parts[parts.size() - 2] + "__" + parts.back() : parts.back();
            name = text::sanitize_identifier(name);
            if (name.empty()) continue;
            // (an overload, or the same name twice; or an import's: DIGSIG of Windows NT 4 has a CreateFileA of its own that calls KERNEL32's, and called itself)
            if (taken.contains(name) || (imported.contains(name) && !is_stub(va))) name += "_" + hx(va - static_cast<Va>(header.image_base));
            if (taken.contains(name)) continue;
            taken.erase(at->second);
            taken.insert(name);
            at->second = std::move(name);
        }
    } else {   // PowerPC: what run-time type information names
        for (Va va : functions) {
            const auto own = ppc ? ppc->names.find(va) : std::map<Va, std::string>::const_iterator{};
            out.names[va] = ppc && own != ppc->names.end() ? own->second : "sub_" + hex_upper(va, 8);
        }
    }
    std::vector<std::string> lines;
    std::set<std::uint64_t> frame_pieces;
    lines.push_back("arch\t" + std::string(*arch));
    const std::string mpath = native_path(module).string();
    if (!x86) {
        // PowerPC: the image says where its bytes sit, which stubs are imports, and which register save/restore runs are part
        // of their callers (formats/powerpc_image)
        if (ppc) {
            for (const PowerPcFacts::Span& span : ppc->spans)
                lines.push_back(std::format("bytes\t{}\t{}\t{}\t{}", hx(span.va), mpath, hx(static_cast<Va>(span.file_offset)), hx(static_cast<Va>(span.length))));
            for (const auto& [va, name] : ppc->imports) lines.push_back(std::format("X\t{}\t{}\t-1", hx(va), name));
            for (const auto& [va, name] : ppc->inlined) lines.push_back(std::format("F\t{}\t{}\t-1\tinline", hx(va), name));
        }
    } else {
        const Va image_base = static_cast<Va>(header.image_base);
        for (const formats::pe::Section& sec : image.sections()) {
            const Va vsize = static_cast<Va>(formats::section_bytes(sec.virtual_size)), rawsize = sec.raw_size;
            const Va size = std::min(rawsize, vsize ? vsize : rawsize);
            if (size && sec.raw_ptr)
                lines.push_back(std::format("bytes\t{}\t{}\t{}\t{}", hx(image_base + sec.virtual_address), mpath, hx(sec.raw_ptr), hx(size)));
            // The part of a section the file does not hold (.bss; a section's tail past its raw size) is zeros when the module
            // is loaded: described as such, its globals are the image's, and their sizes reach the C (undescribed, every one
            // was declared 4 bytes: setup32's `dec word ptr [40e36c]` stored over the word beside it).
            if (vsize > size)
                lines.push_back(std::format("bytes\t{}\t{}\t0\t{}", hx(image_base + sec.virtual_address + size), zeros_file(outdir, vsize - size), hx(vsize - size)));
        }
        // Control Flow Guard's slots: a call through the dispatch slot is a call of what RAX holds (decompiler.cc, unguardCalls)
        if (const std::optional<formats::pe::GuardCf> g = image.guard_cf())
            lines.push_back(std::format("cfg\t{}\t{}", hx(g->check_slot_va), hx(g->dispatch_slot_va)));
        if (x86 && !x64 && fold_pieces) frame_pieces = pieces_on_frame(image, functions);
    }
    // Functions that take an argument in ECX and nothing else in a register: a C++ member function's object. Read from the code
    // (ECX is used before anything is put in it), and said to the decompiler, which otherwise shows the object as a variable
    // nobody set -- in the function and, worse, not passed at all by its callers.
    Knowledge::Conventions conventions;
    std::map<Va, std::int64_t> jumps_to_registers;   // a jump to such a function of the kernel -> its bytes of arguments on the stack
    if (x86 && !x64) {
        try {
            conventions = knowledge.conventions(module);
        } catch (const std::exception& e) {   // isolation boundary: the analysis of one module
            // (said, not swallowed: without it no function takes ECX or EDX, and every C++ method of the module loses it --
            // msjava.dll's analysis stopped on a function of padding alone, and 116 of its functions passed EnterCriticalSection
            // garbage)
            log::warn(std::format("describe32: {}: calling conventions not found ({}); no function takes ECX or EDX",
                                  module.filename().string(), e.what()));
            conventions = {};
        }
        // (a destructor that only clean-up pieces jump to: they put its object in ECX)
        if (!x64 && fold_pieces)
            for (const auto& [piece, destructor] : symbols::cpp_eh::x86::destructors(image)) {
                conventions.thiscall.insert(static_cast<Va>(destructor));
                conventions.fastcall.erase(static_cast<Va>(destructor));
            }
        // (`jmp [HAL!KfLowerIrql]`: what it goes on to takes its arguments in ECX and EDX, so it does)
        std::map<std::uint32_t, std::uint32_t> in_registers;   // the slot of such an import -> the bytes of its arguments
        for (const formats::pe::Import& imp : image.imports())
            if (const auto bytes = symbols::api_arguments::register_bytes(imp.dll, imp.name)) in_registers.emplace(static_cast<std::uint32_t>(imp.slot_va), *bytes);
        for (const Va va : functions) {
            if (in_registers.empty()) break;
            const auto code = image.read_rva(static_cast<std::uint64_t>(va) - image.header().image_base, 6);
            if (!code || code->size() < 6 || (*code)[0] != 0xFF || (*code)[1] != 0x25) continue;
            const auto to = in_registers.find((*code)[2] | (*code)[3] << 8 | (*code)[4] << 16 | static_cast<std::uint32_t>((*code)[5]) << 24);
            if (to == in_registers.end()) continue;
            (to->second > 4 ? conventions.fastcall : conventions.thiscall).insert(va);
            jumps_to_registers[va] = to->second > 8 ? to->second - 8 : 0;
        }
    }
    for (Va va : functions)
        if (conventions.thiscall.contains(va)) out.in_ecx.insert(out.names.at(va));
    // What each function of an x64 module is seen to read as its caller left it: a call that hands on the caller's own argument, or one the analysis of the
    // caller takes for a leftover, passes it all the same.
    std::map<std::uint32_t, formats::pe_x64_arguments::Arguments> arguments;
    bool unix_program = false;   // (one with functions of the System V convention)
    if (x64) {
        std::set<std::uint32_t> rvas;
        for (const Va va : functions) rvas.insert(static_cast<std::uint32_t>(va - static_cast<Va>(header.image_base)));
        arguments = formats::pe_x64_arguments::read(image, rvas);
        unix_program = std::ranges::any_of(arguments, [](const auto& a) { return a.second.convention == formats::pe_x64_arguments::Convention::SystemV; });
        for (const auto& [jump, entries] : formats::pe_x64_flow::tables(image, rvas))
            lines.push_back(std::format("table\t{}\t{}", hx(static_cast<Va>(header.image_base) + static_cast<Va>(jump)), entries.size()));
    }
    std::map<Va, std::size_t> line_of;   // a function -> the line that says what it is
    for (Va va : functions) {
        if (frame_pieces.contains(static_cast<std::uint64_t>(va))) {   // (a part of the function that calls it: shown there)
            lines.push_back(std::format("F\t{}\t{}\t-1\tinline", hx(va), out.names.at(va)));
            continue;
        }
        std::optional<std::int64_t> pop;
        if (x86 && !x64) pop = knowledge.pe_function_pop(module, static_cast<std::uint32_t>(va - static_cast<Va>(header.image_base)));
        if (const auto jump = jumps_to_registers.find(va); jump != jumps_to_registers.end()) pop = jump->second;
        // (one that never returns has no `ret` to read: what its own code reads is what it is given. MPREXE's loop for its threads takes its object in
        // ECX, and with nothing said its caller passed none)
        if (x86 && !x64 && !pop && (conventions.thiscall.contains(va) || conventions.fastcall.contains(va)))
            pop = conventions.slot_args.contains(va) ? conventions.slot_args.at(va) * 4 : 0;
        std::string regs_convention;   // (`__regs:eax,edi`, and `/N` stack words when its callers clean up and its code reads N)
        if (const auto r = conventions.registers.find(va); r != conventions.registers.end() && pop) {
            regs_convention = "\t__regs:";
            for (std::size_t i = 0; i < r->second.size(); ++i) regs_convention += (i ? "," : "") + r->second[i];
            if (*pop == 0) {
                const auto a = conventions.cdecl_args.find(va);
                regs_convention += "/" + std::to_string(a != conventions.cdecl_args.end() ? a->second : 0);
            }
        }
        const auto read = arguments.find(static_cast<std::uint32_t>(va - static_cast<Va>(header.image_base)));
        const bool system_v = read != arguments.end() && read->second.convention == formats::pe_x64_arguments::Convention::SystemV;
        const char* convention = system_v ? (read->second.pair ? "\t__sysvpair" : "\t__sysv") : !regs_convention.empty() ? regs_convention.c_str() : conventions.thiscall.contains(va) && pop ? "\t__thiscall" : conventions.fastcall.contains(va) && pop ? "\t__fastcall" : conventions.keeps_eax.contains(va) && pop ? "\t__keepseax" : "";
        // (a float result, `4f` or `8f`: in ST0 -- its callers read the x87 stack after the call, not EAX)
        line_of[va] = lines.size();
        const auto flt = conventions.floats.find(va);
        // (`8`: in EDX and EAX)
        const std::string result = flt != conventions.floats.end() && pop ? std::format("{}\t{}f", *convention ? "" : "\t", flt->second)
                                   : conventions.wide.contains(va) && pop ? std::format("{}\t8", *convention ? "" : "\t") : "";
        lines.push_back(std::format("F\t{}\t{}\t{}{}{}", hx(va), out.names.at(va), pop ? *pop : -1, convention, result));
        if ((conventions.results_kept.contains(va) && !conventions.keeps_eax.contains(va)) || (read != arguments.end() && read->second.result_read)) lines.push_back("resultread\t" + hx(va));
        if ((conventions.no_result.contains(va) && !conventions.keeps_eax.contains(va)) || (read != arguments.end() && read->second.no_result)) lines.push_back("noresult\t" + hx(va));
        if (read != arguments.end() && read->second.float_result != 0) lines.push_back(std::format("floatresult\t{}\t{}", hx(va), read->second.float_result));
        // (one that takes any number of arguments, as `printf`: the named ones, each a register whole, and each call's own after them)
        const bool variadic = read != arguments.end() && read->second.variadic && read->second.named != 0;
        if (read != arguments.end() && !read->second.none() && !variadic) lines.push_back("args\t" + hx(va) + "\t" + x64_arguments_text(read->second));
        // (the registers that hold none: what the decompiler takes for an argument in one of them is a variable with no value yet)
        if (const std::string none = unix_program && read != arguments.end() && !variadic ? x64_no_arguments_text(read->second) : ""; !none.empty()) lines.push_back("noargs\t" + hx(va) + "\t" + none);
        if (variadic) {
            std::string named;
            for (int k = 1; k <= read->second.named; ++k) named += std::format("8:param_{},", k);
            lines.push_back(std::format("P\t{}\t-\t{}...{}", hx(va), named, read->second.returns ? "" : "\tnoreturn"));
        } else if (read != arguments.end() && !read->second.returns) lines.push_back("P\t" + hx(va) + "\t-\t-\tnoreturn");   // (its caller's path ends at the call)
        if (system_v)
            for (const std::uint32_t at : read->second.pair_calls)
                lines.push_back(std::format("O\t{}\t{}\t-1\t__sysvpair", hx(static_cast<Va>(header.image_base) + static_cast<Va>(at)), hx(va)));
        // (a register it reads that nobody gives it, where any value does: 0, for this function)
        if (const auto any = conventions.any_value.find(va); any != conventions.any_value.end())
            for (const std::string& reg : any->second) lines.push_back(std::format("regat\t{}\t{}\t0", hx(va), text::upper(reg)));
        // (a function its callers clean up after: as many arguments as its code reads, said -- counted at each call from what the caller
        // removes after it, a caller that cleans up late (`push eax / call f / test eax, eax / pop ecx`) called it with none)
        if (const auto args = conventions.cdecl_args.find(va); args != conventions.cdecl_args.end() && pop && *pop == 0 && !*convention) {
            std::string sizes;
            for (std::int64_t i = 0; i < args->second; ++i) sizes += i ? ",4" : "4";
            lines.push_back(std::format("P\t{}\t{}\t{}", hx(va), flt != conventions.floats.end() ? std::to_string(flt->second) + "f" : conventions.wide.contains(va) ? "8i" : conventions.word_results.contains(va) ? "2" : "-", sizes));
        }
    }
    // An import by number is called by its real name when the module that exports it (or that module's definition file) gives
    // it one that is a C name nothing else here already has; how many bytes of arguments it takes is read from the export with
    // that number.
    std::map<std::string, std::optional<std::pair<std::string, std::int64_t>>> taken;   // name -> who has it (lookup only)
    if (x86) {
        for (const std::string& k : imported) taken[k] = std::nullopt;
        for (Va va : functions) taken[out.names.at(va)] = std::nullopt;
    }
    std::vector<formats::pe::Import> imports;
    if (x86) imports = image.imports();
    std::stable_sort(imports.begin(), imports.end(), [](const auto& a, const auto& b) { return a.slot_va < b.slot_va; });
    std::map<std::uint32_t, std::string> at_slot;   // the import's C name
    std::map<std::uint32_t, std::int64_t> pop_at_slot;
    for (const formats::pe::Import& imp : imports) {
        const std::string stem = stem_upper(imp.dll);
        const std::string& name = imp.name;
        const std::string slot = hx(static_cast<Va>(imp.slot_va));
        if (name.empty() || name.starts_with("#")) {
            const std::int64_t number = (!name.empty() && is_dec_lit(std::string_view(name).substr(1))) ? text::parse_int<std::int64_t>(std::string_view(name).substr(1)).value_or(0) : 0;
            const std::optional<std::string> real = knowledge.import_name(stem, static_cast<std::uint32_t>(number));
            bool take = false;
            if (real && !real->empty()) {
                const std::pair<std::string, std::int64_t> want{stem, number};
                if (!taken.contains(*real)) taken[*real] = want;
                take = taken[*real] && *taken[*real] == want;
            }
            if (take) {
                std::optional<std::int64_t> pop = x64 ? std::nullopt : knowledge.declared_argument_bytes(*real);
                if (!pop && !x64) pop = knowledge.win32_argument_bytes(stem, name);
                lines.push_back(std::format("I\t{}\t{}\t{}", slot, *real, pop ? *pop : -1));
                out.by_number[*real] = {stem, number, pop};
                at_slot[static_cast<std::uint32_t>(imp.slot_va)] = out.placed.emplace_back(*real);
                if (pop) pop_at_slot[static_cast<std::uint32_t>(imp.slot_va)] = *pop;
            } else {
                // no name for it -- but the module that exports it still says how many bytes of arguments it removes, and without
                // that the call is recovered with none
                const std::optional<std::int64_t> pop = !name.empty() && !x64 ? knowledge.win32_argument_bytes(stem, name) : std::nullopt;
                const std::string shown = name.empty() ? "0" : name.substr(1);
                const std::string id = text::sanitize_identifier(stem + "_ord_" + shown);
                lines.push_back(std::format("I\t{}\t{}\t{}", slot, id, pop ? *pop : -1));
                out.by_number[id] = {stem, number, pop};
                at_slot[static_cast<std::uint32_t>(imp.slot_va)] = out.placed.emplace_back(id);
                if (pop) pop_at_slot[static_cast<std::uint32_t>(imp.slot_va)] = *pop;
            }
            continue;
        }
        std::optional<std::int64_t> pop = x86 && !x64 ? knowledge.win32_argument_bytes(stem, name) : std::nullopt;
        if (!pop && x86 && !x64 && caller_cleans(name)) pop = 0;   // (of a library that is not at hand)
        const std::string c_name = text::sanitize_identifier(name);
        if (pop && c_name != name) out.renamed[c_name] = *pop;
        at_slot[static_cast<std::uint32_t>(imp.slot_va)] = out.placed.emplace_back(c_name);
        // (a function of the NT kernel that takes its arguments in registers: InterlockedExchange was called with none)
        const auto registers = x86 && !x64 ? symbols::api_arguments::register_bytes(imp.dll, name) : std::nullopt;
        if (registers) pop = *registers > 8 ? *registers - 8 : 0;
        else if (pop) pop_at_slot[static_cast<std::uint32_t>(imp.slot_va)] = *pop;
        lines.push_back(std::format("I\t{}\t{}\t{}{}", slot, c_name, pop ? *pop : -1, !registers ? "" : *registers > 4 ? "\t__fastcall" : "\t__thiscall"));
        if (x86 && !x64 && pop == 0)   // (floor: its result is on the coprocessor's stack)
            if (const auto fractions = analyze::conventions::float_library(name)) lines.push_back(std::format("P\t{}\t{}", slot, *fractions));
        if (const std::int64_t bytes = registers ? *registers : pop.value_or(0); x86 && !x64 && bytes > 0 && analyze::conventions::gives_eight_bytes(name)) {   // (in EDX and EAX)
            std::string sizes = "4";
            for (std::int64_t k = 4; k < bytes; k += 4) sizes += ",4";
            lines.push_back(std::format("P\t{}\t8i\t{}", slot, sizes));
        }
        // x64: the arguments are not counted by a `ret N`; the header's declaration gives them, and their types (keyed by the slot)
        if (x64)
            if (const auto prototype = x64_prototype(knowledge.declared(name))) lines.push_back(std::format("P\t{}\t{}", slot, *prototype));
    }
    if (x86 && !x64)
        for (const Va va : functions) {
            const auto code = image.read_rva(static_cast<std::uint32_t>(va - static_cast<Va>(header.image_base)), 6);
            if (!code || (*code)[0] != 0xFF || (*code)[1] != 0x25) continue;
            const auto to = at_slot.find((*code)[2] | (*code)[3] << 8 | (*code)[4] << 16 | static_cast<std::uint32_t>((*code)[5]) << 24);
            if (to == at_slot.end()) continue;
            out.stubs[out.names.at(va)] = to->second;
            if (const auto fractions = x86 && !x64 ? analyze::conventions::float_library(to->second) : std::nullopt) lines.push_back(std::format("P\t{}\t{}", hx(va), *fractions));
            // (`jmp [WSOCK32!#115]` takes off what WSAStartup does: not said, where the stack was after the call was not known, and every call after it
            // whose caller cleans up was written without its arguments -- IPXROUTE's `put_msg();`)
            const auto pop = pop_at_slot.find(to->first);
            const auto line = line_of.find(va);
            if (pop == pop_at_slot.end() || line == line_of.end()) continue;
            const std::string unknown = std::format("F\t{}\t{}\t-1", hx(va), out.names.at(va));
            if (lines[line->second] == unknown) lines[line->second] = unknown.substr(0, unknown.size() - 2) + std::to_string(pop->second);
        }
    // The calls through a pointer whose arguments the function's own stack gives: guessed by the decompiler, a method that takes the address of a local last
    // was called without it, and the local read after it was another (SHELL32's 7FDC4872)
    // (One that is handed an object in ECX as well has no model here, and is left to the decompiler -- but for the C++ writer, which knows the object by its
    // table and lacks an argument where a call before it was given it. Not a count that is a guess: `printf("%d %d", a->legs(), a->speed())` pushes the
    // speed before it calls `legs`, which takes none)
    // (A count that is sure is said in C too, whether or not ECX holds the object: without it all that is read by ESP after the call is off by what the call
    // removed, and Pinball's FlipperRebounderControl1 took its return address for an argument.)
    // (In C a method whose object is surely in ECX is called as one, `(**(code_thiscall **)(*self + 0x18))(self)`: without it the method had whatever was in the
    // register. Task Manager of Windows NT 4.0 stopped at its first page.)
    // (And a call that has its first two arguments in ECX and EDX, `(**(code_fastcall **)(HalDispatchTable + 0x14))(disk,size,0x55,&found)`: the C handed the
    // HAL neither the disk nor its sector size, and Windows NT 4.0 stopped as it started.)
    for (const auto& [site, call] : conventions.pointer_calls)
        if ((call.method || call.registers != 0) && !fold_pieces && !x64)
            lines.push_back(std::format("O\t{}\t{}\t{}\t{}", hx(site), hx(call.function), call.guessed ? -1 : call.bytes, call.registers == 2 ? "__fastcall" : "__thiscall"));
        else if ((!call.object || !call.guessed) && call.bytes >= 0) lines.push_back(std::format("O\t{}\t{}\t{}\t{}", hx(site), hx(call.function), call.bytes, call.caller_removes ? "__cdecl" : "__stdcall"));
    for (const auto& [site, targets] : conventions.unchecked_tables) {
        std::string joined;
        for (const Va to : targets) joined += (joined.empty() ? "" : ",") + hx(to);
        lines.push_back(std::format("J\t{}\t{}", hx(site), joined));
    }
    // (not for the C++ writer, which follows the pushes itself: with some calls counted and others not, it gave a printf one value too many)
    if (!x64 && !fold_pieces)
        for (const auto& [site, call] : conventions.counted_calls) lines.push_back(std::format("O\t{}\t{}\t{}\t__cdecl", hx(site), hx(call.function), call.bytes));
    write_lines(out.path, lines);
    return out;
}

// ---- Virtual device drivers (LE) ---------------------------------------------------------------------------------------

// Describe one LE image to the decompiler.
//
// A driver's objects are relocatable, so each is given an address of its own and the fix-ups the loader would apply are
// applied: a 32-bit reference to another place in the image gets that place's address. Ring-0 code calls the system and other
// drivers with `int 20h` followed by a service number -- six bytes the loader rewrites into a call; they are rewritten here into
// a call through a pointer that stands for that service, so the decompiler sees a named call instead of an interrupt and four
// bytes of nonsense.
LeDescription describe_le(const formats::le::Module& module, std::string_view name, const std::filesystem::path& outdir, Knowledge& knowledge) {
    std::map<std::int64_t, Bytes> images;
    for (const formats::le::Object& o : module.objects()) {
        Bytes b = module.object_data(o);
        if (b.size() < o.vsize) b.resize(o.vsize, 0);
        images[o.index] = std::move(b);
    }
    std::set<std::int64_t> execs;
    for (const formats::le::Object& o : module.objects())
        if (o.executable()) execs.insert(o.index);
    std::set<Va> starts;
    std::vector<std::pair<formats::le::Place, formats::le::Fixup>> fixups;
    std::string unrelocated;
    try {
        fixups = module.fixups();
    } catch (const FormatError& e) {   // a damaged fix-up table: the objects are described as the file holds them, and the description says so
        fixups.clear();
        unrelocated = std::format("the fix-up table is damaged ({}); the code is described as the file holds it, unrelocated", e.what());
        log::warn(std::format("describe_le: {}: {}", name, unrelocated));
    }
    for (const auto& [place, fixup] : fixups) {
        const auto it = images.find(place.object);
        if (it == images.end()) continue;
        Bytes& img = it->second;
        if (place.offset < 0 || place.offset + 4 > static_cast<std::int64_t>(img.size())) continue;
        const auto* fx = std::get_if<formats::le::InternalFixup>(&fixup);
        if (!fx || !fx->target || !images.count(fx->object)) continue;
        const Va target = le_address(fx->object, *fx->target);
        if (fx->source_type == 7) {   // 32-bit offset
            put32(img, place.offset, target & 0xFFFFFFFF);
        } else if (fx->source_type == 8) {   // 32-bit self-relative (a call or jump)
            put32(img, place.offset, (target - (le_address(place.object, place.offset) + 4)) & 0xFFFFFFFF);
            if (execs.count(fx->object)) starts.insert(target);
        }
    }
    // service calls: CD 20 <service:16> <device:16>
    std::map<std::pair<std::int64_t, std::int64_t>, Va> services;
    std::vector<std::pair<std::int64_t, std::int64_t>> order;
    for (const std::int64_t obj : execs) {
        Bytes& img = images[obj];
        std::size_t i = 0;
        for (;;) {
            while (i + 6 <= img.size() && !(img[i] == 0xCD && img[i + 1] == 0x20)) ++i;
            if (i + 6 > img.size()) break;
            const std::int64_t svc = word_at(img, static_cast<std::int64_t>(i) + 2), dev = word_at(img, static_cast<std::int64_t>(i) + 4);
            if (0 < dev && dev < 0x600 && (svc & 0x7FFF) < 0x400) {
                const auto key = std::make_pair(dev, svc & 0x7FFF);
                if (!services.count(key)) {
                    services[key] = kLeSlots + 4 * static_cast<Va>(order.size());
                    order.push_back(key);
                }
                img[i] = 0xFF;
                img[i + 1] = (svc & 0x8000) ? 0x25 : 0x15;   // jmp / call [slot]
                put32(img, static_cast<std::int64_t>(i) + 2, services[key]);
                i += 6;
            } else {
                i += 2;
            }
        }
    }
    // where functions start: the control procedure, self-relative targets, agreed near calls
    std::optional<formats::le::Ddb> ddb;
    try {
        ddb = module.ddb();
    } catch (const FormatError&) {   // a damaged descriptor: no control procedure to start from
        ddb = std::nullopt;
    }
    if (ddb) {
        const auto it = images.find(ddb->object);
        const std::int64_t at = ddb->rva + 4 + 20;
        if (it != images.end() && at + 4 <= static_cast<std::int64_t>(it->second.size())) {
            const std::int64_t cp = get32(it->second, at);
            bool in_exec = false;
            for (const std::int64_t o : execs)
                if (le_address(o, 0) <= cp && cp < le_address(o, static_cast<std::int64_t>(images[o].size()))) in_exec = true;
            if (in_exec) starts.insert(cp);
        }
    }
    for (const std::int64_t obj : execs) {
        const Bytes& img = images[obj];
        std::map<std::int64_t, std::set<std::int64_t>> sites;
        for (std::int64_t i = 0; i < static_cast<std::int64_t>(img.size()) - 4; ++i) {
            if (img[static_cast<std::size_t>(i)] == 0xE8) {
                const std::int64_t rel = static_cast<std::int32_t>(static_cast<std::uint32_t>(get32(img, i + 1)));
                const std::int64_t t = i + 5 + rel;
                if (0 <= t && t < static_cast<std::int64_t>(img.size())) sites[t].insert(i);
            }
        }
        for (const auto& [target, from] : sites)
            if (from.size() >= 2) starts.insert(le_address(obj, target));
    }
    const std::filesystem::path blob = native_path(outdir / "image_le.bin");
    std::vector<std::string> lines;
    lines.push_back("arch\t" + std::string(kArchLe));
    Bytes blob_bytes;
    for (const auto& [obj, img] : images) {
        if (img.empty()) continue;
        lines.push_back(std::format("bytes\t{}\t{}\t{}\t{}", hx(le_address(obj, 0)), blob.string(), hx(static_cast<Va>(blob_bytes.size())), hx(static_cast<Va>(img.size()))));
        append(blob_bytes, img);
    }
    fs::write_file(blob, blob_bytes);
    LeDescription d;
    d.path = outdir / "description.txt";
    for (const Va va : starts)
        d.names[va] = std::format("sub_{}_{}", floor_div<Va>(va - kLeBase, kLeStride) + 1, hex_upper(floor_mod<Va>(va - kLeBase, kLeStride), 5));
    for (const Va va : starts) lines.push_back(std::format("F\t{}\t{}\t-1", hx(va), d.names.at(va)));
    for (const auto& dev_svc : order)
        lines.push_back(std::format("I\t{}\t{}\t-1", hx(services[dev_svc]), knowledge.driver_service_label(static_cast<std::uint32_t>(dev_svc.first), static_cast<std::uint32_t>(dev_svc.second))));
    for (const std::int64_t obj : execs) d.spans[obj] = {le_address(obj, 0), static_cast<std::int64_t>(images[obj].size())};
    d.unrelocated = std::move(unrelocated);
    d.device = ddb && !ddb->name.empty() ? ddb->name : std::string(name);
    d.lines = std::move(lines);
    d.write();
    return d;
}

// ---- DOS programs (MZ) -----------------------------------------------------------------------------------------------

namespace {

bool dos_touches_dx(const std::vector<std::uint16_t>& regs) {
    return std::any_of(regs.begin(), regs.end(), [](std::uint16_t r) {
        const std::string n = register_name16(r);
        return n == "dx" || n == "dl" || n == "dh" || n == "edx";
    });
}

}  // namespace

// The functions that return four bytes, DX:AX (a long, a far pointer): by their own instructions (result_bytes), or because a
// caller reads DX straight after calling one, before anything sets it -- a compiler reads DX after a call only for a result
// that long (C1's sub_0758D: `sub ax, ax / cdq` on one way, a far pointer on the others). Only four is said: two or none
// is left to the decompiler, which finds those itself. Without it a far pointer came back as its offset alone, 0000:AX.
// `O` lines: each call through a pointer in a compiler's function (`push si / lcall es:[50E6h] / add sp, 2`) passes the bytes
// its caller takes off right after it -- Microsoft C's caller removes a call's arguments. Without them the decompiler wrote
// such a call with none (C1's sub_15A66 called its scanner's ungetc-style callback without the character it hands back).
// A far one whose arguments nobody takes off there, and each in a function without a frame, says that it is far (-1: the decompiler finds what it is passed).
// Taken for a near one, its first argument was the segment of its own return address (SETVER's `lcall [0118h]`).
static std::vector<std::string> dos_pointer_calls(const formats::dos::Program& program, const analyze::dos_functions::Analysis& found) {
    std::vector<std::string> lines;
    std::map<std::uint32_t, Code16> segments;
    for (auto f = found.functions.begin(); f != found.functions.end(); ++f) {
        const analyze::dos_functions::Function& fn = f->second;
        const std::size_t at = fn.address >= program.base ? fn.address - program.base : program.image.size();
        if (at + 3 > program.image.size()) continue;
        const bool compiled = program.image[at] == 0x55 && program.image[at + 1] == 0x8B && program.image[at + 2] == 0xEC;
        if (fn.cs > fn.address || fn.address - fn.cs >= 0x10000 || fn.cs < program.base) continue;
        auto it = segments.find(fn.cs);
        if (it == segments.end()) {
            const std::size_t from = std::min<std::size_t>(fn.cs - program.base, program.image.size());
            const std::size_t n = std::min<std::size_t>(0x10000, program.image.size() - from);
            it = segments.emplace(fn.cs, Code16(Bytes(program.image.begin() + static_cast<std::ptrdiff_t>(from),
                                                      program.image.begin() + static_cast<std::ptrdiff_t>(from + n)))).first;
        }
        const Code16& code = it->second;
        const std::int64_t start = fn.address - fn.cs;
        std::int64_t end = fn.size ? start + fn.size : code.size();
        if (const auto next = std::next(f); next != found.functions.end() && next->first > fn.address) end = std::min<std::int64_t>(end, next->first - fn.cs);
        end = std::min(end, code.size());
        if (end <= start) continue;
        const std::vector<Insn> ins = code.decode(start, end, true);
        for (std::size_t j = 0; j < ins.size(); ++j) {
            const Insn& i = ins[j];
            if (!i.in_group(kGroupCall) || i.operands.empty() || i.operands[0].kind == OperandKind::Immediate) continue;
            const std::int64_t took = compiled ? caller_cleanup(ins, j) : 0;
            const bool is_far = i.mn == "lcall" || i.op_str.find("dword") != std::string::npos;
            if (took <= 0 && !is_far) continue;
            lines.push_back(std::format("O\t{}\t{}\t{}\t__cdecl16{}", hx(static_cast<Va>(fn.cs) + static_cast<Va>(i.address)), hx(fn.address), took > 0 ? took : -1,
                                        is_far ? "far" : "near"));
        }
    }
    return lines;
}

static std::map<Va, std::int64_t> dos_four_byte_results(const formats::dos::Program& program, const analyze::dos_functions::Analysis& found) {
    std::map<Va, std::int64_t> out;
    std::map<std::uint32_t, Code16> segments;   // the 64 KB from each code segment's base
    auto segment = [&](std::uint32_t cs) -> const Code16& {
        auto it = segments.find(cs);
        if (it == segments.end()) {
            const std::size_t from = cs >= program.base ? std::min<std::size_t>(cs - program.base, program.image.size()) : 0;
            const std::size_t n = std::min<std::size_t>(0x10000, program.image.size() - from);
            it = segments.emplace(cs, Code16(Bytes(program.image.begin() + static_cast<std::ptrdiff_t>(from),
                                                   program.image.begin() + static_cast<std::ptrdiff_t>(from + n)))).first;
        }
        return it->second;
    };
    // (a compiler's function keeps a frame, `push bp / mov bp, sp` (55 8B EC): hand-written code -- the floating-point
    // emulator's -- passes and returns in whatever registers it likes, DX among them, and is not C)
    auto compiled = [&](const analyze::dos_functions::Function& fn) {
        const std::size_t at = fn.address >= program.base ? fn.address - program.base : program.image.size();
        return at + 3 <= program.image.size() && program.image[at] == 0x55 && program.image[at + 1] == 0x8B && program.image[at + 2] == 0xEC;
    };
    if (found.functions.empty()) return out;
    for (auto f = found.functions.begin(); f != found.functions.end(); ++f) {
        const analyze::dos_functions::Function& fn = f->second;
        if (fn.cs > fn.address || fn.address - fn.cs >= 0x10000) continue;
        const Code16& code = segment(fn.cs);
        const std::int64_t start = fn.address - fn.cs;
        const auto next = std::next(f);
        std::int64_t end = fn.size ? start + fn.size : code.size();
        if (next != found.functions.end() && next->first > fn.address) end = std::min<std::int64_t>(end, next->first - fn.cs);
        end = std::min(end, code.size());
        if (end <= start) continue;
        if (compiled(fn) && result_bytes(code, start, end) == 4) out[f->first] = 4;
        // its calls whose result it reads in DX
        const std::vector<Insn> ins = code.decode(start, end, true);
        for (std::size_t k = 0; k + 1 < ins.size(); ++k) {
            const Insn& i = ins[k];
            std::optional<Va> target;
            if (i.mn == "call" && i.imm_first() && i.operands.size() == 1) target = fn.cs + static_cast<Va>(i.first_imm() & 0xFFFF);
            else if (i.mn == "lcall" && i.operands.size() == 2 && i.operands[0].kind == OperandKind::Immediate && i.operands[1].kind == OperandKind::Immediate)
                target = static_cast<Va>(i.operands[0].imm & 0xFFFF) * 16 + static_cast<Va>(i.operands[1].imm & 0xFFFF);
            if (!target || !found.functions.contains(static_cast<std::uint32_t>(*target)) ||
                !compiled(found.functions.at(static_cast<std::uint32_t>(*target))))
                continue;
            bool set_before = false;   // (DX the caller set itself just before may be its own, kept)
            for (std::size_t q = k >= 6 ? k - 6 : 0; q < k; ++q)
                if (ins[q].regs_ok && dos_touches_dx(ins[q].regs_write)) set_before = true;
            if (set_before) continue;
            for (std::size_t q = k + 1; q < ins.size() && q < k + 8; ++q) {
                const Insn& p = ins[q];
                if (!p.regs_ok || p.in_group(kGroupJump) || p.in_group(kGroupCall) || p.in_group(kGroupRet) || p.mn == "int") break;
                if (p.mn == "push" && p.op_str == "dx" && q + 1 < ins.size() && ins[q + 1].mn == "push" && ins[q + 1].op_str == "ax") {
                    out[*target] = 4;   // (pushed as a pair: a far pointer or a long handed on)
                    break;
                }
                if (p.mn == "push" && p.op_str == "dx") break;   // (saved, not read)
                if (dos_touches_dx(p.regs_read)) {
                    out[*target] = 4;
                    break;
                }
                if (dos_touches_dx(p.regs_write)) break;
            }
        }
    }
    return out;
}

// What an instruction does to the carry and the zero flag, as far as a routine that answers in one needs it.
enum class FlagUse : std::uint8_t { Keeps, KeepsCarry, ReadsCarry, ReadsZero, ReadsBoth, Writes };

static FlagUse flag_use(const Insn& i) {
    static const std::set<std::string_view> keeps = {
        "mov", "movzx", "movsx", "push", "pop", "lea", "xchg", "in", "out", "lds", "les", "lfs", "lgs", "lss", "cbw", "cwd", "cwde", "cdq", "lodsb", "lodsw",
        "lodsd", "stosb", "stosw", "stosd", "movsb", "movsw", "movsd", "rep movsb", "rep movsw", "rep movsd", "rep stosb", "rep stosw", "rep stosd", "nop", "not",
        "pusha", "pushaw", "pushal", "popa", "popaw", "popal", "loop", "leave", "enter", "sti", "cli", "cld", "std", "xlatb", "bswap", "jmp"};
    static const std::set<std::string_view> carry = {"jb", "jae", "setb", "setae", "adc", "sbb", "rcl", "rcr", "cmc"};
    static const std::set<std::string_view> zero = {"je", "jne", "sete", "setne", "loope", "loopne"};
    static const std::set<std::string_view> both = {"ja", "jbe", "seta", "setbe"};
    if (keeps.contains(i.mn)) return FlagUse::Keeps;
    if (i.mn == "inc" || i.mn == "dec") return FlagUse::KeepsCarry;
    if (carry.contains(i.mn)) return FlagUse::ReadsCarry;
    if (zero.contains(i.mn)) return FlagUse::ReadsZero;
    return both.contains(i.mn) ? FlagUse::ReadsBoth : FlagUse::Writes;
}

static bool dos_touches_ax(const std::vector<std::uint16_t>& regs) {
    return std::ranges::any_of(regs, [](std::uint16_t r) {
        const std::string n = register_name16(r);
        return n == "ax" || n == "al" || n == "ah" || n == "eax";
    });
}

// The routines that answer in a flag (`test byte [..], 20h / ret`, its callers' `call / je`): function -> 'c' the carry, 'z' the zero flag,
// 'a' AX or both flags, which a C function cannot all return. Hand-written
// assembly only: a compiler's function answers in AX, and so does one whose callers read the AX it set beside the flag.
std::map<Va, char> dos_flag_results(const formats::dos::Program& program, const analyze::dos_functions::Analysis& found) {
    struct Routine {
        std::set<Va> calls, hands_on;   // the functions it calls; those whose answer is its own (`call f / pop ds / ret`, `jmp f`)
        bool carry = false, zero = false, ax = false, calls_out = false, keeps_ax = false, plain = false;   // what it sets
    };
    std::map<Va, Routine> routines;
    std::set<Va> asked_carry, asked_zero, asked_ax;
    std::map<std::uint32_t, Code16> segments;
    for (auto f = found.functions.begin(); f != found.functions.end(); ++f) {
        const analyze::dos_functions::Function& fn = f->second;
        if (fn.cs < program.base || fn.cs > fn.address || fn.address - fn.cs >= 0x10000 || fn.cs - program.base >= program.image.size()) continue;
        auto it = segments.find(fn.cs);
        if (it == segments.end()) {
            const ByteView part = ByteView(program.image).subspan(fn.cs - program.base);
            it = segments.emplace(fn.cs, Code16(Bytes(part.begin(), part.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(part.size(), 0x10000))))).first;
        }
        const Code16& code = it->second;
        const auto called = [&](const Insn& i) -> std::optional<Va> {
            std::optional<Va> to;
            if ((i.mn == "call" || i.mn == "jmp") && i.operands.size() == 1 && i.imm_first()) to = fn.cs + static_cast<Va>(i.first_imm() & 0xFFFF);
            if (i.mn == "lcall" && i.operands.size() == 2 && i.operands[0].kind == OperandKind::Immediate && i.operands[1].kind == OperandKind::Immediate)
                to = static_cast<Va>(i.operands[0].imm & 0xFFFF) * 16 + static_cast<Va>(i.operands[1].imm & 0xFFFF);
            if (to && !found.functions.contains(static_cast<std::uint32_t>(*to))) to.reset();
            return to;
        };
        const auto read = [&code](std::int64_t x) -> std::optional<Insn> {   // (with its operands and registers)
            constexpr std::int64_t kLongest = 16;
            std::vector<Insn> one = code.decode(x, std::min(x + kLongest, code.size()), true, 1);
            return one.empty() || one.front().address != x ? std::nullopt : std::optional<Insn>(std::move(one.front()));
        };
        Routine& r = routines[f->first];
        std::int64_t at = fn.address - fn.cs;
        const auto next = std::next(f);
        const std::int64_t end = std::min<std::int64_t>(code.size(), next == found.functions.end() ? code.size() : static_cast<std::int64_t>(next->first) - fn.cs);
        const ByteView first = code.bytes().subspan(static_cast<std::size_t>(at), std::min<std::size_t>(3, static_cast<std::size_t>(code.size() - at)));
        r.plain = fn.removes <= 0 && !(first.size() == 3 && first[0] == 0x55 && first[1] == 0x8B && first[2] == 0xEC);
        bool saved = false;
        while (at < end && found.bytes[static_cast<std::size_t>(at) + fn.cs - program.base] == analyze::dos_functions::ByteClass::Code) {
            const std::optional<Insn> i = read(at);
            if (!i) break;
            at = i->end();
            const FlagUse use = flag_use(*i);
            r.zero = r.zero || use == FlagUse::Writes || use == FlagUse::KeepsCarry;
            r.carry = r.carry || use == FlagUse::Writes;
            if (!r.ax && (i->mn.starts_with("pusha") || (i->mn == "push" && (i->op_str == "ax" || i->op_str == "eax")))) saved = true;
            if (saved && (i->mn.starts_with("popa") || (i->mn == "pop" && (i->op_str == "ax" || i->op_str == "eax")))) r.keeps_ax = true;
            if (i->mn == "int" || (i->regs_ok && dos_touches_ax(i->regs_write))) r.ax = true;
            const std::optional<Va> to = called(*i);
            if (i->mn == "jmp" && to && *to != f->first) r.hands_on.insert(*to), r.calls.insert(*to);
            if (i->mn != "call" && i->mn != "lcall") continue;
            if (!to) {
                r.calls_out = true;
                continue;
            }
            r.calls.insert(*to);
            bool carry = true, zero = true;   // what the call left in each is still there
            bool ax = true;
            std::int64_t x = at;
            constexpr int kFar = 12;
            for (int step = 0; step < kFar; ++step) {
                const std::optional<Insn> p = read(x);
                if (!p || p->mn == "int" || p->in_group(kGroupCall)) break;
                if (p->in_group(kGroupRet)) {
                    if (carry && zero) r.hands_on.insert(*to);
                    break;
                }
                const FlagUse then = flag_use(*p);
                if (carry && (then == FlagUse::ReadsCarry || then == FlagUse::ReadsBoth)) asked_carry.insert(*to);
                if (zero && (then == FlagUse::ReadsZero || then == FlagUse::ReadsBoth)) asked_zero.insert(*to);
                carry = carry && then != FlagUse::Writes;
                zero = zero && then != FlagUse::Writes && then != FlagUse::KeepsCarry;
                const bool clears = (p->mn == "xor" || p->mn == "sub") && (p->op_str == "ax, ax" || p->op_str == "eax, eax");
                if (ax && p->regs_ok && !clears && dos_touches_ax(p->regs_read)) asked_ax.insert(*to);
                ax = ax && p->regs_ok && !dos_touches_ax(p->regs_read) && !dos_touches_ax(p->regs_write);
                if (!ax && !carry && !zero) break;
                x = p->mn == "jmp" && p->operands.size() == 1 && p->imm_first() ? (p->first_imm() & 0xFFFF) : p->end();
            }
        }
    }
    // (what a routine hands on is asked of the one it has it from)
    for (bool more = true; more;) {
        more = false;
        for (const auto& [va, r] : routines)
            for (const Va from : r.hands_on) {
                if (asked_carry.contains(va)) more = asked_carry.insert(from).second || more;
                if (asked_zero.contains(va)) more = asked_zero.insert(from).second || more;
            }
    }
    for (bool more = true; more;) {   // (a call sets what the called one sets)
        more = false;
        for (auto& [va, r] : routines)
            for (const Va to : r.calls) {
                const auto c = routines.find(to);
                if (c == routines.end()) continue;
                const bool carry = r.carry || c->second.carry, zero = r.zero || c->second.zero, ax = r.ax || (c->second.ax && !c->second.keeps_ax);
                more = more || carry != r.carry || zero != r.zero || ax != r.ax;
                r.carry = carry, r.zero = zero, r.ax = ax;
            }
    }
    std::map<Va, char> out;
    for (const auto& [va, r] : routines) {
        const bool carry = asked_carry.contains(va), zero = asked_zero.contains(va);
        if (!r.plain || (!carry && !zero)) continue;
        if (carry == zero || (asked_ax.contains(va) && (r.ax || r.calls_out) && !r.keeps_ax)) out[va] = 'a';
        else if (carry ? r.carry : r.zero) out[va] = carry ? 'c' : 'z';
    }
    return out;
}

// The program's bytes as the decompiler is to read them: each `mov ax, N / call _chkstk` -- Microsoft C's stack probe, which
// makes the frame's N bytes of locals itself (`pop cx / pop dx / mov bx, sp / sub bx, ax / ... / mov sp, bx`) -- as what it
// does to the stack, `sub sp, N` (and NOPs to the call's end). The decompiler cannot know a callee moves SP by AX: it put the
// locals above the stack pointer, where the next call's return address overwrote them (C1's `[bp - 4]` read back as "CS").
// The probe's check that the stack is big enough is the compiler's, not the source's (c_text_dos drops the call as well).
static Bytes dos_image_for_decompiler(const formats::dos::Program& program) {
    Bytes image = program.image;
    const auto at = [&](std::uint64_t linear) -> std::optional<std::size_t> {
        if (linear < program.base || linear - program.base >= image.size()) return std::nullopt;
        return static_cast<std::size_t>(linear - program.base);
    };
    const auto probe_far = [&](std::size_t k) {   // pop cx / pop dx / mov bx, sp / sub bx, ax
        static constexpr std::uint8_t kFar[] = {0x59, 0x5A, 0x8B, 0xDC, 0x2B, 0xD8};
        return k + sizeof kFar <= image.size() && std::equal(std::begin(kFar), std::end(kFar), image.begin() + static_cast<std::ptrdiff_t>(k));
    };
    const auto probe_near = [&](std::size_t k) {   // pop cx / mov bx, sp / sub bx, ax (the small and medium models' near probe)
        static constexpr std::uint8_t kNear[] = {0x59, 0x8B, 0xDC, 0x2B, 0xD8};
        return k + sizeof kNear <= image.size() && std::equal(std::begin(kNear), std::end(kNear), image.begin() + static_cast<std::ptrdiff_t>(k));
    };
    for (std::size_t k = 0; k + 5 <= image.size(); ++k) {   // xor ax, ax / call rel16: no locals -- the call goes, AX stays 0
        if (!((image[k] == 0x33 || image[k] == 0x31) && image[k + 1] == 0xC0 && image[k + 2] == 0xE8)) continue;
        const auto rel = static_cast<std::int16_t>(image[k + 3] | image[k + 4] << 8);
        const std::int64_t target = static_cast<std::int64_t>(k) + 5 + rel;
        if (target < 0 || !probe_near(static_cast<std::size_t>(target))) continue;
        image[k + 2] = image[k + 3] = image[k + 4] = 0x90;
        k += 4;
    }
    for (std::size_t k = 0; k + 6 <= image.size(); ++k) {   // mov ax, imm16 / call rel16
        if (image[k] != 0xB8 || image[k + 3] != 0xE8) continue;
        const auto rel = static_cast<std::int16_t>(image[k + 4] | image[k + 5] << 8);
        const std::int64_t target = static_cast<std::int64_t>(k) + 6 + rel;   // (within the segment: the image offset moves with IP)
        if (target < 0 || !probe_near(static_cast<std::size_t>(target))) continue;
        const std::uint8_t sub_sp[] = {0x81, 0xEC, image[k + 1], image[k + 2], 0x90, 0x90};   // sub sp, N / nop x2
        std::copy(std::begin(sub_sp), std::end(sub_sp), image.begin() + static_cast<std::ptrdiff_t>(k));
        k += 5;
    }
    for (std::size_t k = 0; k + 8 <= image.size(); ++k) {
        if (image[k] != 0xB8 || image[k + 3] != 0x9A) continue;   // mov ax, imm16 / lcall off:seg
        const std::uint32_t off = image[k + 4] | image[k + 5] << 8, seg = image[k + 6] | image[k + 7] << 8;
        // (the segment word as the image holds it: relocated, or relative to the load module)
        std::optional<std::size_t> target = at(static_cast<std::uint64_t>(seg) * 16 + off);
        if (!target || !probe_far(*target)) target = at(program.base + static_cast<std::uint64_t>(seg) * 16 + off);
        if (!target || !probe_far(*target)) continue;
        const std::uint8_t lo = image[k + 1], hi = image[k + 2];
        const std::uint8_t sub_sp[] = {0x81, 0xEC, lo, hi, 0x90, 0x90, 0x90, 0x90};   // sub sp, N / nop x4
        std::copy(std::begin(sub_sp), std::end(sub_sp), image.begin() + static_cast<std::ptrdiff_t>(k));
        k += 7;
    }
    for (std::size_t k = 0; k + 7 <= image.size(); ++k) {   // xor ax, ax / lcall off:seg: no locals -- the call goes
        if (!((image[k] == 0x33 || image[k] == 0x31) && image[k + 1] == 0xC0 && image[k + 2] == 0x9A)) continue;
        const std::uint32_t off = image[k + 3] | image[k + 4] << 8, seg = image[k + 5] | image[k + 6] << 8;
        std::optional<std::size_t> target = at(static_cast<std::uint64_t>(seg) * 16 + off);
        if (!target || !probe_far(*target)) target = at(program.base + static_cast<std::uint64_t>(seg) * 16 + off);
        if (!target || !probe_far(*target)) continue;
        std::fill(image.begin() + static_cast<std::ptrdiff_t>(k + 2), image.begin() + static_cast<std::ptrdiff_t>(k + 7), std::uint8_t{0x90});
        k += 6;
    }
    return image;
}

// Describe a real-mode program to the decompiler.
//
// The reader (formats/dos) gives the bytes as they sit in memory -- unpacked when the file stores them packed, a .COM behind
// its program prefix, a device driver, the parts of IO.SYS each where it runs -- and the analysis (analyze/dos_functions)
// every function start that can be established, with whether it returns far or near and how many bytes its return removes. The
// Description also carries `program`, `analysis` and `interrupts` ({function name: [interrupt calls]}) so the interrupt calls in
// the output can be named.
DosDescription describe_dos(const formats::dos::Program& program, const std::filesystem::path& outdir) {
    if (!program.ds) throw UnsupportedError(kDos, 0, "the program sets no data segment");
    auto found = std::make_shared<const analyze::dos_functions::Analysis>(analyze::dos_functions::discover(program));
    const std::filesystem::path blob = native_path(outdir / "image_dos.bin");
    fs::write_file(blob, dos_image_for_decompiler(program));
    std::vector<std::string> lines;
    lines.push_back("arch\t" + std::string(kArchDos));
    for (const formats::dos::Span& span : program.spans)
        lines.push_back(std::format("bytes\t{}\t{}\t{}\t{}", hx(span.address), blob.string(), hx(static_cast<Va>(span.address) - static_cast<Va>(program.base)), hx(span.length)));
    lines.push_back("reg\tDS\t" + hx(*program.ds));
    DosDescription d;
    d.path = outdir / "description.txt";
    const std::map<Va, std::int64_t> four = dos_four_byte_results(program, *found);
    d.flag_results = dos_flag_results(program, *found);
    for (const auto& [va, fn] : found->functions) {   // (ascending addresses)
        d.names[va] = fn.name;
        const auto flag = d.flag_results.find(va);
        lines.push_back(std::format("F\t{}\t{}\t{}\t{}{}{}", hx(fn.address), fn.name, fn.removes, fn.removes > 0 ? "__stdcall16" : "__cdecl16",
                                    analyze::dos_functions::name_of(fn.distance),
                                    flag != d.flag_results.end() ? (flag->second == 'c' ? "_cf\t1" : flag->second == 'z' ? "_zf\t1" : "_ax") : four.contains(va) ? "\t4" : ""));
    }
    for (const std::string& o : dos_pointer_calls(program, *found)) lines.push_back(o);
    // (the segment each runs in: its address does not tell it, and what the code reads through CS -- the table of a switch -- lies in it)
    for (const auto& [va, fn] : found->functions) lines.push_back(std::format("regat\t{}\tCS\t{}", hx(fn.address), hx(fn.cs >> 4)));
    std::int64_t k = 0;
    for (const formats::dos::Span& span : program.spans) d.spans[++k] = {span.address, span.length};
    d.image = program.image;
    d.base = program.base;
    d.program = program;
    d.analysis = found;
    for (const analyze::dos_functions::Interrupt& call : found->interrupts)
        if (call.function) d.interrupts[found->functions.at(*call.function).name].push_back(call);
    d.lines = std::move(lines);
    d.write();
    return d;
}

// ---- NES --------------------------------------------------------------------------------------------------------------

// Write the description of a NES cartridge for the native program: the 6502, the program ROM where the CPU sees it at power-on
// (formats/nes), and its functions -- the three vectors' and every JSR target.
NesDescription describe_nes(const formats::nes::Rom& rom, std::span<const std::uint32_t> functions, const std::filesystem::path& outdir) {
    const std::filesystem::path image = outdir / "cpu.bin";
    const Bytes memory = rom.memory();
    fs::write_file(image, ByteView(memory).subspan(std::min<std::size_t>(0x8000, memory.size())));
    std::map<Va, std::string> vectors;   // lookup only
    vectors.try_emplace(rom.vectors.reset, "reset");
    vectors.try_emplace(rom.vectors.nmi, "nmi");
    vectors.try_emplace(rom.vectors.irq, "irq");
    std::vector<std::string> lines;
    lines.push_back("arch\t" + std::string(kArchNes));
    lines.push_back("bytes\t8000\t" + native_path(image).string() + "\t0\t8000");
    NesDescription out;
    out.path = outdir / "description.txt";
    for (const std::uint32_t va : functions) {
        const auto v = vectors.find(va);
        out.names[va] = v != vectors.end() ? v->second : "sub_" + hex_upper(va, 4);
        lines.push_back(std::format("F\t{}\t{}\t-1", hx(va), out.names.at(va)));
    }
    write_lines(out.path, lines);
    return out;
}

}  // namespace cb::decompile::describe
