// CodeBreaker.lib's tests: starting and stopping, status names and the namespace walk.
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

void TestWalk() {
    Visited all;
    EXPECT(CbSdk_WalkNamespace("\\", 8, Record, &all) == CB_STATUS_SUCCESS);
    EXPECT(all.paths.size() == 10);  // the root, 4 directories, 5 object types
    if (all.paths.size() == 10) {
        EXPECT(all.paths[0] == "\\" && all.depths[0] == 0);
        EXPECT(all.paths[1] == "\\Drivers" && all.depths[1] == 1);
        EXPECT(all.paths[4] == "\\ObjectTypes\\Directory" && all.depths[4] == 2);
        EXPECT(all.paths[9] == "\\Subsystems");
    }
    Visited shallow;
    EXPECT(CbSdk_WalkNamespace("\\", 1, Record, &shallow) == CB_STATUS_SUCCESS && shallow.paths.size() == 5);
    Visited stopped;
    stopped.stopAfter = 2;
    EXPECT(CbSdk_WalkNamespace("\\", 8, Record, &stopped) == CB_STATUS_SUCCESS && stopped.paths.size() == 2);
    Visited missing;
    EXPECT(CbSdk_WalkNamespace("\\Nothing", 8, Record, &missing) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
    EXPECT(CbSdk_WalkNamespace(nullptr, 8, Record, &missing) == CB_STATUS_INVALID_PARAMETER);
}

}  // namespace

int main() {
    EXPECT(CbSdk_Start() == CB_STATUS_SUCCESS);
    TestWalk();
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
