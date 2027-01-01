// CbSdk_LoadDrivers: the add-ons and every Formats.*.dll of a folder, loaded into Core.
#include "CbPlatform.h"
#include "CodeBreaker.h"

#include <string>
#include <vector>

namespace {

// Every file of `folder` that fits `pattern` and is a driver. NO_MORE_ENTRIES at the end of the list is success; a folder that is not there is not.
CbStatus LoadEvery(const std::string& folder, const char* pattern, uint32_t* loaded) {
    std::vector<char> name(256);
    for (uint32_t index = 0;; ++index) {
        size_t required = 0;
        CbStatus status = CbPlatform_FindFiles(folder.c_str(), pattern, index, name.data(), name.size(), &required);
        if (status == CB_STATUS_BUFFER_TOO_SMALL) {
            name.resize(required);
            status = CbPlatform_FindFiles(folder.c_str(), pattern, index, name.data(), name.size(), &required);
        }
        if (status == CB_STATUS_NO_MORE_ENTRIES) {
            return CB_STATUS_SUCCESS;
        }
        if (CB_FAILED(status)) {
            return status;
        }
        if (CB_SUCCEEDED(IoLoadDriver((folder + "/" + name.data()).c_str()))) {
            ++*loaded;
        }
    }
}

}  // namespace

extern "C" CbStatus CbSdk_LoadDrivers(const char* folder, uint32_t* loaded) {
    if (folder == nullptr || loaded == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *loaded = 0;
    // The add-ons go first: of two drivers with one name the first stays, and of two as sure of a file the first gets it. Most people have none.
    for (const char* const pattern : {"*.dll", "*.so"}) {
        (void)LoadEvery(std::string(folder) + "/Addons", pattern, loaded);
    }
    // (those that are parts of the program itself)
    for (uint32_t index = 0; const char* const part = CbPlatform_GetProgramPart(index); ++index) {
        if (std::string(part).starts_with("Formats.") && CB_SUCCEEDED(IoLoadDriver((std::string(folder) + "/" + part).c_str()))) {
            ++*loaded;
        }
    }
    return LoadEvery(folder, "Formats.*.dll", loaded);
}
