// DriverTable: registering drivers and choosing one for a file.
#include "DriverTable.hpp"

#include <cctype>
#include <cstring>

namespace Core {

std::string DriverEntryName(std::string_view dllFileName) {
    std::string_view stem = dllFileName.substr(0, dllFileName.rfind('.'));
    std::string name = "Cb";
    bool startOfPart = true;
    for (char c : stem) {
        if (c == '.') {
            startOfPart = true;
            continue;
        }
        unsigned char letter = static_cast<unsigned char>(c);
        name += static_cast<char>(startOfPart ? std::toupper(letter) : std::tolower(letter));
        startOfPart = false;
    }
    return name + "_DriverEntry";
}

DriverTable::~DriverTable() {
    for (const auto& driver : drivers_) {
        if (driver->module != nullptr) {
            CbPlatform_UnloadModule(driver->module);
        }
    }
}

CbStatus DriverTable::Register(CbDriverEntryRoutine entry, CbPlatformModuleHandle module, std::string& name) {
    auto driver = std::make_unique<LoadedDriver>();
    driver->dispatch.size = sizeof(CbDriverDispatch);
    CbStatus status = entry(&driver->dispatch);
    if (CB_FAILED(status)) {
        return status;
    }
    const CbDriverDispatch& dispatch = driver->dispatch;
    if (dispatch.version != CB_DRIVER_VERSION) {
        return CB_STATUS_REVISION_MISMATCH;
    }
    if (dispatch.Probe == nullptr || dispatch.OpenImage == nullptr || dispatch.QueryImage == nullptr ||
        dispatch.ListSections == nullptr || dispatch.ReadBytes == nullptr || dispatch.ListFunctions == nullptr ||
        dispatch.CloseImage == nullptr || dispatch.name[0] == '\0') {
        return CB_STATUS_INVALID_PARAMETER;
    }
    const void* terminator = std::memchr(dispatch.name, '\0', sizeof dispatch.name);
    name.assign(dispatch.name, terminator != nullptr ? static_cast<const char*>(terminator) - dispatch.name
                                                     : sizeof dispatch.name);
    for (const auto& loaded : drivers_) {
        if (name == loaded->dispatch.name) {
            return CB_STATUS_OBJECT_NAME_COLLISION;
        }
    }
    driver->module = module;
    drivers_.push_back(std::move(driver));
    return CB_STATUS_SUCCESS;
}

const CbDriverDispatch* DriverTable::Choose(const std::uint8_t* bytes, std::size_t size) const {
    const CbDriverDispatch* best = nullptr;
    std::uint32_t bestConfidence = 0;
    for (const auto& driver : drivers_) {
        std::uint32_t confidence = 0;
        if (CB_SUCCEEDED(driver->dispatch.Probe(bytes, size, &confidence)) && confidence > bestConfidence) {
            best = &driver->dispatch;
            bestConfidence = confidence;
        }
    }
    return best;
}

}  // namespace Core
