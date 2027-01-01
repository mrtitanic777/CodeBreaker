// CodeBreaker.dll's tests: starting and stopping, status names, the namespace walk, and the kernel's own calls through it (this
// program links no other library of CodeBreaker's).
#include "CodeBreaker.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "SdkTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

struct Visited {
    std::vector<std::string> paths;
    std::vector<uint32_t> depths;
    std::size_t stopAfter = 1000;
};

int Record(void* context, const char* path, const CbObjectInfo* info, uint32_t depth) {
    auto* visited = static_cast<Visited*>(context);
    visited->paths.emplace_back(path);
    visited->depths.push_back(depth);
    return info != nullptr && visited->paths.size() < visited->stopAfter ? 0 : 1;
}

bool Contains(const Visited& visited, const std::string& path, uint32_t depth) {
    for (std::size_t i = 0; i < visited.paths.size(); ++i) {
        if (visited.paths[i] == path) {
            return visited.depths[i] == depth;
        }
    }
    return false;
}

// Drivers beside the test (\Drivers\Formats.*.dll) add to the tree; everything else is fixed.
void TestWalk() {
    Visited all;
    EXPECT(CbSdk_WalkNamespace("\\", 8, Record, &all) == CB_STATUS_SUCCESS);
    std::size_t drivers = 0;
    for (const std::string& path : all.paths) {
        drivers += path.rfind("\\Drivers\\", 0) == 0 ? 1 : 0;
    }
    EXPECT(all.paths.size() == 20 + drivers);  // the root, 9 directories, 10 object types, the drivers
    EXPECT(!all.paths.empty() && all.paths[0] == "\\" && all.depths[0] == 0);
    EXPECT(Contains(all, "\\Drivers", 1) && Contains(all, "\\ObjectTypes\\Directory", 2));
    EXPECT(!all.paths.empty() && all.paths.back() == "\\Volumes");
    Visited shallow;
    EXPECT(CbSdk_WalkNamespace("\\", 1, Record, &shallow) == CB_STATUS_SUCCESS && shallow.paths.size() == 10);
    Visited stopped;
    stopped.stopAfter = 2;
    EXPECT(CbSdk_WalkNamespace("\\", 8, Record, &stopped) == CB_STATUS_SUCCESS && stopped.paths.size() == 2);
    Visited missing;
    EXPECT(CbSdk_WalkNamespace("\\Nothing", 8, Record, &missing) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
    EXPECT(CbSdk_WalkNamespace(nullptr, 8, Record, &missing) == CB_STATUS_INVALID_PARAMETER);
}

// The kernel's calls, passed on.
void TestDoor() {
    CbHandle root = CB_INVALID_HANDLE;
    EXPECT(ObOpenObject("\\", &root) == CB_STATUS_SUCCESS);
    CbObjectInfo info{};
    info.size = sizeof info;
    EXPECT(ObQueryObject(root, &info) == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(root) == CB_STATUS_SUCCESS && ObCloseHandle(root) == CB_STATUS_INVALID_HANDLE);
}

// A driver a person put into Addons\ is loaded, before the ones that come with CodeBreaker; what is no driver is passed over.
void TestAddons(const std::filesystem::path& program) {
    const std::filesystem::path driver = program.parent_path() / "Formats.Media.dll";
    if (!std::filesystem::exists(driver)) {
        return;  // (not built beside this test)
    }
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "cb_addons_test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "Addons");
    std::filesystem::copy_file(driver, folder / "Addons" / "Formats.Media.dll");
    std::filesystem::copy_file(program.parent_path() / "Platform.dll", folder / "Addons" / "NoDriver.dll");
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    uint32_t loaded = 99;
    EXPECT(CbSdk_LoadDrivers(folder.string().c_str(), &loaded) == CB_STATUS_SUCCESS && loaded == 1);
    EXPECT(CbSdk_LoadDrivers(program.parent_path().string().c_str(), &loaded) == CB_STATUS_SUCCESS);
    Visited all;
    EXPECT(CbSdk_WalkNamespace("\\Drivers", 8, Record, &all) == CB_STATUS_SUCCESS);
    EXPECT(all.paths.size() > 1 && all.paths.size() == loaded + 2);  // (the folder and every driver, the added one's twin refused)
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
}

}  // namespace

int main(int, char** arguments) {
    EXPECT(CbSdk_Start() == CB_STATUS_SUCCESS);
    uint32_t loaded = 99;
    EXPECT(CbSdk_LoadDrivers(CB_TEST_SOURCE_DIR, &loaded) == CB_STATUS_SUCCESS && loaded == 0);
    EXPECT(CbSdk_LoadDrivers(nullptr, &loaded) == CB_STATUS_INVALID_PARAMETER);
    TestWalk();
    TestDoor();
    EXPECT(std::strcmp(CbSdk_GetStatusName(CB_STATUS_NO_MORE_ENTRIES), "CB_STATUS_NO_MORE_ENTRIES") == 0);
    EXPECT(CbSdk_Stop() == CB_STATUS_SUCCESS);
    EXPECT(CbSdk_Stop() == CB_STATUS_NOT_INITIALIZED);
    TestAddons(std::filesystem::absolute(arguments[0]));
    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::printf("SDK tests passed\n");
    return 0;
}
