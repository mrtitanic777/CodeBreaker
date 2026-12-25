// files/kernel.hpp -- the kernel as this program uses it, through CodeBreaker.dll: loaded once with the drivers beside it, its requests by name, and an open
// handle that closes itself. Loaded by hand rather than linked, so a program without the kernel still starts.
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "CbCore.h"
#include "CbEmulator.h"
#include "core/dynlib.hpp"

namespace cb::files {

class Kernel {
public:
    // The kernel, loaded and started at the first call; null when it is not beside this code or does not start.
    static const Kernel* get();

    // The requests, as CbCore.h and CbEmulator.h declare them.
    decltype(&KeInitialize) Initialize;
    decltype(&IoLoadDriver) LoadDriver;
    decltype(&IoRegisterDriver) RegisterDriver;
    decltype(&ObOpenObject) OpenObject;
    decltype(&ObCloseHandle) CloseHandle;
    decltype(&ObEnumerateDirectory) EnumerateDirectory;
    decltype(&IoQueryDriverName) QueryDriverName;
    decltype(&IoOpenImage) OpenImage;
    decltype(&IoOpenImageBytes) OpenImageBytes;
    decltype(&IoQueryImage) QueryImage;
    decltype(&IoEnumerateSections) EnumerateSections;
    decltype(&IoEnumerateFunctions) EnumerateFunctions;
    decltype(&IoEnumerateImports) EnumerateImports;
    decltype(&IoEnumerateResources) EnumerateResources;
    decltype(&IoOpenVolume) OpenVolume;
    decltype(&IoQueryVolume) QueryVolume;
    decltype(&IoEnumerateEntries) EnumerateEntries;
    decltype(&IoReadEntry) ReadEntry;
    decltype(&EmOpenMachine) OpenMachine;
    decltype(&EmQueryMachine) QueryMachine;
    decltype(&EmEnumerateRegisters) EnumerateRegisters;
    decltype(&EmReadRegister) ReadRegister;
    decltype(&EmWriteRegister) WriteRegister;
    decltype(&EmSetProgramCounter) SetProgramCounter;
    decltype(&EmReadMemory) ReadMemory;
    decltype(&EmWriteMemory) WriteMemory;
    decltype(&EmRunMachine) RunMachine;
    decltype(&EmSetTraceRoutine) SetTraceRoutine;
    decltype(&EmSetMemoryRoutines) SetMemoryRoutines;

    std::vector<std::string> driver_names() const;
    // The driver that serves an open module or volume.
    std::string driver_of(CbHandle handle) const;

private:
    explicit Kernel(const std::filesystem::path& folder);
    DynLib platform_, core_, door_;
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
