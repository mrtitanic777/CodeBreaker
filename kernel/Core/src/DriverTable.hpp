// DriverTable: the drivers Core has loaded, their dispatch tables, and the choice of driver for a file (Probe).
#pragma once

#include "CbDriver.h"
#include "CbPlatform.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Core {

// The entry point a driver DLL exports: "Cb" + its name without dots, each part capitalized, + "_DriverEntry".
// "Formats.Windows.dll" -> "CbFormatsWindows_DriverEntry".
std::string DriverEntryName(std::string_view dllFileName);

class DriverTable {
public:
    DriverTable() = default;
    ~DriverTable();
    DriverTable(const DriverTable&) = delete;
    DriverTable& operator=(const DriverTable&) = delete;

    // Calls `entry` and keeps the dispatch table it fills; `module` (may be null) is unloaded with the table.
    // CB_STATUS_OBJECT_NAME_COLLISION when a driver of that name is loaded already.
    CbStatus Register(CbDriverEntryRoutine entry, CbPlatformModuleHandle module, std::string& name);

    // The driver most sure that `bytes` are its format; null when none claims them.
    const CbDriverDispatch* Choose(const std::uint8_t* bytes, std::size_t size) const;
    // The driver most sure that the file at `path` holds volumes it reads; null when none claims it.
    const CbDriverDispatch* ChooseVolume(const char* path, const std::uint8_t* head, std::size_t headSize,
                                         std::uint64_t fileSize) const;

private:
    struct LoadedDriver {
        CbDriverDispatch dispatch{};
        CbPlatformModuleHandle module = nullptr;
    };
    std::vector<std::unique_ptr<LoadedDriver>> drivers_;
};

}  // namespace Core
