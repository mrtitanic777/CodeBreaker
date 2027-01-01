// Platform on Windows: files (UTF-8 paths, reads at any offset) and modules.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "CbPlatform.h"

#include <string>

namespace {

// UTF-8 to the UTF-16 Windows takes; empty when `text` is not valid UTF-8.
std::wstring Widen(const char* text) {
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide.data(), length);
    wide.pop_back();  // the terminator MultiByteToWideChar counted
    return wide;
}

HANDLE ToHandle(CbPlatformFileHandle file) {
    return reinterpret_cast<HANDLE>(file);
}

CbStatus StatusOfLastError() {
    DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_MOD_NOT_FOUND) {
        return CB_STATUS_FILE_NOT_FOUND;
    }
    return CB_STATUS_IO_ERROR;
}

}  // namespace

extern "C" CbStatus CB_CALL CbPlatform_OpenFile(const char* path, CbPlatformFileHandle* file) {
    if (path == nullptr || file == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::wstring wide = Widen(path);
    if (wide.empty()) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    HANDLE handle = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return StatusOfLastError();
    }
    *file = reinterpret_cast<CbPlatformFileHandle>(handle);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_GetFileSize(CbPlatformFileHandle file, uint64_t* size) {
    LARGE_INTEGER length{};
    if (file == nullptr || size == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    if (!GetFileSizeEx(ToHandle(file), &length)) {
        return StatusOfLastError();
    }
    *size = static_cast<uint64_t>(length.QuadPart);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_ReadFile(CbPlatformFileHandle file, uint64_t offset, void* buffer, size_t size,
                                                size_t* bytesRead) {
    if (file == nullptr || (buffer == nullptr && size != 0) || bytesRead == nullptr || size > 0xFFFFFFFFu) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    OVERLAPPED position{};
    position.Offset = static_cast<DWORD>(offset);
    position.OffsetHigh = static_cast<DWORD>(offset >> 32);
    DWORD read = 0;
    if (!ReadFile(ToHandle(file), buffer, static_cast<DWORD>(size), &read, &position) &&
        GetLastError() != ERROR_HANDLE_EOF) {
        return StatusOfLastError();
    }
    *bytesRead = read;
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_CloseFile(CbPlatformFileHandle file) {
    if (file == nullptr || !CloseHandle(ToHandle(file))) {
        return CB_STATUS_INVALID_HANDLE;
    }
    return CB_STATUS_SUCCESS;
}

namespace {

using GetPartName = const char*(CB_CALL*)(uint32_t index);

GetPartName FindPartNames() {
    return reinterpret_cast<GetPartName>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(nullptr), "CbProgram_GetPartName")));
}

bool IsProgramPart(const std::string& path) {
    const std::string name = path.substr(path.find_last_of("\\/") + 1);
    for (uint32_t index = 0; const char* const part = CbPlatform_GetProgramPart(index); ++index) {
        if (name == part) {
            return true;
        }
    }
    return false;
}

}  // namespace

extern "C" const char* CB_CALL CbPlatform_GetProgramPart(uint32_t index) {
    static const GetPartName name = FindPartNames();
    return name == nullptr ? nullptr : name(index);
}

extern "C" CbStatus CB_CALL CbPlatform_LoadModule(const char* path, CbPlatformModuleHandle* module) {
    if (path == nullptr || module == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    std::wstring wide = Widen(path);
    HMODULE loaded = wide.empty() ? nullptr : LoadLibraryExW(wide.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (loaded == nullptr) {
        const CbStatus status = wide.empty() ? CB_STATUS_INVALID_PARAMETER : StatusOfLastError();
        if (status != CB_STATUS_FILE_NOT_FOUND || !IsProgramPart(path) || !GetModuleHandleExW(0, nullptr, &loaded)) {
            return status;
        }
    }
    *module = reinterpret_cast<CbPlatformModuleHandle>(loaded);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_GetModuleSymbol(CbPlatformModuleHandle module, const char* name, void** address) {
    if (module == nullptr || name == nullptr || address == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    FARPROC found = GetProcAddress(reinterpret_cast<HMODULE>(module), name);
    if (found == nullptr) {
        return CB_STATUS_SYMBOL_NOT_FOUND;
    }
    *address = reinterpret_cast<void*>(found);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_KeepModuleLoaded(const void* address) {
    HMODULE module = nullptr;
    if (address == nullptr ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            static_cast<LPCWSTR>(address), &module)) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_UnloadModule(CbPlatformModuleHandle module) {
    if (module == nullptr || !FreeLibrary(reinterpret_cast<HMODULE>(module))) {
        return CB_STATUS_INVALID_HANDLE;
    }
    return CB_STATUS_SUCCESS;
}
