// files/kernel.hpp -- Core.dll as this program uses it: loaded once with the drivers beside it, its requests by name, and an open
// handle that closes itself. Loaded by hand rather than linked, so a program without the kernel still starts.
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "CbCore.h"
#include "core/dynlib.hpp"

namespace cb::files {

class Kernel {
public:
    // The kernel, loaded and started at the first call; null when it is not beside this code or does not start.
    static const Kernel* get();

    // The requests, as CbCore.h declares them.
    decltype(&CbCore_Initialize) Initialize;
    decltype(&CbCore_LoadDriver) LoadDriver;
    decltype(&CbCore_RegisterDriver) RegisterDriver;
    decltype(&CbCore_OpenObject) OpenObject;
    decltype(&CbCore_CloseHandle) CloseHandle;
    decltype(&CbCore_EnumerateDirectory) EnumerateDirectory;
    decltype(&CbCore_QueryDriverName) QueryDriverName;
    decltype(&CbCore_OpenImage) OpenImage;
    decltype(&CbCore_OpenImageBytes) OpenImageBytes;
    decltype(&CbCore_QueryImage) QueryImage;
    decltype(&CbCore_EnumerateSections) EnumerateSections;
    decltype(&CbCore_EnumerateFunctions) EnumerateFunctions;
    decltype(&CbCore_EnumerateImports) EnumerateImports;
    decltype(&CbCore_EnumerateResources) EnumerateResources;
    decltype(&CbCore_OpenVolume) OpenVolume;
    decltype(&CbCore_QueryVolume) QueryVolume;
    decltype(&CbCore_EnumerateEntries) EnumerateEntries;
    decltype(&CbCore_ReadEntry) ReadEntry;

    std::vector<std::string> driver_names() const;
    // The driver that serves an open module or volume.
    std::string driver_of(CbHandle handle) const;

private:
    explicit Kernel(const std::filesystem::path& folder);
    DynLib platform_, core_;
};

// A handle of the kernel's, closed with the object.
class Handle {
public:
    Handle(const Kernel& kernel, CbHandle handle) : kernel_(&kernel), handle_(handle) {}
    Handle(Handle&& other) noexcept : kernel_(other.kernel_), handle_(std::exchange(other.handle_, CB_INVALID_HANDLE)) {}
    Handle& operator=(Handle&&) = delete;
    ~Handle() {
        if (handle_ != CB_INVALID_HANDLE) kernel_->CloseHandle(handle_);
    }
    const Kernel& kernel() const { return *kernel_; }
    CbHandle get() const { return handle_; }

private:
    const Kernel* kernel_;
    CbHandle handle_;
};

// Whether CodeBreaker ships the driver of that name: its files are described by the readers the driver is made of.
bool is_own_driver(std::string_view name);

}  // namespace cb::files
