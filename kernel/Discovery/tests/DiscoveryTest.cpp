// The probe's file reader on this very program and on damaged bytes, and the rule for the mode.
#include "Discovery.h"
#include "ProgramFile.h"
#include "RunMode.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

std::vector<unsigned char> ReadFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

int CountNeeded(void* context, const char* library, const char* name, unsigned ordinal) {
    Check(library != nullptr && (name != nullptr || ordinal != 0), "a needed function has a library and a name or an ordinal");
    ++*static_cast<int*>(context);
    return 1;
}

struct Offered {
    const CbProgramFile* file;
    unsigned long count;
    unsigned long found;
};

void LookUp(void* context, const char* name) {
    Offered& offered = *static_cast<Offered*>(context);
    ++offered.count;
    offered.found += CbOffersFunction(offered.file, name, 0) != 0 ? 1 : 0;
}

void TestProgram(const char* own) {
    const std::vector<unsigned char> bytes = ReadFile(own);
    CbProgramFile file{};
    Check(CbOpenProgramFile(&file, bytes.data(), static_cast<unsigned long>(bytes.size())) != 0, "this program is a Windows program");
    Check((file.is64Bit != 0) == (sizeof(void*) == 8), "and as wide as it runs");
    int needed = 0;
    CbListNeededFunctions(&file, CountNeeded, &needed);
    Check(needed > 10, "it needs functions");
}

void TestLibrary() {
    const std::vector<unsigned char> bytes = ReadFile("C:\\Windows\\System32\\kernel32.dll");
    if (bytes.empty()) {
        std::printf("skipped: Windows is not in C:\\Windows\n");
        return;
    }
    CbProgramFile file{};
    Check(CbOpenProgramFile(&file, bytes.data(), static_cast<unsigned long>(bytes.size())) != 0, "kernel32.dll is read");
    Offered offered{&file, 0, 0};
    CbListOfferedFunctions(&file, LookUp, &offered);
    Check(offered.count > 500 && offered.count == CbCountOfferedFunctions(&file), "it offers its functions");
    Check(offered.found == offered.count, "each of them is found by its name");
    Check(CbOffersFunction(&file, "CreateFileA", 0) != 0, "CreateFileA is one");
    Check(CbOffersFunction(&file, "NoSuchFunction", 0) == 0, "and a function that does not exist is none");
    unsigned version[4] = {};
    Check(CbReadFileVersion(&file, version) != 0 && version[0] >= 5, "it has a version");
}

// Any file may be on that computer: cut short or with wrong numbers in it, it must be read without a step outside its bytes. (Each copy is
// exactly as long as it says, so a checking allocator sees one.)
void TestDamaged(const char* own) {
    const std::vector<unsigned char> bytes = ReadFile(own);
    unsigned random = 12345;
    for (int i = 0; i < 400; ++i) {
        std::vector<unsigned char> damaged(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(i < 100 ? i * 11 : bytes.size() / 2));
        for (int k = 0; k < 40 && !damaged.empty(); ++k) {
            random = random * 1103515245U + 12345U;
            damaged[(random >> 8) % (damaged.size() < 1024 ? damaged.size() : 1024)] = static_cast<unsigned char>(random >> 24);
        }
        if (damaged.size() > 2) {
            damaged[0] = 'M';
            damaged[1] = 'Z';
        }
        CbProgramFile file{};
        if (CbOpenProgramFile(&file, damaged.data(), static_cast<unsigned long>(damaged.size())) != 0) {
            Offered offered{&file, 0, 0};
            int needed = 0;
            unsigned version[4];
            CbListNeededFunctions(&file, CountNeeded, &needed);
            CbListOfferedFunctions(&file, LookUp, &offered);
            CbReadFileVersion(&file, version);
        }
    }
}

void TestMode() {
    struct Case {
        CbComputerFacts facts;
        CbRunMode mode;
        unsigned lacks;
    };
    const Case cases[] = {
        {{5, 1, 4, 0, 0, 1, 1023}, CB_RUN_FULLY, 0},
        {{5, 1, 4, 0, 0, 1, 255}, CB_RUN_FULLY, 0},
        {{5, 1, 4, 0, 0, 1, 127}, CB_RUN_LIMITED, CB_LACKS_MEMORY},
        {{5, 1, 4, 0, 0, 0, 511}, CB_RUN_REMOTE, CB_LACKS_PROCESSOR},
        {{5, 0, 4, 0, 3, 1, 511}, CB_RUN_REMOTE, CB_LACKS_FUNCTIONS},
        {{4, 0, 5, 1, 0, 1, 511}, CB_RUN_REMOTE, CB_LACKS_SYSTEM},
        {{3, 50, 4, 0, 90, 0, 16}, CB_RUN_REMOTE, CB_LACKS_SYSTEM | CB_LACKS_FUNCTIONS | CB_LACKS_PROCESSOR | CB_LACKS_MEMORY},
    };
    for (const Case& one : cases) {
        unsigned lacks = 0;
        Check(CbChooseRunMode(&one.facts, &lacks) == one.mode && lacks == one.lacks, "the mode follows from the facts");
    }
}

}  // namespace

int main(int, char** arguments) {
    TestProgram(arguments[0]);
    TestLibrary();
    TestDamaged(arguments[0]);
    TestMode();
    if (failures == 0) {
        std::printf("Discovery tests passed\n");
    }
    return failures == 0 ? 0 : 1;
}
