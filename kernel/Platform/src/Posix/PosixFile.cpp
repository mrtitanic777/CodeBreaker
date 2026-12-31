// Platform on POSIX: files (reads at any offset), modules, the program's folder and the files in a folder.
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <sys/stat.h>
#include <unistd.h>

#include "CbPlatform.h"

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

// A handle is the descriptor plus one: descriptor 0 is a valid file, a null handle is not.
CbPlatformFileHandle FromDescriptor(int descriptor) {
    return reinterpret_cast<CbPlatformFileHandle>(static_cast<std::intptr_t>(descriptor) + 1);
}

int ToDescriptor(CbPlatformFileHandle file) {
    return static_cast<int>(reinterpret_cast<std::intptr_t>(file) - 1);
}

CbStatus StatusOfLastError() {
    return errno == ENOENT || errno == ENOTDIR ? CB_STATUS_FILE_NOT_FOUND : CB_STATUS_IO_ERROR;
}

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

extern "C" CbStatus CB_CALL CbPlatform_OpenFile(const char* path, CbPlatformFileHandle* file) {
    if (path == nullptr || *path == '\0' || file == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    const int descriptor = open(path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return StatusOfLastError();
    }
    // (a folder opens for reading here; on Windows it does not)
    struct stat information{};
    if (fstat(descriptor, &information) != 0 || S_ISDIR(information.st_mode)) {
        close(descriptor);
        return CB_STATUS_IO_ERROR;
    }
    *file = FromDescriptor(descriptor);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_GetFileSize(CbPlatformFileHandle file, uint64_t* size) {
    if (file == nullptr || size == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    struct stat information{};
    if (fstat(ToDescriptor(file), &information) != 0) {
        return StatusOfLastError();
    }
    *size = static_cast<uint64_t>(information.st_size);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_ReadFile(CbPlatformFileHandle file, uint64_t offset, void* buffer, size_t size,
                                                size_t* bytesRead) {
    if (file == nullptr || (buffer == nullptr && size != 0) || bytesRead == nullptr || size > 0xFFFFFFFFu) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    size_t done = 0;
    while (done < size) {
        const ssize_t got = pread(ToDescriptor(file), static_cast<char*>(buffer) + done, size - done,
                                  static_cast<off_t>(offset + done));
        if (got < 0 && errno == EINTR) {
            continue;
        }
        if (got < 0) {
            return StatusOfLastError();
        }
        if (got == 0) {
            break;
        }
        done += static_cast<size_t>(got);
    }
    *bytesRead = done;
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_CloseFile(CbPlatformFileHandle file) {
    if (file == nullptr || close(ToDescriptor(file)) != 0) {
        return CB_STATUS_INVALID_HANDLE;
    }
    return CB_STATUS_SUCCESS;
}

namespace {

using GetPartName = const char*(CB_CALL*)(uint32_t index);

GetPartName FindPartNames() {
    void* const program = dlopen(nullptr, RTLD_NOW);
    return program == nullptr ? nullptr : reinterpret_cast<GetPartName>(dlsym(program, "CbProgram_GetPartName"));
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
    if (path == nullptr || *path == '\0' || module == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    void* loaded = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (loaded == nullptr && access(path, F_OK) != 0 && IsProgramPart(path)) {
        loaded = dlopen(nullptr, RTLD_NOW);
    }
    if (loaded == nullptr) {
        return access(path, F_OK) == 0 ? CB_STATUS_IO_ERROR : CB_STATUS_FILE_NOT_FOUND;
    }
    *module = reinterpret_cast<CbPlatformModuleHandle>(loaded);
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_GetModuleSymbol(CbPlatformModuleHandle module, const char* name, void** address) {
    if (module == nullptr || name == nullptr || address == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    void* found = dlsym(reinterpret_cast<void*>(module), name);
    if (found == nullptr) {
        return CB_STATUS_SYMBOL_NOT_FOUND;
    }
    *address = found;
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_KeepModuleLoaded(const void* address) {
    Dl_info module = {};
    if (address == nullptr || dladdr(address, &module) == 0) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    // (never closed, so its count never reaches zero)
    return dlopen(module.dli_fname, RTLD_NOW | RTLD_LOCAL) != nullptr ? CB_STATUS_SUCCESS : CB_STATUS_IO_ERROR;
}

extern "C" CbStatus CB_CALL CbPlatform_UnloadModule(CbPlatformModuleHandle module) {
    if (module == nullptr || dlclose(reinterpret_cast<void*>(module)) != 0) {
        return CB_STATUS_INVALID_HANDLE;
    }
    return CB_STATUS_SUCCESS;
}

extern "C" CbStatus CB_CALL CbPlatform_GetProgramFolder(char* path, size_t capacity, size_t* required) {
    std::vector<char> buffer(256);
    ssize_t length = 0;
    // (a link's text that fills the buffer may have been cut)
    while ((length = readlink("/proc/self/exe", buffer.data(), buffer.size())) == static_cast<ssize_t>(buffer.size())) {
        buffer.resize(buffer.size() * 2);
    }
    if (length <= 0) {
        return CB_STATUS_IO_ERROR;
    }
    const std::string program(buffer.data(), static_cast<std::size_t>(length));
    return CopyOut(program.substr(0, program.find_last_of('/')), path, capacity, required);
}

extern "C" CbStatus CB_CALL CbPlatform_FindFiles(const char* folder, const char* pattern, uint32_t index, char* name,
                                                 size_t capacity, size_t* required) {
    if (folder == nullptr || pattern == nullptr) {
        return CB_STATUS_INVALID_PARAMETER;
    }
    DIR* listing = opendir(folder);
    if (listing == nullptr) {
        return StatusOfLastError();
    }
    std::vector<std::string> names;
    while (const dirent* entry = readdir(listing)) {
        struct stat information{};
        if (fnmatch(pattern, entry->d_name, 0) == 0 && fstatat(dirfd(listing), entry->d_name, &information, 0) == 0 &&
            !S_ISDIR(information.st_mode)) {
            names.emplace_back(entry->d_name);
        }
    }
    closedir(listing);
    std::sort(names.begin(), names.end());
    if (index >= names.size()) {
        return CB_STATUS_NO_MORE_ENTRIES;
    }
    return CopyOut(names[index], name, capacity, required);
}
