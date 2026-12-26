// Formats.Windows.dll on real files, through Core: Windows 95's LZ32.DLL (PE) and Windows 3.1's CHARMAP.EXE (NE),
// from the formats' test data. What each imports, where it is relocated and what resources it holds, as the
// version-2 requests (CbDriver.h) answer them.
#include "CbCore.h"
#include "CbFormatsWindows.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "RealFileTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

const std::string TestData = std::string(CB_TEST_SOURCE_DIR) + "/../Formats/tests/testdata/";

std::vector<CbImportInfo> Imports(CbHandle module) {
    std::vector<CbImportInfo> all;
    for (std::uint32_t index = 0;; ++index) {
        CbImportInfo import{};
        import.size = sizeof import;
        if (IoEnumerateImports(module, index, &import) != CB_STATUS_SUCCESS) {
            return all;
        }
        all.push_back(import);
    }
}

std::uint32_t Count(CbStatus (CB_CALL *list)(CbHandle, uint32_t, CbRelocationInfo*), CbHandle module) {
    std::uint32_t count = 0;
    CbRelocationInfo relocation{};
    relocation.size = sizeof relocation;
    while (list(module, count, &relocation) == CB_STATUS_SUCCESS) {
        ++count;
    }
    return count;
}

std::vector<CbResourceInfo> Resources(CbHandle module) {
    std::vector<CbResourceInfo> all;
    for (std::uint32_t index = 0;; ++index) {
        CbResourceInfo resource{};
        resource.size = sizeof resource;
        if (IoEnumerateResources(module, index, &resource) != CB_STATUS_SUCCESS) {
            return all;
        }
        all.push_back(resource);
    }
}

bool SameName(const std::string& a, const std::string& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

bool Imports(const std::vector<CbImportInfo>& imports, const char* module, const char* name, std::uint32_t ordinal) {
    for (const CbImportInfo& import : imports) {
        if (SameName(import.module, module) &&
            (name != nullptr ? std::strcmp(import.name, name) == 0
                             : (import.flags & CB_IMPORT_BY_ORDINAL) != 0 && import.ordinal == ordinal)) {
            return true;
        }
    }
    return false;
}

void TestPe() {
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(IoOpenImage((TestData + "lz32.dll").c_str(), 0, &module) == CB_STATUS_SUCCESS);
    const auto imports = Imports(module);
    EXPECT(imports.size() == 17);   // all from KERNEL32.dll, as `codebreaker inspect --section imports` lists them
    EXPECT(Imports(imports, "KERNEL32.dll", "OpenFile", 0));
    EXPECT(Imports(imports, "KERNEL32.dll", nullptr, 21));   // the first slot, by ordinal (a thunk of Windows 95's)
    for (const CbImportInfo& import : imports) {
        EXPECT(import.address >= 0x400000);   // an import's slot, in the image
    }
    EXPECT(Count(IoEnumerateRelocations, module) > 0);
    const auto resources = Resources(module);
    EXPECT(!resources.empty() && resources.front().typeId == 16);   // RT_VERSION
    EXPECT(ObCloseHandle(module) == CB_STATUS_SUCCESS);
}

void TestNe() {
    CbHandle module = CB_INVALID_HANDLE;
    EXPECT(IoOpenImage((TestData + "charmap.exe").c_str(), 0, &module) == CB_STATUS_SUCCESS);
    const auto imports = Imports(module);
    EXPECT(!imports.empty());
    bool user = false, gdi = false, kernel = false;
    for (const CbImportInfo& import : imports) {
        user |= std::strcmp(import.module, "USER") == 0;
        gdi |= std::strcmp(import.module, "GDI") == 0;
        kernel |= std::strcmp(import.module, "KERNEL") == 0;
        EXPECT((import.address >> 16) >= 1 && (import.address >> 16) <= 2);   // segment:offset, in its two segments
    }
    EXPECT(user && gdi && kernel);
    EXPECT(Count(IoEnumerateRelocations, module) >= imports.size());
    const auto resources = Resources(module);
    EXPECT(!resources.empty());
    EXPECT(ObCloseHandle(module) == CB_STATUS_SUCCESS);
}

}  // namespace

int main() {
    for (const char* name : {"lz32.dll", "charmap.exe"}) {   // (Microsoft's: kept outside the repository, tools/tests/kept_outside.txt)
        if (!std::filesystem::exists(TestData + name)) {
            std::printf("skipped: needs drivers/Formats/tests/testdata/%s, which the repository does not hold\n", name);
            return 77;   // CTest's "skipped" (cmake/CbComponent.cmake)
        }
    }
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    EXPECT(IoRegisterDriver(CbFormatsWindows_DriverEntry) == CB_STATUS_SUCCESS);
    TestPe();
    TestNe();
    KeShutdown();
    if (failures != 0) {
        return 1;
    }
    std::printf("Formats.Windows.dll on real files: all tests passed\n");
    return 0;
}
