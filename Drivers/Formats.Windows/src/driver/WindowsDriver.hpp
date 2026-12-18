// The Windows family driver (Formats.Windows.dll): its formats each fill a dispatch table of their own, and the
// family's entry point (WindowsDriver.cpp) routes Core's requests to the one that opened the image.
#pragma once

#include "CbDriver.h"

#include <cstdint>
#include <string>
#include <vector>

// What every format of the family keeps for the version-2 requests, read when the image opens.
namespace FormatsWindows {

struct ImportEntry {
    std::uint32_t flags = 0;  // CB_IMPORT_*
    std::uint32_t ordinal = 0;
    std::uint64_t address = 0;
    std::string module;
    std::string name;
};
struct RelocationEntry {
    std::uint32_t kind = CB_RELOCATION_OTHER;
    std::uint64_t address = 0;
};
struct ResourceEntry {
    std::uint32_t typeId = 0, nameId = 0, language = 0;
    std::uint64_t fileOffset = 0, fileSize = 0, address = 0;
    std::string type, name;
};
struct ImageTables {
    std::vector<ImportEntry> imports;
    std::vector<RelocationEntry> relocations;
    std::vector<ResourceEntry> resources;
};

// The requests over a format's tables (WindowsDriver.cpp).
CbStatus ListImport(const ImageTables& tables, std::uint32_t index, CbImportInfo* import);
CbStatus ListRelocation(const ImageTables& tables, std::uint32_t index, CbRelocationInfo* relocation);
CbStatus ListResource(const ImageTables& tables, std::uint32_t index, CbResourceInfo* resource);

}  // namespace FormatsWindows

namespace FormatsPe {
CbStatus FillDispatch(CbDriverDispatch* dispatch);
}
namespace FormatsNe {
CbStatus FillDispatch(CbDriverDispatch* dispatch);
}
