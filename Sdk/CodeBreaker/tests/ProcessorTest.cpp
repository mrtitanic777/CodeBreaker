// The SDK's processors (run from SdkTest.cpp's main): the table (named by name and by alias) and the one disassembler, on bytes whose instructions
// are known -- the Z80's and x86's.
#include "CodeBreaker.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "ProcessorTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

struct Lines {
    std::vector<std::string> texts;
    std::vector<unsigned long long> addresses;
    std::vector<std::size_t> lengths;
    std::size_t stopAfter = 0;
};

int Record(void* context, uint64_t address, const uint8_t*, size_t length, const char* text) {
    auto& lines = *static_cast<Lines*>(context);
    lines.texts.emplace_back(text);
    lines.addresses.push_back(address);
    lines.lengths.push_back(length);
    return lines.stopAfter != 0 && lines.texts.size() >= lines.stopAfter ? 1 : 0;
}

std::string Lower(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return text;
}

void TestTable() {
    CbProcessorInfo info{};
    info.size = sizeof info;
    bool z80 = false, ppc = false;
    uint32_t count = 0;
    for (; CbSdk_EnumerateProcessors(count, &info) == CB_STATUS_SUCCESS; ++count) {
        z80 = z80 || (std::strcmp(info.name, "z80") == 0 && std::strstr(info.aliases, "msx") != nullptr);
        ppc = ppc || (std::strcmp(info.name, "ppc") == 0 && (info.flags & CB_PROCESSOR_BIG_ENDIAN) != 0);
    }
    EXPECT(count > 20 && z80 && ppc);
    info.size = 4;
    EXPECT(CbSdk_EnumerateProcessors(0, &info) == CB_STATUS_INVALID_PARAMETER);
}

void TestZ80() {
    // ld a,$2a / call $1234 / ret, at $0100
    const uint8_t code[] = {0x3E, 0x2A, 0xCD, 0x34, 0x12, 0xC9};
    Lines lines;
    EXPECT(CbSdk_Disassemble("z80", code, sizeof code, 0x100, 0, Record, &lines) == CB_STATUS_SUCCESS);
    EXPECT(lines.texts.size() == 3);
    if (lines.texts.size() == 3) {
        EXPECT(lines.addresses[1] == 0x102 && lines.lengths[1] == 3 && lines.lengths[2] == 1);
        EXPECT(Lower(lines.texts[0]).find("ld") == 0 && Lower(lines.texts[1]).find("call") == 0);
        EXPECT(Lower(lines.texts[1]).find("1234") != std::string::npos && Lower(lines.texts[2]) == "ret");
    }
    // by an alias, and stopped by the visitor
    Lines first;
    first.stopAfter = 1;
    EXPECT(CbSdk_Disassemble("msx", code, sizeof code, 0x100, 0, Record, &first) == CB_STATUS_SUCCESS && first.texts.size() == 1);
}

void TestX86() {
    // push ebp / mov ebp,esp / xor eax,eax / ret
    const uint8_t code[] = {0x55, 0x89, 0xE5, 0x31, 0xC0, 0xC3};
    Lines lines;
    EXPECT(CbSdk_Disassemble("x86-32", code, sizeof code, 0x401000, 3, Record, &lines) == CB_STATUS_SUCCESS);
    EXPECT(lines.texts.size() == 3);   // (count: 3 of the 4)
    if (lines.texts.size() == 3) {
        EXPECT(Lower(lines.texts[0]) == "push ebp" && lines.addresses[2] == 0x401003);
        EXPECT(Lower(lines.texts[1]).find("mov") == 0 && Lower(lines.texts[2]).find("xor") == 0);
    }
}

void TestRefusals() {
    const uint8_t code[] = {0x00};
    Lines lines;
    EXPECT(CbSdk_Disassemble("no-such-cpu", code, 1, 0, 0, Record, &lines) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
    EXPECT(CbSdk_Disassemble("z80", code, 1, 0, 0, nullptr, &lines) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(CbSdk_Disassemble(nullptr, code, 1, 0, 0, Record, &lines) == CB_STATUS_INVALID_PARAMETER);
}

}  // namespace

// Called by SdkTest.cpp's main: the number of checks that failed.
int RunProcessorTests() {
    TestTable();
    TestZ80();
    TestX86();
    TestRefusals();
    return failures;
}
