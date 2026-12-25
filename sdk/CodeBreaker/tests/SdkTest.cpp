// CodeBreaker.dll's tests: starting and stopping, status names, the namespace walk, and the kernel's own calls through it (this
// program links no other library of CodeBreaker's).
#include "CodeBreaker.h"

#include <cstdio>
#include <cstring>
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

}  // namespace

int main() {
    EXPECT(CbSdk_Start() == CB_STATUS_SUCCESS);
    uint32_t loaded = 99;
    EXPECT(CbSdk_LoadDrivers(CB_TEST_SOURCE_DIR, &loaded) == CB_STATUS_SUCCESS && loaded == 0);
    EXPECT(CbSdk_LoadDrivers(nullptr, &loaded) == CB_STATUS_INVALID_PARAMETER);
    TestWalk();
    TestDoor();
    EXPECT(std::strcmp(CbSdk_GetStatusName(CB_STATUS_NO_MORE_ENTRIES), "CB_STATUS_NO_MORE_ENTRIES") == 0);
    EXPECT(CbSdk_Stop() == CB_STATUS_SUCCESS);
    EXPECT(CbSdk_Stop() == CB_STATUS_NOT_INITIALIZED);
    if (failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::printf("SDK tests passed\n");
    return 0;
}
