// Core.dll's Cc functions: a result kept and found again, kinds, damage, the limit, and threads.
#include "CbCache.h"

#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "CacheTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

// A folder for the cache's files, removed at the end.
struct Folder {
    Folder() : path(std::filesystem::temp_directory_path() /
                    ("cb_core_cc_" + std::to_string(std::random_device{}()))) {}
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path path;
};

CbStatus Open(const std::string& state, const std::string& shared, CbHandle& cache) {
    CbCacheRequest request{};
    request.size = sizeof request;
    request.objectFlags = CB_OBJECT_UNIQUE_NAME;
    request.name = "test";
    request.stateFolder = state.c_str();
    request.sharedFolder = shared.c_str();
    request.stateLimit = request.sharedLimit = uint64_t{1} << 30;
    return CcOpenCache(&request, &cache);
}

void CB_CALL Keep(void* context, const void* data, size_t size) {
    static_cast<std::string*>(context)->assign(static_cast<const char*>(data), size);
}

void CB_CALL Count(void* context, const CbCacheKindInfo*) { ++*static_cast<int*>(context); }

void TestResults(CbHandle cache) {
    std::string found;
    EXPECT(CcReadResult(cache, "objects", "k", 0, Keep, &found) == CB_STATUS_NOT_FOUND);
    EXPECT(CcWriteResult(cache, "objects", "k", 0, "bytes", 5) == CB_STATUS_SUCCESS);
    EXPECT(CcReadResult(cache, "objects", "k", 0, Keep, &found) == CB_STATUS_SUCCESS && found == "bytes");
    EXPECT(CcReadResult(cache, "objects", "k", 7, Keep, &found) == CB_STATUS_NOT_FOUND);  // another layout
    EXPECT(CcReadResult(cache, "listings", "k", 0, Keep, &found) == CB_STATUS_NOT_FOUND);
    int kinds = 0, looked = 0;
    EXPECT(CcEnumerateKinds(cache, Count, &kinds) == CB_STATUS_SUCCESS && kinds == 2);
    EXPECT(CcEnumerateLookups(cache, Count, &looked) == CB_STATUS_SUCCESS && looked == 2);
    size_t required = 0;
    EXPECT(CcQueryResultPath(cache, "files", "abc", nullptr, 0, &required) == CB_STATUS_BUFFER_TOO_SMALL && required > 4);
    uint64_t freed = 0;
    EXPECT(CcHoldLimit(cache, CB_CACHE_OWN_LIMIT, &freed) == CB_STATUS_SUCCESS && freed == 0);
    EXPECT(CcReadResult(cache, nullptr, "k", 0, Keep, &found) == CB_STATUS_INVALID_PARAMETER);
}

// A kind made by newer code: what the older made goes, and prune tells of nothing more.
void TestGenerations(const std::string& state, const std::string& shared) {
    std::string found;
    for (const char* generation : {"1", "2"}) {
        CbHandle cache = CB_INVALID_HANDLE;
        EXPECT(Open(state, shared, cache) == CB_STATUS_SUCCESS);
        EXPECT(CcDeclareKind(cache, "made", 0, generation) == CB_STATUS_SUCCESS);
        EXPECT(CcReadResult(cache, "made", "k", 0, Keep, &found) == CB_STATUS_NOT_FOUND);
        EXPECT(CcWriteResult(cache, "made", "k", 0, generation, 1) == CB_STATUS_SUCCESS);
        int dropped = 0;
        EXPECT(CcPruneCache(cache, Count, &dropped) == CB_STATUS_SUCCESS && dropped == 0);
        EXPECT(CcReadResult(cache, "made", "k", 0, Keep, &found) == CB_STATUS_SUCCESS && found == generation);
        EXPECT(ObCloseHandle(cache) == CB_STATUS_SUCCESS);
    }
    CbHandle cache = CB_INVALID_HANDLE;
    EXPECT(Open(state, shared, cache) == CB_STATUS_SUCCESS);
    uint64_t freed = 0;
    EXPECT(CcClearCache(cache, &freed) == CB_STATUS_SUCCESS && freed > 0);
    EXPECT(CcDeclareKind(cache, "made", 0, "2") == CB_STATUS_SUCCESS);
    EXPECT(CcReadResult(cache, "made", "k", 0, Keep, &found) == CB_STATUS_NOT_FOUND);
    EXPECT(ObCloseHandle(cache) == CB_STATUS_SUCCESS);
}

// Written together: each is there at once for the one that writes, and for another cache on the same folder after the end; a look at the
// limit in the middle neither waits nor loses any.
void TestTogether(const std::string& state, const std::string& shared) {
    CbHandle cache = CB_INVALID_HANDLE;
    CbHandle other = CB_INVALID_HANDLE;
    EXPECT(Open(state, shared, cache) == CB_STATUS_SUCCESS && Open(state, shared, other) == CB_STATUS_SUCCESS);
    EXPECT(CcBeginWrites(cache, nullptr) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(CcBeginWrites(cache, "many") == CB_STATUS_SUCCESS && CcBeginWrites(cache, "many") == CB_STATUS_SUCCESS);
    std::string found;
    for (int i = 0; i < 100; ++i) {
        const std::string key = "k" + std::to_string(i);
        EXPECT(CcWriteResult(cache, "many", key.c_str(), 0, key.data(), key.size()) == CB_STATUS_SUCCESS);
        EXPECT(CcReadResult(cache, "many", key.c_str(), 0, Keep, &found) == CB_STATUS_SUCCESS && found == key);
        if (i == 50) {
            EXPECT(CcHoldLimit(cache, CB_CACHE_OWN_LIMIT, nullptr) == CB_STATUS_SUCCESS);
            EXPECT(CcReadResult(other, "many", "k50", 0, Keep, &found) == CB_STATUS_SUCCESS && found == "k50");
        }
    }
    EXPECT(CcEndWrites(cache, "many") == CB_STATUS_SUCCESS && CcEndWrites(cache, "many") == CB_STATUS_SUCCESS);
    EXPECT(CcReadResult(other, "many", "k99", 0, Keep, &found) == CB_STATUS_SUCCESS && found == "k99");
    EXPECT(CcWriteResult(other, "many", "after", 0, "x", 1) == CB_STATUS_SUCCESS);
    EXPECT(CcReadResult(cache, "many", "after", 0, Keep, &found) == CB_STATUS_SUCCESS && found == "x");
    EXPECT(CcEndWrites(cache, "many") == CB_STATUS_SUCCESS);  // one too many: nothing to end
    EXPECT(ObCloseHandle(cache) == CB_STATUS_SUCCESS && ObCloseHandle(other) == CB_STATUS_SUCCESS);
}

void TestThreads(CbHandle cache) {
    std::vector<std::thread> threads;
    std::vector<int> wrong(8);
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            const std::string kind = "kind" + std::to_string(t / 2);  // two threads to a kind
            for (int i = 0; i < 50; ++i) {
                const std::string key = std::to_string(t) + "-" + std::to_string(i);
                std::string found;
                CcWriteResult(cache, kind.c_str(), key.c_str(), 0, key.data(), key.size());
                CcReadResult(cache, kind.c_str(), key.c_str(), 0, Keep, &found);
                wrong[static_cast<size_t>(t)] += found != key;
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const int count : wrong) {
        EXPECT(count == 0);
    }
}

}  // namespace

int RunCacheTests() {
    const Folder folder;
    const std::string state = (folder.path / "state").generic_string(), shared = (folder.path / "shared").generic_string();
    CbHandle cache = CB_INVALID_HANDLE, again = CB_INVALID_HANDLE;
    EXPECT(Open(state, shared, cache) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    EXPECT(Open(state, shared, cache) == CB_STATUS_SUCCESS);
    CbObjectInfo object{};
    object.size = sizeof object;
    EXPECT(ObQueryObjectByPath("\\Caches\\test", &object) == CB_STATUS_SUCCESS);
    TestResults(cache);
    TestThreads(cache);
    EXPECT(Open(state, shared, again) == CB_STATUS_SUCCESS);  // a second cache on the same files
    std::string found;
    EXPECT(CcReadResult(again, "objects", "k", 0, Keep, &found) == CB_STATUS_SUCCESS && found == "bytes");
    EXPECT(ObCloseHandle(again) == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(cache) == CB_STATUS_SUCCESS);
    EXPECT(CcCloseFiles(cache) == CB_STATUS_INVALID_HANDLE);
    TestTogether(state, shared);
    TestGenerations(state, shared);
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    return failures;
}
