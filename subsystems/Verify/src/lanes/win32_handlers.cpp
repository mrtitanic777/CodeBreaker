// cb-unity: alone
// verify/lanes/win32_handlers.cpp -- what a function of a 32-bit module does when an exception is raised in its `__try`, and what its rebuild does (see
// win32_internal.hpp and emulate/exception_run.hpp).

#include <algorithm>
#include <array>
#include <map>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "emulate/exception_run.hpp"
#include "formats/pe.hpp"
#include "verify/lanes/win32_internal.hpp"

namespace cb::verify::lanes::win32 {

namespace {

namespace ex = emulate::exceptions;
using Spans = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

// Where what the module has at an address ends: the function there, or whatever comes before the next one.
std::uint32_t end_of(const emulate::emulator::LoadedModule& module, std::uint32_t at) {
    if (at < module.va0) return at;
    const auto next = module.functions.upper_bound(at - module.va0);
    return next != module.functions.end() ? module.va0 + next->first : module.va0 + static_cast<std::uint32_t>(module.code.size());
}

// The bytes the function at `at` takes off the stack, when all its returns say the same.
std::optional<std::int64_t> taken_by(const platforms::Decoder& decoder, const emulate::emulator::LoadedModule& module, std::uint32_t at) {
    if (at < module.va0 || at - module.va0 >= module.code.size()) return std::nullopt;
    const auto known = module.functions.find(at - module.va0);
    if (known == module.functions.end()) return std::nullopt;
    std::optional<std::int64_t> out;
    const std::uint32_t end = module.va0 + known->second;
    for (const platforms::Insn& i : decoder.disasm(ByteView(module.code).subspan(at - module.va0, end - at), at))
        if (i.mnemonic == "ret") {
            const auto bytes = i.op_str.empty() ? std::optional<std::int64_t>(0) : text::parse_int<std::int64_t>(i.op_str.starts_with("0x") ? i.op_str.substr(2) : i.op_str, i.op_str.starts_with("0x") ? 16 : 10);
            if (!bytes || *bytes % 4 != 0 || (out && out != bytes)) return std::nullopt;
            out = bytes;
        }
    return out;
}

// The rebuilt DLL but for the other functions in it: the function itself, and what its compiler put there.
Spans own_code(const Win32Lane::Context& context, const emulate::emulator::LoadedModule& dll, const ex::Image& image, std::uint32_t entry) {
    Spans out;
    std::uint32_t from = image.low;
    for (auto it = context.original_of.begin(); it != context.original_of.end(); ++it) {
        const auto start = static_cast<std::uint32_t>(it->first);
        if (start == entry) continue;
        const auto next = std::next(it);
        const std::uint32_t end = next != context.original_of.end() ? static_cast<std::uint32_t>(next->first) : end_of(dll, start);
        if (start > from) out.emplace_back(from, start);
        from = std::max(from, end);
    }
    if (image.high > from) out.emplace_back(from, image.high);
    // What a `__try` calls of Open Watcom's library (seh386.asm: __TryInit, __TryFini, __TryUnwind, __Except), which stands behind the last function and has
    // no name here: __TryInit is the first, push fs:[0] / pop [eax] / mov [eax+4], __TryHandler.
    static constexpr std::array<std::uint8_t, 12> kTryInit = {0x64, 0xFF, 0x35, 0, 0, 0, 0, 0x8F, 0x00, 0xC7, 0x40, 0x04};
    static constexpr std::uint32_t kItsSize = 0x180;
    for (const ex::Image::Part& p : image.parts) {
        const auto found = std::ranges::search(p.bytes, kTryInit);
        if (found.empty()) continue;
        const auto at = p.at + static_cast<std::uint32_t>(found.begin() - p.bytes.begin());
        const auto next = context.original_of.upper_bound(at);
        out.emplace_back(at, next == context.original_of.end() ? at + kItsSize : std::min(at + kItsSize, static_cast<std::uint32_t>(next->first)));
    }
    return out;
}

}  // namespace

std::optional<Handlers> handlers(const Context& context, const Win32Lane::Item& item) {
    auto lease = context.tracers.acquire();
    emulate::emulator::Tracer& tracer = lease.get();
    const auto module = tracer.load(fs::to_text(context.original));
    const auto ends = [&](std::uint32_t at) { return end_of(*module, at); };
    // (most functions have no such frame: seen in the code, before the whole file is read)
    if (item.va < module->va0 || item.va - module->va0 + 0x30 > module->code.size()) return std::nullopt;
    const ByteView start = ByteView(module->code).subspan(item.va - module->va0, 0x30);
    static constexpr std::array<std::uint8_t, 7> kLinked = {0x64, 0x89, 0x25, 0, 0, 0, 0};   // mov fs:[0], esp
    if (std::ranges::search(start, kLinked).empty()) return std::nullopt;
    const ex::Image original = ex::Image::of(formats::pe::Image::open(context.original));
    const auto code = ex::code_with_handlers(original, item.va, ends);
    if (!code) return std::nullopt;

    const formats::pe::Image file = formats::pe::Image::open(item.dll);
    const auto base = file.header().image_base;
    const auto entry = static_cast<std::uint32_t>(item.entry < base ? base + item.entry : item.entry);
    const auto dll = tracer.load(fs::to_text(item.dll));
    const ex::Image alone = ex::Image::of(file);
    ex::Image rebuilt = alone.beside(original);
    for (const auto& [at, was] : context.original_of) rebuilt.originals[static_cast<std::uint32_t>(at)] = was;

    std::map<std::uint32_t, std::optional<std::int64_t>> taken;
    const auto stand_in = [&](std::uint32_t function) {
        const auto found = taken.find(function);
        return found != taken.end() ? found->second : taken.emplace(function, taken_by(context.decoder(), *module, function)).first->second;
    };
    std::vector<ex::How> ways = ex::ways(stand_in);
    for (ex::How& how : ways) {
        how.argument_bytes = [&](std::string_view import) -> std::optional<std::int64_t> {
            const std::size_t mark = import.find('!');
            const auto count = context.import_argc && mark != std::string_view::npos ? context.import_argc(import.substr(0, mark), import.substr(mark + 1)) : std::nullopt;
            return count ? std::optional<std::int64_t>(*count * 4) : std::nullopt;
        };
        // the first arguments in ECX and EDX
        for (std::optional<std::uint32_t>* const reg : {&how.ecx, &how.edx}) {
            if ((reg == &how.ecx ? item.regs < 1 : item.regs < 2) || how.arguments.empty()) break;
            *reg = how.arguments.front();
            how.arguments.erase(how.arguments.begin());
        }
    }
    const ex::Tried tried = ex::compare({original, item.va, {*code}}, {rebuilt, entry, own_code(context, *dll, alone, entry)}, ways, item.result != Win32Lane::Result::Nothing && item.result != Win32Lane::Result::Lost);
    return Handlers{tried.handled > 0, tried.difference};
}

}  // namespace cb::verify::lanes::win32
