// The PSP: an unencrypted program (formats/psp.hpp): an Allegrex ELF (`.elf`, linked at $08804000), a relocatable module
// (`.prx`, type $FFA0, linked at 0 for the loader to place) or the EBOOT.PBP whose DATA.PSP is one of those. Each loadable
// segment is a section at its virtual address, the ELF's entry point is the entry, and the module's exported functions are
// its functions. A `~PSP` module (encrypted, bare or in a PBP) is not a program here: the reader gives nothing for it.
#include "ConsoleImage.hpp"

#include "formats/psp.hpp"

#include <algorithm>
#include <cstring>
#include <string>

namespace FormatsConsoles {
namespace {

constexpr std::uint32_t kPtLoad = 1;
constexpr std::uint32_t kPfExecute = 1, kPfWrite = 2;
constexpr std::size_t kPbpModule = 6, kPbpModuleEnd = 7;   // DATA.PSP's offset in the PBP's table, and the next file's

bool IsAllegrex(cb::ByteView head) {
    if (head.size() < 40 || !cb::formats::mips_elf::probe_header(head)) {
        return false;
    }
    const std::uint32_t flags = static_cast<std::uint32_t>(head[36]) | static_cast<std::uint32_t>(head[37]) << 8 |
                                static_cast<std::uint32_t>(head[38]) << 16 | static_cast<std::uint32_t>(head[39]) << 24;
    return cb::formats::mips_elf::machine_of(flags) == cb::formats::mips_elf::kMachAllegrex;
}

bool IsPbp(cb::ByteView file) {
    return file.size() >= cb::formats::psp::kPbpHeaderSize && std::memcmp(file.data(), "\0PBP", 4) == 0;
}

// Where the module starts in the file, and how long it is: the file itself, or a PBP's DATA.PSP. {0, 0} when the file holds none.
struct Module {
    std::size_t offset = 0;
    std::size_t size = 0;
};

Module ModuleOf(cb::ByteView file) {
    if (IsAllegrex(file)) {
        return {0, file.size()};
    }
    if (!IsPbp(file)) {
        return {};
    }
    const auto offsets = cb::formats::psp::pbp_offsets(file);
    if (!offsets) {
        return {};
    }
    const std::size_t from = (*offsets)[kPbpModule];
    const std::size_t to = std::max<std::size_t>((*offsets)[kPbpModuleEnd], from);
    const std::size_t end = to > from ? to : file.size();
    if (from >= file.size() || !IsAllegrex(file.subspan(from, std::min<std::size_t>(64, file.size() - from)))) {
        return {};
    }
    return {from, end - from};
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    return ModuleOf(cb::ByteView(bytes, size)).size != 0 ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const cb::ByteView file(bytes, size);
    const Module module = ModuleOf(file);
    if (module.size == 0) {
        throw ConsoleFormatError();   // not an Allegrex ELF, nor a PBP holding one (an encrypted ~PSP module too)
    }
    const auto elf = cb::formats::mips_elf::parse(file.subspan(module.offset, module.size));
    ConsoleImage image;
    image.format = "PSP";
    image.machine = "Allegrex";
    image.addressBits = 32;
    if (module.offset != 0) {
        const auto offsets = cb::formats::psp::pbp_offsets(file);
        image.name = cb::formats::psp::sfo_value(file.subspan((*offsets)[0], (*offsets)[1] - (*offsets)[0]), "TITLE").value_or("");
    }
    if (image.name.empty()) {
        image.name = cb::formats::psp::module_info(elf).name;
    }
    std::size_t index = 0;
    for (const auto& header : elf.program_headers) {
        if (header.type != kPtLoad) {
            continue;
        }
        const bool code = (header.flags & kPfExecute) != 0;
        const std::uint32_t flags = code ? CB_SECTION_CODE | CB_SECTION_READABLE | CB_SECTION_EXECUTABLE
                                         : CB_SECTION_DATA | CB_SECTION_READABLE | ((header.flags & kPfWrite) != 0 ? CB_SECTION_WRITABLE : 0u);
        image.sections.push_back({(code ? "text " : "data ") + std::to_string(index++), header.vaddr, header.memsz,
                                  module.offset + header.offset, header.filesz, flags});
    }
    image.entryPoint = elf.entry;
    image.functions.push_back({elf.entry, "entry", true});
    for (const auto& exported : cb::formats::psp::exports(elf)) {
        const bool known = std::any_of(image.functions.begin(), image.functions.end(),
                                       [&](const ConsoleFunction& f) { return f.address == exported.address; });
        if (!exported.variable && !known) {
            image.functions.push_back({exported.address, exported.name, false});
        }
    }
    return image;
}

const ConsoleFormat Format{"PSP", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
