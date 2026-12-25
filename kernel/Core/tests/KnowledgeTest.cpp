// Core.dll's Cm functions: pieces, whole kinds, digests, the names of bodies, and threads.
#include "CbKnowledge.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "KnowledgeTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

// "key=value(origin) " for each piece told.
void CB_CALL ListValue(void* context, const CbKnowledgeValue* value) {
    *static_cast<std::string*>(context) += std::string(value->key) + "=" +
                                           std::string(static_cast<const char*>(value->value), value->valueSize) + "(" +
                                           value->origin + ") ";
}

// "address:digest:name:source " for each body told.
void CB_CALL ListBody(void* context, const CbBodyInfo* body) {
    *static_cast<std::string*>(context) += std::string(body->address) + ":" + body->digest + ":" +
                                           (body->name == nullptr ? "-" : body->name) + ":" +
                                           (body->source == nullptr ? "-" : body->source) + " ";
}

void CB_CALL KeepText(void* context, const char* text) { *static_cast<std::string*>(context) = text; }

void CB_CALL CountKind(void* context, const CbKnowledgeKindInfo* kind) {
    *static_cast<int64_t*>(context) += kind->keyCount;
}

CbKnowledgeValue Piece(const char* key, const char* value, const char* origin = "learned") {
    CbKnowledgeValue piece{};
    piece.size = sizeof piece;
    piece.platform = "dos";
    piece.kind = "interrupt";
    piece.key = key;
    piece.value = value;
    piece.valueSize = std::strlen(value);
    piece.digest = value;
    piece.source = "a test";
    piece.origin = origin;
    return piece;
}

std::string Listed(CbHandle base) {
    std::string listed;
    EXPECT(CmEnumerateValues(base, "dos", "interrupt", nullptr, ListValue, &listed) == CB_STATUS_SUCCESS);
    return listed;
}

void TestPieces(CbHandle base) {
    const CbKnowledgeValue learned[] = {Piece("21", "dos"), Piece("13", "disk")};
    EXPECT(CmWriteValues(base, learned, 2) == CB_STATUS_SUCCESS);
    std::string found;
    EXPECT(CmReadValue(base, "dos", "interrupt", "13", ListValue, &found) == CB_STATUS_SUCCESS && found == "13=disk(learned) ");
    EXPECT(CmReadValue(base, "dos", "interrupt", "99", ListValue, &found) == CB_STATUS_NOT_FOUND);
    const CbKnowledgeValue made[] = {Piece("2F", "multiplex", "authored"), Piece("10", "video", "authored")};
    std::string text;
    EXPECT(CmQueryStamp(base, "dos", "interrupt", KeepText, &text) == CB_STATUS_NOT_FOUND);
    EXPECT(CmReplaceKind(base, "dos", "interrupt", "s1", "a file", made, 2) == CB_STATUS_SUCCESS);
    EXPECT(CmQueryStamp(base, "dos", "interrupt", KeepText, &text) == CB_STATUS_SUCCESS && text == "s1");
    EXPECT(Listed(base) == "2F=multiplex(authored) 10=video(authored) 21=dos(learned) 13=disk(learned) ");
    EXPECT(CmReplaceKind(base, "dos", "interrupt", "s2", "a file", made, 1) == CB_STATUS_SUCCESS);
    EXPECT(Listed(base) == "2F=multiplex(authored) 21=dos(learned) 13=disk(learned) ");
    EXPECT(CmQueryDigest(base, "dos", "interrupt", "21", KeepText, &text) == CB_STATUS_SUCCESS && text == "dos");
    EXPECT(CmQueryDigest(base, "dos", "interrupt", nullptr, KeepText, &text) == CB_STATUS_SUCCESS && text.size() == 40);
    CbKnowledgeValue removed = Piece("21", "");
    removed.flags = CB_KNOWLEDGE_REMOVE;
    EXPECT(CmWriteValues(base, &removed, 1) == CB_STATUS_SUCCESS);
    EXPECT(CmQueryDigest(base, "dos", "interrupt", "21", KeepText, &text) == CB_STATUS_NOT_FOUND);
    int64_t keys = 0;
    EXPECT(CmEnumerateKinds(base, nullptr, CountKind, &keys) == CB_STATUS_SUCCESS && keys == 2);
    // One bad piece, and nothing of the call is written.
    CbKnowledgeValue bad[] = {Piece("1", "one"), Piece("2", "two")};
    bad[1].key = nullptr;
    EXPECT(CmWriteValues(base, bad, 2) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(CmReadValue(base, "dos", "interrupt", "1", ListValue, &found) == CB_STATUS_NOT_FOUND);
    EXPECT(CmSetStamp(base, "kept", "files", "t", "config") == CB_STATUS_SUCCESS);
    EXPECT(CmQueryStamp(base, "kept", "files", KeepText, &text) == CB_STATUS_SUCCESS && text == "t");
    EXPECT(CmQueryMark(base, "copied", KeepText, &text) == CB_STATUS_NOT_FOUND);
    EXPECT(CmSetMark(base, "copied", "then") == CB_STATUS_SUCCESS);
    EXPECT(CmQueryMark(base, "copied", KeepText, &text) == CB_STATUS_SUCCESS && text == "then");
}

void TestBodies(CbHandle base) {
    const CbBodyInfo first[] = {{sizeof(CbBodyInfo), "1000", "d1", "strlen", "an export"},
                                {sizeof(CbBodyInfo), "1040", "d2", nullptr, nullptr}};
    const CbBodyInfo second[] = {{sizeof(CbBodyInfo), "2000", "d1", nullptr, nullptr},
                                 {sizeof(CbBodyInfo), "2040", "d2", nullptr, nullptr}};
    EXPECT(CmRegisterModule(base, "a", "a.dll", "win32") == CB_STATUS_SUCCESS);
    EXPECT(CmRegisterModule(base, "b", "b.dll", "win32") == CB_STATUS_SUCCESS);
    EXPECT(CmSetBodies(base, "a", first, 2) == CB_STATUS_SUCCESS && CmSetBodies(base, "b", second, 2) == CB_STATUS_SUCCESS);
    std::string listed;
    EXPECT(CmEnumerateBodies(base, "a", ListBody, &listed) == CB_STATUS_SUCCESS);
    EXPECT(listed == "1000:d1:strlen:an export 1040:d2:-:- ");
    listed.clear();
    EXPECT(CmQueryBodyName(base, "d1", ListBody, &listed) == CB_STATUS_SUCCESS && listed == ":d1:strlen:the same body in a.dll ");
    EXPECT(CmQueryBodyName(base, "d2", ListBody, &listed) == CB_STATUS_NOT_FOUND);
    const CbBodyInfo given{sizeof(CbBodyInfo), nullptr, "d2", "Close", "by hand"};
    EXPECT(CmNameBodies(base, &given, 1) == CB_STATUS_SUCCESS);
    listed.clear();
    EXPECT(CmEnumerateBodyNames(base, "b", ListBody, &listed) == CB_STATUS_SUCCESS);
    EXPECT(listed == "2000::strlen:the same body in a.dll 2040::Close:by hand ");
    listed.clear();
    EXPECT(CmEnumerateBodyNames(base, nullptr, ListBody, &listed) == CB_STATUS_SUCCESS && listed == ":d2:Close:by hand ");
    CbBodyCounts counts{};
    counts.size = sizeof counts;
    EXPECT(CmQueryBodyCounts(base, "d1", &counts) == CB_STATUS_SUCCESS && counts.modules == 2);
    EXPECT(CmQueryBodyCounts(base, nullptr, &counts) == CB_STATUS_SUCCESS && counts.recorded == 4 && counts.distinct == 2 &&
           counts.inSeveralModules == 2 && counts.copies == 4);
}

// Readers and writers at once: a thread always finds what it wrote.
void TestThreads(CbHandle base) {
    std::vector<std::thread> threads;
    std::vector<int> wrong(8);
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            for (int i = 0; i < 40; ++i) {
                const std::string key = std::to_string(t) + "-" + std::to_string(i);
                const CbKnowledgeValue piece = Piece(key.c_str(), key.c_str());
                std::string found, digest;
                CmWriteValues(base, &piece, 1);
                CmReadValue(base, "dos", "interrupt", key.c_str(), ListValue, &found);
                CmQueryDigest(base, "dos", "interrupt", key.c_str(), KeepText, &digest);
                wrong[static_cast<size_t>(t)] += found != key + "=" + key + "(learned) " || digest != key;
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

int RunKnowledgeTests() {
    const auto folder = std::filesystem::temp_directory_path() /
                        ("cb_core_cm_" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())));
    const std::string file = (folder / "base.sqlite").generic_string();
    CbKnowledgeRequest request{sizeof request, CB_OBJECT_UNIQUE_NAME, "test", file.c_str()};
    CbHandle base = CB_INVALID_HANDLE;
    EXPECT(CmOpenBase(&request, &base) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    EXPECT(CmOpenBase(&request, &base) == CB_STATUS_SUCCESS);
    CbObjectInfo object{};
    object.size = sizeof object;
    EXPECT(ObQueryObjectByPath("\\Knowledge\\test", &object) == CB_STATUS_SUCCESS);
    TestPieces(base);
    TestBodies(base);
    TestThreads(base);
    EXPECT(ObCloseHandle(base) == CB_STATUS_SUCCESS);
    EXPECT(CmSetMark(base, "copied", "late") == CB_STATUS_INVALID_HANDLE);
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    return failures;
}
