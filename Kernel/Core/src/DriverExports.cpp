// The exports for drivers and images: load or register a driver, open a file as a module, and the requests Core
// routes to the module's driver.
#include "CbCore.h"
#include "DriverTable.hpp"
#include "ExportGate.hpp"
#include "ImageFile.hpp"

#include <string>
#include <string_view>

using Core::WithManager;

namespace {

// The last part of a path, after its last '\' or '/'.
std::string_view FileName(std::string_view path) {
    std::size_t slash = path.find_last_of("\\/");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

}  // namespace

extern "C" CbStatus CB_CALL CbCore_RegisterDriver(CbDriverEntryRoutine entry) {
    return WithManager([&](Core::ObjectManager& objects) { return objects.RegisterDriver(entry, nullptr); });
}

extern "C" CbStatus CB_CALL CbCore_LoadDriver(const char* path) {
    if (path == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        CbPlatformModuleHandle module = nullptr;
        CbStatus status = CbPlatform_LoadModule(path, &module);
        if (CB_FAILED(status)) {
            return status;
        }
        void* entry = nullptr;
        status = CbPlatform_GetModuleSymbol(module, Core::DriverEntryName(FileName(path)).c_str(), &entry);
        if (CB_SUCCEEDED(status)) {
            status = objects.RegisterDriver(reinterpret_cast<CbDriverEntryRoutine>(entry), module);
        }
        if (CB_FAILED(status)) {
            CbPlatform_UnloadModule(module);
        }
        return status;
    });
}

extern "C" CbStatus CB_CALL CbCore_OpenImage(const char* path, uint32_t flags, CbHandle* module) {
    if (path == nullptr || module == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        std::vector<std::uint8_t> bytes;
        CbStatus status = Core::ReadImageFile(path, bytes);
        return CB_FAILED(status) ? status : objects.OpenImage(FileName(path), std::move(bytes), flags, *module);
    });
}

extern "C" CbStatus CB_CALL CbCore_OpenImageBytes(const char* name, const void* bytes, size_t size, uint32_t flags,
                                                  CbHandle* module) {
    if (name == nullptr || (bytes == nullptr && size != 0) || module == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        const auto* first = static_cast<const std::uint8_t*>(bytes);
        return objects.OpenImage(FileName(name), std::vector<std::uint8_t>(first, first + size), flags, *module);
    });
}

extern "C" CbStatus CB_CALL CbCore_QueryImage(CbHandle module, CbImageInfo* info) {
    if (info == nullptr || info->size < sizeof(CbImageInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithImage(module, [&](Core::ImageBody& body) { return body.driver->QueryImage(body.image, info); });
    });
}

extern "C" CbStatus CB_CALL CbCore_EnumerateSections(CbHandle module, uint32_t index, CbSectionInfo* section) {
    if (section == nullptr || section->size < sizeof(CbSectionInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithImage(module, [&](Core::ImageBody& body) {
            return body.driver->ListSections(body.image, index, section);
        });
    });
}

extern "C" CbStatus CB_CALL CbCore_ReadImage(CbHandle module, uint64_t address, void* buffer, size_t size,
                                             size_t* bytesRead) {
    if ((buffer == nullptr && size != 0) || bytesRead == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithImage(module, [&](Core::ImageBody& body) {
            return body.driver->ReadBytes(body.image, address, buffer, size, bytesRead);
        });
    });
}

extern "C" CbStatus CB_CALL CbCore_EnumerateFunctions(CbHandle module, uint32_t index, CbFunctionInfo* function) {
    if (function == nullptr || function->size < sizeof(CbFunctionInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithImage(module, [&](Core::ImageBody& body) {
            return body.driver->ListFunctions(body.image, index, function);
        });
    });
}

extern "C" CbStatus CB_CALL CbCore_EnumerateImports(CbHandle module, uint32_t index, CbImportInfo* import) {
    if (import == nullptr || import->size < sizeof(CbImportInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithImage(module, [&](Core::ImageBody& body) {
            return body.driver->ListImports == nullptr ? CB_STATUS_NOT_IMPLEMENTED
                                                  : body.driver->ListImports(body.image, index, import);
        });
    });
}

extern "C" CbStatus CB_CALL CbCore_EnumerateRelocations(CbHandle module, uint32_t index, CbRelocationInfo* relocation) {
    if (relocation == nullptr || relocation->size < sizeof(CbRelocationInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithImage(module, [&](Core::ImageBody& body) {
            return body.driver->ListRelocations == nullptr ? CB_STATUS_NOT_IMPLEMENTED
                                                  : body.driver->ListRelocations(body.image, index, relocation);
        });
    });
}

extern "C" CbStatus CB_CALL CbCore_EnumerateResources(CbHandle module, uint32_t index, CbResourceInfo* resource) {
    if (resource == nullptr || resource->size < sizeof(CbResourceInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) {
        return objects.WithImage(module, [&](Core::ImageBody& body) {
            return body.driver->ListResources == nullptr ? CB_STATUS_NOT_IMPLEMENTED
                                                  : body.driver->ListResources(body.image, index, resource);
        });
    });
}
