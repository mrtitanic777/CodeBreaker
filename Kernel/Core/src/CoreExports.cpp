// The exports of Core.dll: each checks its arguments, finds the object manager and calls it. No exception crosses
// the boundary (rule 4): running out of memory becomes CB_STATUS_NO_MEMORY.
#include "CbCore.h"
#include "ExportGate.hpp"

#include <cstring>
#include <memory>
#include <mutex>
#include <string>

namespace {

std::mutex startLock;
int startCount = 0;
std::unique_ptr<Core::ObjectManager> manager;

// Copies `text` and its terminator to a caller's buffer of `capacity` bytes.
CbStatus CopyOut(const std::string& text, char* buffer, size_t capacity, size_t* required) {
    if (required != nullptr) {
        *required = text.size() + 1;
    }
    if (buffer == nullptr || capacity < text.size() + 1) {
        return CB_STATUS_BUFFER_TOO_SMALL;
    }
    std::memcpy(buffer, text.c_str(), text.size() + 1);
    return CB_STATUS_SUCCESS;
}

}  // namespace

Core::ObjectManager* Core::CurrentManager() {
    return manager.get();
}

using Core::WithManager;

extern "C" CbStatus CB_CALL CbCore_Initialize(void) {
    try {
        std::lock_guard guard(startLock);
        if (startCount == 0) {
            manager = std::make_unique<Core::ObjectManager>();
        }
        ++startCount;
        return CB_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CB_STATUS_NO_MEMORY;
    }
}

extern "C" CbStatus CB_CALL CbCore_Shutdown(void) {
    std::lock_guard guard(startLock);
    if (startCount == 0) {
        return CB_STATUS_NOT_INITIALIZED;
    }
    if (--startCount == 0) {
        manager.reset();
    }
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbCore_GetVersion(uint32_t* version) {
    if (version == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    *version = CB_CORE_VERSION;
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbCore_RegisterObjectType(const char* typeName, const char* ownerBinary) {
    if (typeName == nullptr || ownerBinary == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) { return objects.RegisterType(typeName, ownerBinary); });
}

extern "C" CbStatus CB_CALL CbCore_CreateObject(const char* path, const char* typeName, uint32_t flags,
                                                CbHandle* handle) {
    if (path == nullptr || typeName == nullptr || handle == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) { return objects.Create(path, typeName, flags, *handle); });
}

extern "C" CbStatus CB_CALL CbCore_OpenObject(const char* path, CbHandle* handle) {
    if (path == nullptr || handle == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) { return objects.Open(path, *handle); });
}

extern "C" CbStatus CB_CALL CbCore_DuplicateHandle(CbHandle handle, CbHandle* duplicate) {
    if (duplicate == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) { return objects.Duplicate(handle, *duplicate); });
}

extern "C" CbStatus CB_CALL CbCore_CloseHandle(CbHandle handle) {
    return WithManager([&](Core::ObjectManager& objects) { return objects.Close(handle); });
}

extern "C" CbStatus CB_CALL CbCore_MakeTemporary(CbHandle handle) {
    return WithManager([&](Core::ObjectManager& objects) { return objects.MakeTemporary(handle); });
}

extern "C" CbStatus CB_CALL CbCore_QueryObject(CbHandle handle, CbObjectInfo* info) {
    if (info == nullptr || info->size < sizeof(CbObjectInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) { return objects.Query(handle, *info); });
}

extern "C" CbStatus CB_CALL CbCore_QueryObjectByPath(const char* path, CbObjectInfo* info) {
    if (path == nullptr || info == nullptr || info->size < sizeof(CbObjectInfo)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return WithManager([&](Core::ObjectManager& objects) { return objects.QueryByPath(path, *info); });
}

extern "C" CbStatus CB_CALL CbCore_QueryObjectPath(CbHandle handle, char* path, size_t capacity, size_t* required) {
    return WithManager([&](Core::ObjectManager& objects) {
        std::string text;
        CbStatus status = objects.QueryPath(handle, text);
        return CB_FAILED(status) ? status : CopyOut(text, path, capacity, required);
    });
}

extern "C" CbStatus CB_CALL CbCore_EnumerateDirectory(CbHandle handle, uint32_t index, char* name, size_t capacity,
                                                      size_t* required) {
    return WithManager([&](Core::ObjectManager& objects) {
        std::string text;
        CbStatus status = objects.Enumerate(handle, index, text);
        return status != CB_STATUS_SUCCESS ? status : CopyOut(text, name, capacity, required);
    });
}

extern "C" CbStatus CB_CALL CbCore_QueryDriverName(CbHandle object, char* name, size_t capacity, size_t* required) {
    return WithManager([&](Core::ObjectManager& objects) {
        auto copy = [&](auto& body) { return CopyOut(body.driver->name, name, capacity, required); };
        CbStatus status = objects.WithImage(object, copy);
        return status == CB_STATUS_OBJECT_TYPE_MISMATCH ? objects.WithVolume(object, copy) : status;
    });
}
