// CbSdk_LoadDrivers: every Formats.*.dll in a folder, loaded into Core.
#include "CbPlatform.h"
#include "CodeBreaker.h"

#include <string>
#include <vector>

extern "C" CbStatus CbSdk_LoadDrivers(const char* folder, uint32_t* loaded) {
    if (folder == nullptr || loaded == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *loaded = 0;
    // (those that are parts of the program itself)
    for (uint32_t index = 0; const char* const part = CbPlatform_GetProgramPart(index); ++index) {
        if (std::string(part).starts_with("Formats.") && CB_SUCCEEDED(IoLoadDriver((std::string(folder) + "/" + part).c_str()))) {
            ++*loaded;
        }
    }
    std::vector<char> name(256);
    for (uint32_t index = 0;; ++index) {
        size_t required = 0;
        CbStatus status = CbPlatform_FindFiles(folder, "Formats.*.dll", index, name.data(), name.size(), &required);
        if (status == CB_STATUS_BUFFER_TOO_SMALL) {
            name.resize(required);
            status = CbPlatform_FindFiles(folder, "Formats.*.dll", index, name.data(), name.size(), &required);
        }
        if (status == CB_STATUS_NO_MORE_ENTRIES) {
            return CB_STATUS_SUCCESS;
        }
        if (CB_FAILED(status)) {
            return status;
        }
        std::string path = std::string(folder) + "/" + name.data();
        if (CB_SUCCEEDED(IoLoadDriver(path.c_str()))) {
            ++*loaded;
        }
    }
}
