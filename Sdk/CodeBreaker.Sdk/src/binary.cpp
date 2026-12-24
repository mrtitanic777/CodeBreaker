// sdk/binary.cpp -- binary.h over the one description of a file (files/files.hpp: by the driver that claims it), and the functions found by reading the
// code (formats/pe_functions for a PE, decompile/describe for an NE).
#include <algorithm>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <system_error>
#include <tuple>
#include <variant>

#include "core/crypto.hpp"
#include "core/fs.hpp"
#include "decompile/describe.hpp"
#include "files/files.hpp"
#include "formats/inspect.hpp"
#include "formats/ne.hpp"
#include "formats/pe.hpp"
#include "formats/pe_functions.hpp"
#include "sdk/runtime.hpp"

namespace cb::sdk_impl {

namespace inspect = formats::inspect;

cb_address to_c(const inspect::Address& address) {
    if (const auto* linear = std::get_if<std::uint64_t>(&address)) return cb_address{*linear, 0, CB_ADDRESS_LINEAR};
    if (const auto* s = std::get_if<inspect::SegmentAddress>(&address)) {
        if (s->style == inspect::SegmentAddress::Style::NeSegment && s->segment == 0) return cb_address{0, 0, CB_ADDRESS_NONE};   // (1-based: 0 is none, a DLL's CS:IP)
        const std::uint32_t style = s->style == inspect::SegmentAddress::Style::NeSegment ? CB_ADDRESS_NE_SEGMENT
                                    : s->style == inspect::SegmentAddress::Style::RealMode ? CB_ADDRESS_REAL_MODE
                                                                                            : CB_ADDRESS_LE_OBJECT;
        return cb_address{s->offset, s->segment, style};
    }
    return cb_address{0, 0, CB_ADDRESS_NONE};
}

inspect::Address from_c(const cb_address& address) {
    switch (address.style) {
        case CB_ADDRESS_LINEAR: return address.offset;
        case CB_ADDRESS_NE_SEGMENT:
            return inspect::SegmentAddress{address.segment, static_cast<std::uint32_t>(address.offset), inspect::SegmentAddress::Style::NeSegment};
        case CB_ADDRESS_REAL_MODE:
            return inspect::SegmentAddress{address.segment, static_cast<std::uint32_t>(address.offset), inspect::SegmentAddress::Style::RealMode};
        case CB_ADDRESS_LE_OBJECT:
            return inspect::SegmentAddress{address.segment, static_cast<std::uint32_t>(address.offset), inspect::SegmentAddress::Style::Driver};
        default: return std::monostate{};
    }
}

namespace {

bool same_address(const cb_address& a, const cb_address& b) { return a.style == b.style && a.segment == b.segment && a.offset == b.offset; }
bool before(const cb_address& a, const cb_address& b) { return std::tie(a.segment, a.offset) < std::tie(b.segment, b.offset); }

// The processor a PE's machine field names, by the names of the one disassembler (source/processors).
const char* pe_arch(std::uint16_t machine) {
    switch (machine) {
        case 0x014C: return "x86-32";
        case 0x8664: return "x86-64";
        case 0x01F0:
        case 0x01F1:
        case 0x01F2: return "ppc";
        case 0x01C0: return "arm";
        case 0x01C2:
        case 0x01C4: return "armv7t";
        case 0xAA64: return "a64";
        case 0x0166: return "mips";
        default: return "";
    }
}

std::string arch_of(const inspect::Description& d) {
    return std::visit(
        [&](const auto& h) -> std::string {
            using H = std::decay_t<decltype(h)>;
            if constexpr (std::is_same_v<H, inspect::PeHeaders>) return pe_arch(h.machine_id);
            else if constexpr (std::is_same_v<H, inspect::NeHeaders> || std::is_same_v<H, formats::detect::DosHeader>) return "x86-16";
            else if constexpr (std::is_same_v<H, inspect::LeHeaders> || std::is_same_v<H, inspect::W3Headers>) return "x86-32";
            else return d.kind == std::optional<std::string>("dos") ? "x86-16" : d.summary ? d.summary->machine : "";   // (an added driver's own word)
        },
        d.headers);
}

const char* text_or_null(const std::optional<std::string>& s) { return s ? s->c_str() : nullptr; }

// A string the binary keeps for a record (one the description does not hold).
const char* kept(cb_binary& b, std::string text) { return b.texts.emplace_back(std::move(text)).c_str(); }

// The name the decompiler gives a function it finds at `at`: sub_10001000, sub_10_0124 (the segment in decimal, as it writes it).
std::string found_name(const cb_address& at) {
    return at.style == CB_ADDRESS_LINEAR ? std::format("sub_{:x}", at.offset) : std::format("sub_{}_{:04x}", at.segment, at.offset);
}

// Adds a function to the list (kept in address order); one already given out at that address joins it, one listed stays as it is.
// Returns whether the list grew.
bool list_function(cb_binary& b, const cb_address& at, std::string name) {
    for (cb_function* f : b.listed)
        if (same_address(f->address, at)) return false;
    cb_function* made = nullptr;
    for (cb_function& f : b.functions)
        if (same_address(f.address, at)) made = &f;
    if (made == nullptr) made = &b.functions.emplace_back(cb_function{&b, std::move(name), at});
    b.listed.insert(std::upper_bound(b.listed.begin(), b.listed.end(), made,
                                     [](const cb_function* x, const cb_function* y) { return before(x->address, y->address); }),
                    made);
    return true;
}

// The records of a binary, pointing into its description (which does not move again).
void fill(cb_binary& b) {
    const inspect::Description& d = b.description;
    b.arch = arch_of(d);
    b.sections.reserve(d.sections.size());
    for (const inspect::Section& s : d.sections)
        b.sections.push_back(cb_section{s.name.c_str(), to_c(s.address), s.size, s.file_offset, s.file_size, s.code ? 1u : 0u});
    std::size_t imports = 0;
    for (const inspect::ImportModule& m : d.imports) imports += m.symbols.size();
    b.imports.reserve(imports);
    for (const inspect::ImportModule& m : d.imports)
        for (const inspect::ImportSymbol& s : m.symbols)
            b.imports.push_back(cb_import{m.module.c_str(), text_or_null(s.name), s.ordinal.value_or(0), s.ordinal ? 1u : 0u, m.delay ? 1u : 0u});
    b.exports.reserve(d.exports.symbols.size());
    for (const inspect::ExportSymbol& e : d.exports.symbols)
        b.exports.push_back(cb_export{text_or_null(e.name), e.ordinal, to_c(e.address), text_or_null(e.forward)});
    for (const inspect::ResourceType& t : d.resources.types)
        for (const inspect::ResourceItem& r : t.items)
            b.resources.push_back(cb_resource{t.type.c_str(), t.id.value_or(-1), text_or_null(r.name), r.id.value_or(0), r.id ? 1u : 0u, r.language,
                                              r.offset.value_or(0), r.size, r.offset ? 1u : 0u});
    // the symbols: exports, imports (at the slot a PE's loader fills), the entry point
    for (const inspect::ExportSymbol& e : d.exports.symbols)
        b.symbols.push_back(cb_symbol{e.name ? e.name->c_str() : kept(b, std::format("#{}", e.ordinal)), nullptr, to_c(e.address), CB_SYMBOL_EXPORT});
    const std::uint64_t base = d.summary ? d.summary->image_base : 0;
    for (const inspect::ImportModule& m : d.imports)
        for (const inspect::ImportSymbol& s : m.symbols)
            b.symbols.push_back(cb_symbol{s.name ? s.name->c_str() : kept(b, std::format("#{}", s.ordinal.value_or(0))), m.module.c_str(),
                                          s.slot ? cb_address{base + *s.slot, 0, CB_ADDRESS_LINEAR} : cb_address{0, 0, CB_ADDRESS_NONE},
                                          CB_SYMBOL_IMPORT});
    if (d.summary && to_c(d.summary->entry).style != CB_ADDRESS_NONE)
        b.symbols.push_back(cb_symbol{"entry", nullptr, to_c(d.summary->entry), CB_SYMBOL_ENTRY});
    // the functions the file names: its entry point and its exports that are code (a forward is another module's)
    std::vector<cb_function> named;
    for (const inspect::ExportSymbol& e : d.exports.symbols) {
        const cb_address at = to_c(e.address);
        if (at.style == CB_ADDRESS_NONE || e.forward) continue;
        if (std::any_of(named.begin(), named.end(), [&](const cb_function& f) { return same_address(f.address, at); })) continue;
        named.push_back(cb_function{&b, e.name ? *e.name : std::format("ordinal_{}", e.ordinal), at});
    }
    if (d.summary) {
        const cb_address entry = to_c(d.summary->entry);
        if (entry.style != CB_ADDRESS_NONE && std::none_of(named.begin(), named.end(), [&](const cb_function& f) { return same_address(f.address, entry); }))
            named.push_back(cb_function{&b, "entry", entry});
    }
    std::stable_sort(named.begin(), named.end(), [](const cb_function& x, const cb_function& y) { return before(x.address, y.address); });
    for (cb_function& f : named) b.listed.push_back(&b.functions.emplace_back(std::move(f)));
}

// The binary's bytes: those it was opened from in memory, else its file read again.
Bytes bytes_of(const cb_binary& b) { return b.memory ? *b.memory : fs::read_file(b.file); }

// The functions a 32-bit x86 PE's code sweep finds (every call target and standard prologue), at their virtual addresses.
std::size_t analyze_pe(cb_binary& b) {
    const formats::pe::Image image = formats::pe::Image::parse(bytes_of(b), b.description.name);
    std::size_t added = 0;
    for (const formats::pe_functions::Function& f : formats::pe_functions::function_spans(image)) {
        const cb_address at{f.start, 0, CB_ADDRESS_LINEAR};
        added += list_function(b, at, f.name.value_or(found_name(at))) ? 1 : 0;
    }
    return added;
}

// The functions an NE's code is followed to from its entry points and exports, by segment and offset.
std::size_t analyze_ne(cb_binary& b) {
    const formats::ne::Module module = formats::ne::Module::open(bytes_of(b));
    std::size_t added = 0;
    for (const auto& [where, distance] : decompile::describe::find_functions(module)) {
        (void)distance;
        const cb_address at{where.off, where.seg, CB_ADDRESS_NE_SEGMENT};
        added += list_function(b, at, found_name(at)) ? 1 : 0;
    }
    return added;
}

}  // namespace

const std::filesystem::path& on_disk(cb_binary& b) {
    if (b.memory && b.file.empty()) {
        // (under the bytes' digest: the same file opened twice is one file, and the decompiler's cache knows it again)
        const std::string digest = crypto::to_hex(crypto::sha256(ByteView(*b.memory)));
        const std::filesystem::path folder = state_dir() / "memory" / digest;
        const std::filesystem::path file = folder / (b.description.name.empty() ? std::filesystem::path("memory.bin") : fs::from_text(b.description.name));
        std::error_code ec;
        if (!std::filesystem::is_regular_file(file, ec) || std::filesystem::file_size(file, ec) != b.memory->size()) {
            std::filesystem::create_directories(folder);
            fs::write_file(file, ByteView(*b.memory));
        }
        b.file = file;
    }
    return b.file;
}

}  // namespace cb::sdk_impl

using namespace cb::sdk_impl;

extern "C" {

cb_status cb_address_format(const cb_address* address, char* buffer, size_t size, size_t* needed) {
    return guarded("cb_address_format", [&]() -> cb_status {
        if (address == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_address_format", "the address is NULL");
        if (buffer == nullptr && size != 0) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_address_format", "the buffer is NULL but its size is not 0");
        const std::string text = cb::formats::inspect::address_text(from_c(*address));
        if (needed != nullptr) *needed = text.size() + 1;
        if (text.size() + 1 > size)
            return fail(CB_ERROR_BUFFER_TOO_SMALL, "cb_address_format",
                        std::format("the text \"{}\" needs {} bytes with its NUL, the buffer has {}", text, text.size() + 1, size));
        std::memcpy(buffer, text.c_str(), text.size() + 1);
        return CB_OK;
    });
}

cb_status cb_binary_open(const char* path, cb_binary** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_binary_open", [&]() -> cb_status {
        if (const cb_status s = require_init("cb_binary_open"); s != CB_OK) return s;
        if (path == nullptr || out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_open", "the path or the out pointer is NULL");
        const std::filesystem::path file = cb::fs::from_text(path);
        auto b = std::make_unique<cb_binary>();
        b->file = file;
        b->path = path;
        b->description = cb::files::describe(file);
        if (!b->description.ok) {   // (only then is it asked why: a file that reads costs no look at the file system besides the read)
            std::error_code ec;
            if (!std::filesystem::exists(file, ec))
                return fail(CB_ERROR_NOT_FOUND, "cb_binary_open", std::format("{}: no such file (check the path; it is UTF-8, relative to the working folder)", path));
            if (std::filesystem::is_directory(file, ec))
                return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_open", std::format("{} is a folder: open one of the files in it", path));
        }
        fill(*b);
        *out = b.release();
        return CB_OK;
    });
}

cb_status cb_binary_open_memory(const void* data, size_t size, const char* name, cb_binary** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_binary_open_memory", [&]() -> cb_status {
        if (const cb_status s = require_init("cb_binary_open_memory"); s != CB_OK) return s;
        if (out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_open_memory", "the out pointer is NULL");
        if (data == nullptr && size != 0)
            return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_open_memory",
                        std::format("the data is NULL but its size is {} (pass size 0 for an empty file)", size));
        auto b = std::make_unique<cb_binary>();
        b->path = name != nullptr ? name : "memory";
        const auto* first = static_cast<const std::uint8_t*>(data);
        b->memory = cb::Bytes(first, first + size);
        b->description = cb::files::describe(*b->memory, cb::fs::to_text(cb::fs::from_text(b->path).filename()));
        b->description.path = b->path;
        fill(*b);
        *out = b.release();
        return CB_OK;
    });
}

void cb_binary_close(cb_binary* binary) { delete binary; }

const char* cb_binary_path(const cb_binary* binary) { return binary ? binary->path.c_str() : ""; }

const char* cb_binary_format(const cb_binary* binary) { return binary && binary->description.format ? binary->description.format->c_str() : ""; }

const char* cb_binary_kind(const cb_binary* binary) { return binary && binary->description.kind ? binary->description.kind->c_str() : ""; }

const char* cb_binary_arch(const cb_binary* binary) { return binary ? binary->arch.c_str() : ""; }

uint64_t cb_binary_size(const cb_binary* binary) { return binary ? binary->description.size : 0; }

uint64_t cb_binary_image_base(const cb_binary* binary) {
    return binary && binary->description.summary ? binary->description.summary->image_base : 0;
}

cb_address cb_binary_entry(const cb_binary* binary) {
    return binary && binary->description.summary ? to_c(binary->description.summary->entry) : cb_address{0, 0, CB_ADDRESS_NONE};
}

const cb_section* cb_binary_sections(const cb_binary* binary, size_t* count) {
    if (count != nullptr) *count = binary ? binary->sections.size() : 0;
    return binary && !binary->sections.empty() ? binary->sections.data() : nullptr;
}

const cb_import* cb_binary_imports(const cb_binary* binary, size_t* count) {
    if (count != nullptr) *count = binary ? binary->imports.size() : 0;
    return binary && !binary->imports.empty() ? binary->imports.data() : nullptr;
}

const cb_export* cb_binary_exports(const cb_binary* binary, size_t* count) {
    if (count != nullptr) *count = binary ? binary->exports.size() : 0;
    return binary && !binary->exports.empty() ? binary->exports.data() : nullptr;
}

const cb_resource* cb_binary_resources(const cb_binary* binary, size_t* count) {
    if (count != nullptr) *count = binary ? binary->resources.size() : 0;
    return binary && !binary->resources.empty() ? binary->resources.data() : nullptr;
}

const cb_symbol* cb_binary_symbols(const cb_binary* binary, size_t* count) {
    if (count != nullptr) *count = binary ? binary->symbols.size() : 0;
    return binary && !binary->symbols.empty() ? binary->symbols.data() : nullptr;
}

cb_status cb_binary_analyze(cb_binary* binary, const cb_work* work, size_t* found) {
    if (found != nullptr) *found = 0;
    return guarded("cb_binary_analyze", [&]() -> cb_status {
        if (const cb_status s = require_init("cb_binary_analyze"); s != CB_OK) return s;
        if (binary == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_analyze", "the binary is NULL");
        if (const cb_status s = Work::check("cb_binary_analyze", work); s != CB_OK) return s;
        if (binary->analyzed) return CB_OK;
        Work told(work);
        if (told.tell("analyze", 0, 1)) return told.cancelled("cb_binary_analyze", "nothing was added");
        const auto* pe = std::get_if<cb::formats::inspect::PeHeaders>(&binary->description.headers);
        std::size_t added = 0;
        if (pe != nullptr && pe->machine_id == 0x014C) added = analyze_pe(*binary);
        else if (std::holds_alternative<cb::formats::inspect::NeHeaders>(binary->description.headers)) added = analyze_ne(*binary);
        else
            return fail(CB_ERROR_UNSUPPORTED, "cb_binary_analyze",
                        std::format("{} ({} on {}) is not a kind of file this version analyzes (a 32-bit x86 PE, a 16-bit NE): its functions are the "
                                    "ones it names (cb_binary_function), and cb_binary_function_at takes any other address",
                                    binary->path, binary->description.format.value_or("not recognised"), binary->arch.empty() ? "no processor" : binary->arch));
        binary->analyzed = true;
        if (found != nullptr) *found = added;
        told.tell("analyze", 1, 1);   // (the work is done and kept: a stop asked for now changes nothing)
        return CB_OK;
    });
}

size_t cb_binary_function_count(const cb_binary* binary) { return binary ? binary->listed.size() : 0; }

const cb_function* cb_binary_function(const cb_binary* binary, size_t index) {
    return binary && index < binary->listed.size() ? binary->listed[index] : nullptr;
}

cb_status cb_binary_function_find(const cb_binary* binary, const char* name, const cb_function** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_binary_function_find", [&]() -> cb_status {
        if (binary == nullptr || name == nullptr || out == nullptr)
            return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_function_find", "the binary, the name or the out pointer is NULL");
        for (const cb_function& f : binary->functions)
            if (f.name == name) {
                *out = &f;
                return CB_OK;
            }
        return fail(CB_ERROR_NOT_FOUND, "cb_binary_function_find",
                    std::format("{} names no function {} (cb_binary_function lists the {} it has{}; cb_binary_function_at takes an address)",
                                binary->path, name, binary->listed.size(), binary->analyzed ? "" : ", cb_binary_analyze finds more"));
    });
}

cb_status cb_binary_function_at(cb_binary* binary, cb_address address, const cb_function** out) {
    if (out != nullptr) *out = nullptr;
    return guarded("cb_binary_function_at", [&]() -> cb_status {
        if (binary == nullptr || out == nullptr) return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_function_at", "the binary or the out pointer is NULL");
        if (address.style == CB_ADDRESS_NONE || address.style > CB_ADDRESS_LE_OBJECT)
            return fail(CB_ERROR_INVALID_ARGUMENT, "cb_binary_function_at", std::format("the address's style {} is not a place (cb_address_style)", address.style));
        for (const cb_function& f : binary->functions)
            if (same_address(f.address, address)) {
                *out = &f;
                return CB_OK;
            }
        // (named as the decompiler names a function it finds: sub_10001000, sub_10_0124)
        *out = &binary->functions.emplace_back(cb_function{binary, found_name(address), address});
        return CB_OK;
    });
}

const char* cb_function_name(const cb_function* function) { return function ? function->name.c_str() : ""; }

cb_address cb_function_address(const cb_function* function) { return function ? function->address : cb_address{0, 0, CB_ADDRESS_NONE}; }

cb_binary* cb_function_binary(const cb_function* function) { return function ? function->owner : nullptr; }

}  // extern "C"
