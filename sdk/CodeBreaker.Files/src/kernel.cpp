// files/kernel.cpp -- loading CodeBreaker.dll, the kernel behind it and the drivers beside it.
#include "files/kernel.hpp"

#include <algorithm>
#include <array>
#include <system_error>

#include "core/fs.hpp"
#include "core/parts.hpp"
#include "core/sys.hpp"
#include "core/text.hpp"

namespace cb::files {
namespace {

constexpr std::string_view kLibraryExtension = sys::kWindows ? ".dll" : ".so";

DynLib component(const std::filesystem::path& folder, std::string_view name) {
    return DynLib::load(folder / fs::from_text(std::string(name) + std::string(kLibraryExtension)));
}

// The folder this code was loaded from: the program's, or cbsdk.dll's.
std::filesystem::path own_folder() {
    const std::filesystem::path file = sys::module_file(reinterpret_cast<const void*>(&own_folder));
    return (file.empty() ? fs::executable_path() : file).parent_path();
}

// A text a request copies out: asked for its size when the buffer is too small.
template <class Request>
bool read_text(Request request, std::string& out) {
    std::vector<char> buffer(256);
    std::size_t required = 0;
    CbStatus status = request(buffer.data(), buffer.size(), &required);
    if (status == CB_STATUS_BUFFER_TOO_SMALL) {
        buffer.resize(required);
        status = request(buffer.data(), buffer.size(), &required);
    }
    if (status != CB_STATUS_SUCCESS) return false;
    out = buffer.data();
    return true;
}

}  // namespace

// (Platform and Core first, by their full paths: what the next one needs is then loaded, wherever the program was started from)
Kernel::Kernel(const std::filesystem::path& folder) : platform_(component(folder, "Platform")), core_(component(folder, "Core")),
      door_(component(folder, "CodeBreaker")) {
#define CB_REQUEST(manager, name) name = door_.function<decltype(name)>(#manager #name)
    CB_REQUEST(Ke, Initialize);
    CB_REQUEST(Io, LoadDriver);
    CB_REQUEST(Io, RegisterDriver);
    CB_REQUEST(Ob, OpenObject);
    CB_REQUEST(Ob, CloseHandle);
    CB_REQUEST(Ob, EnumerateDirectory);
    CB_REQUEST(Io, QueryDriverName);
    CB_REQUEST(Io, OpenImage);
    CB_REQUEST(Io, OpenImageBytes);
    CB_REQUEST(Io, QueryImage);
    CB_REQUEST(Io, EnumerateSections);
    CB_REQUEST(Io, EnumerateFunctions);
    CB_REQUEST(Io, EnumerateImports);
    CB_REQUEST(Io, EnumerateResources);
    CB_REQUEST(Io, OpenVolume);
    CB_REQUEST(Io, QueryVolume);
    CB_REQUEST(Io, EnumerateEntries);
    CB_REQUEST(Io, ReadEntry);
    CB_REQUEST(Em, OpenMachine);
    CB_REQUEST(Em, QueryMachine);
    CB_REQUEST(Em, EnumerateRegisters);
    CB_REQUEST(Em, ReadRegister);
    CB_REQUEST(Em, WriteRegister);
    CB_REQUEST(Em, SetProgramCounter);
    CB_REQUEST(Em, ReadMemory);
    CB_REQUEST(Em, WriteMemory);
    CB_REQUEST(Em, RunMachine);
    CB_REQUEST(Em, SetTraceRoutine);
    CB_REQUEST(Em, SetMemoryRoutines);
#undef CB_REQUEST
    if (CB_FAILED(Initialize())) throw IoError("Core", 0, "the kernel did not start");
    // (an add-on goes before the drivers that come with CodeBreaker, as CbSdk_LoadDrivers has it)
    std::vector<std::filesystem::path> found, added;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder / "Addons", ec))
        if (text::iequals(fs::to_text(entry.path().extension()), kLibraryExtension)) added.push_back(entry.path());
    std::ranges::sort(added);
    for (const std::filesystem::path& driver : added) LoadDriver(fs::to_text(driver).c_str());
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        const std::string name = fs::to_text(entry.path().filename());
        if (name.starts_with("Formats.") && name.ends_with(kLibraryExtension)) found.push_back(entry.path());
    }
    for (const std::string& part : parts::names())
        if (const std::filesystem::path driver = folder / fs::from_text(part); part.starts_with("Formats.") && std::ranges::find(found, driver) == found.end())
            found.push_back(driver);
    std::ranges::sort(found);
    // (one that is loaded already, by the shell, or that will not load is left out)
    for (const std::filesystem::path& driver : found) LoadDriver(fs::to_text(driver).c_str());
}

const Kernel* Kernel::get() {
    // (never destroyed: the drivers stay loaded until the process ends)
    static const Kernel* const kernel = []() -> const Kernel* {
        try {
            return new Kernel(own_folder());
        } catch (const std::exception&) {   // not beside this code, or an older one
            return nullptr;
        }
    }();
    return kernel;
}

std::vector<std::string> Kernel::driver_names() const {
    std::vector<std::string> out;
    CbHandle opened = CB_INVALID_HANDLE;
    if (CB_FAILED(OpenObject("\\Drivers", &opened))) return out;
    const Handle folder(*this, opened);
    std::string name;
    for (std::uint32_t i = 0; read_text([&](char* text, std::size_t size, std::size_t* required) {
             return EnumerateDirectory(folder.get(), i, text, size, required);
         }, name); ++i)
        out.push_back(name);
    return out;
}

std::string Kernel::driver_of(CbHandle handle) const {
    std::string name;
    read_text([&](char* text, std::size_t size, std::size_t* required) { return QueryDriverName(handle, text, size, required); }, name);
    return name;
}

bool is_own_driver(std::string_view name) {
    static constexpr std::array<std::string_view, 5> kOwn{"Formats.Archives.dll", "Formats.Consoles.dll", "Formats.Media.dll",
                                                          "Formats.Windows.dll", "Formats.Xbox.dll"};
    return std::ranges::find(kOwn, name) != kOwn.end();
}

}  // namespace cb::files
