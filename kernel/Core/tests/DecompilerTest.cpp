// Core.dll's Dc functions: opening programs, one function at a time and all at once, two programs side by side.
#include "CbDecompiler.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "DecompilerTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

// A file of code, removed at the end.
struct CodeFile {
    explicit CodeFile(const std::string& bytes)
        : path(std::filesystem::temp_directory_path() /
               ("cb_core_dc_" + std::to_string(std::random_device{}()) + ".bin")) {
        std::ofstream(path, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    ~CodeFile() {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
    }
    CodeFile(const CodeFile&) = delete;
    CodeFile& operator=(const CodeFile&) = delete;
    std::filesystem::path path;
};

CbStatus Open(const char* name, const std::string& description, CbHandle& program, char* reason, size_t reasonSize,
              std::uint32_t longest = 0) {
    CbProgramRequest request{};
    request.size = sizeof request;
    request.maxInstructions = longest;
    request.name = name;
    request.description = description.data();
    request.descriptionSize = description.size();
    return DcOpenProgram(&request, &program, reason, reasonSize);
}

std::string Decompiled(CbHandle program, uint32_t index) {
    size_t required = 0;
    if (DcDecompileFunction(program, index, nullptr, 0, &required) != CB_STATUS_BUFFER_TOO_SMALL) {
        return "";
    }
    std::string text(required, '\0');
    EXPECT(DcDecompileFunction(program, index, text.data(), text.size(), &required) == CB_STATUS_SUCCESS);
    text.resize(required - 1);
    return text;
}

bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

void TestProgram(const std::string& flat, const std::string& real) {
    CbHandle program = CB_INVALID_HANDLE;
    char reason[200];
    EXPECT(Open("bad", "nonsense\n", program, reason, sizeof reason) == CB_STATUS_INVALID_IMAGE_FORMAT && reason[0] != 0);
    EXPECT(Open("flat", flat, program, reason, sizeof reason) == CB_STATUS_SUCCESS && reason[0] == 0);
    CbObjectInfo object{};
    object.size = sizeof object;
    EXPECT(ObQueryObjectByPath("\\Programs\\flat", &object) == CB_STATUS_SUCCESS);
    CbFunctionInfo function{};
    function.size = sizeof function;
    EXPECT(DcEnumerateFunctions(program, 1, &function) == CB_STATUS_SUCCESS && function.address == 0x401009);
    EXPECT(std::strcmp(function.name, "subtract") == 0);
    EXPECT(DcEnumerateFunctions(program, 2, &function) == CB_STATUS_NO_MORE_ENTRIES);
    size_t required = 0;
    EXPECT(DcDecompileFunction(program, 2, nullptr, 0, &required) == CB_STATUS_NO_MORE_ENTRIES);

    const std::string sum = Decompiled(program, 0);
    EXPECT(Has(sum, "sum") && Has(sum, "return") && Has(sum, "+"));
    CbProgramInfo info{};
    info.size = sizeof info;
    EXPECT(DcQueryProgram(program, &info) == CB_STATUS_SUCCESS && info.functionCount == 2);
    EXPECT(info.decompiledCount == 1 && info.analysisCount == 1);  // the second call copied, and nothing was set up again

    // A program of another processor mode between two functions of the first changes neither
    CbHandle other = CB_INVALID_HANDLE;
    EXPECT(Open("real", real, other, reason, sizeof reason) == CB_STATUS_SUCCESS);
    const std::string sixteen = Decompiled(other, 0);
    EXPECT(Has(sixteen, "sum16") && Has(sixteen, "return"));
    EXPECT(DcDiscardResults(program) == CB_STATUS_SUCCESS);
    EXPECT(DcDecompileProgram(program, 4) == CB_STATUS_SUCCESS);
    EXPECT(DcDecompileProgram(program, 65) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(DcQueryProgram(program, &info) == CB_STATUS_SUCCESS && info.decompiledCount == 2);
    EXPECT(Decompiled(program, 0) == sum);

    // Several threads asking for one function get the same text
    EXPECT(DcDiscardResults(program) == CB_STATUS_SUCCESS);
    std::vector<std::string> texts(4);
    std::vector<std::thread> threads;
    for (std::string& text : texts) {
        threads.emplace_back([&text, program] { text = Decompiled(program, 0); });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const std::string& text : texts) {
        EXPECT(text == sum);
    }

    EXPECT(DcQueryProgram(CB_INVALID_HANDLE, &info) == CB_STATUS_INVALID_HANDLE);
    CbHandle root = CB_INVALID_HANDLE;
    EXPECT(ObOpenObject("\\", &root) == CB_STATUS_SUCCESS);
    EXPECT(DcQueryProgram(root, &info) == CB_STATUS_OBJECT_TYPE_MISMATCH);
    EXPECT(ObCloseHandle(root) == CB_STATUS_SUCCESS && ObCloseHandle(other) == CB_STATUS_SUCCESS);
    EXPECT(ObCloseHandle(program) == CB_STATUS_SUCCESS);
    EXPECT(ObQueryObjectByPath("\\Programs\\flat", &object) == CB_STATUS_OBJECT_NAME_NOT_FOUND);
}

// Code whose last instruction is a call runs on into nothing: it is told apart from code that is too long.
void TestRunsPastTheEnd(const std::string& cut) {
    CbHandle program = CB_INVALID_HANDLE;
    EXPECT(Open("cut", cut, program, nullptr, 0) == CB_STATUS_SUCCESS);
    EXPECT(Has(Decompiled(program, 0), "decompile failed: The code runs past the end of the program's bytes"));
    EXPECT(ObCloseHandle(program) == CB_STATUS_SUCCESS);
}

// A long function is looked at to its end before any of it is kept: the answer is the one that following it gives.
void TestLongFunctions() {
    std::string code(1500, '\x40');   // inc eax, 1500 times; ret
    code += '\xc3';
    code += std::string(700, '\x40') + "\xeb\x02\x90\x90" + std::string(2000, '\x40') + '\xc3';   // over a jump, 2703 in all
    code += std::string(1200, '\x40');   // without its ret
    const CodeFile file(code);
    std::ostringstream description;
    description << std::hex << "arch\tx86:LE:32:default:windows\nbytes\t401000\t" << file.path.generic_string() << "\t0\t"
                << code.size() << "\nF\t401000\tfits\t0\nF\t" << 0x401000 + 1501 << "\ttoo_long\t0\nF\t"
                << 0x401000 + 1501 + 2705 << "\truns_on\t0\n";
    CbHandle program = CB_INVALID_HANDLE;
    EXPECT(Open("long", description.str(), program, nullptr, 0, 2000) == CB_STATUS_SUCCESS);
    EXPECT(Has(Decompiled(program, 0), "0x5dc"));
    EXPECT(Has(Decompiled(program, 1), "decompile failed: Flow exceeded maximum allowable instructions"));
    EXPECT(Has(Decompiled(program, 2), "decompile failed: The code runs past the end of the program's bytes"));
    EXPECT(ObCloseHandle(program) == CB_STATUS_SUCCESS);
}

// An address of the program taken away from a pointer (`stream - _iob`) stays that address: as a number of elements it could not be
// told from any other, and a program linked elsewhere would still take the old one away.
void TestAddressTakenAway() {
    // mov edx,[esp+4]; mov ecx,[edx]; mov eax,edx; sub eax,401000h; sar eax,5; add eax,ecx; ret
    const CodeFile file(std::string("\x8b\x54\x24\x04\x8b\x0a\x8b\xc2\x2d\x00\x10\x40\x00\xc1\xf8\x05\x03\xc1\xc3", 19));
    CbHandle program = CB_INVALID_HANDLE;
    EXPECT(Open("away", "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + file.path.generic_string() + "\t0\t13\nF\t401000\tnumber\t0\n",
                program, nullptr, 0) == CB_STATUS_SUCCESS);
    EXPECT(Has(Decompiled(program, 0), "-0x401000"));
    EXPECT(ObCloseHandle(program) == CB_STATUS_SUCCESS);
}

// A jump of 16-bit code to where the program has no bytes leaves it, as a boot loader does for the sector it read at 0:7C00. (The empty
// memory there was followed as instructions, round the segment and back into the program: a loop that is not there, and 350 MB.)
void TestLeavesTheProgram() {
    // mov ax,7; mov [100h],ax; jmp 0:7C00h
    const CodeFile file(std::string("\xb8\x07\x00\xa3\x00\x01\xea\x00\x7c\x00\x00", 11));
    CbHandle program = CB_INVALID_HANDLE;
    EXPECT(Open("boot", "arch\tx86:LE:16:Real Mode:default\nbytes\t200\t" + file.path.generic_string() + "\t0\tb\nF\t200\tload\t0\n",
                program, nullptr, 0) == CB_STATUS_SUCCESS);
    const std::string text = Decompiled(program, 0);
    EXPECT(Has(text, "func_0x00007c00()") && Has(text, "return") && !Has(text, "while"));
    EXPECT(ObCloseHandle(program) == CB_STATUS_SUCCESS);
}

// An array of the stack walked down from its end, by an index: the decompiler took it to begin 16 bytes lower with each round of its rules, each a
// change that called for the next, until it had gone 4 MB down (460 MB and 8 seconds; 1.1 GB for DOSMGR.VXD of Windows 95).
void TestArrayFromItsEnd() {
    // f(n, items, ...): char buffer[532]; for (to = buffer + 16 * n - 16; n > 0; --n, to -= 16, items += 16) { two fields }; g(buffer)
    const CodeFile file(std::string("\x55\x89\xe5\x81\xec\x14\x02\x00\x00\x53\x56\x57\x8b\x45\x08\x89\xc2\xc1\xe2\x04\x8d\x94\x15\xdc"
                           "\xfd\xff\xff\x8b\x75\x0c\x66\x8b\x0e\x66\x89\x0a\xf6\xc5\x40\x74\x0a\x66\x8b\x4e\x04\x66\x89\x4a"
                           "\x08\xeb\x06\x8b\x4e\x08\x89\x4a\x08\x83\xea\x10\x83\xc6\x10\x48\x7f\xdc\x8d\x85\xec\xfd\xff\xff"
                           "\x50\xe8\x06\x00\x00\x00\x59\x5f\x5e\x5b\xc9\xc3\x8b\x44\x24\x04\x8b\x00\xc3", 91));
    CbHandle program = CB_INVALID_HANDLE;
    EXPECT(Open("array", "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + file.path.generic_string() + "\t0\t5b\nF\t401000\tfill\t0\nF\t401054\tg\t0\n",
                program, nullptr, 0) == CB_STATUS_SUCCESS);
    const std::string text = Decompiled(program, 0);
    EXPECT(Has(text, "fill(") && Has(text, "while"));
    for (std::size_t at = text.find('['); at != std::string::npos; at = text.find('[', at + 1)) EXPECT(std::strtoul(text.c_str() + at + 1, nullptr, 0) < 10000);
    EXPECT(ObCloseHandle(program) == CB_STATUS_SUCCESS);
}

// A stack pointer one byte below where the function began is FFFFh from there in 16-bit code, which stood for "not found yet" where the changes of
// the stack across calls are worked out: a loop there went round for ever and its list doubled (154 GB for VBRUN300.DLL of Windows 95).
void TestStackOneByteDown() {
    // dec sp; again: call g; dec cx; jnz again; inc sp; ret; g: ret
    const CodeFile file(std::string("\x4c\xe8\x05\x00\x49\x75\xfa\x44\xc3\xc3", 10));
    CbHandle program = CB_INVALID_HANDLE;
    EXPECT(Open("down", "arch\tx86:LE:16:Real Mode:default\nbytes\t200\t" + file.path.generic_string() + "\t0\ta\nF\t200\tcalls\t0\nF\t209\tg\t0\n",
                program, nullptr, 0) == CB_STATUS_SUCCESS);
    const std::string text = Decompiled(program, 0);
    EXPECT(Has(text, "g(") && !Has(text, "decompile failed"));
    EXPECT(ObCloseHandle(program) == CB_STATUS_SUCCESS);
}

}  // namespace

int RunDecompilerTests() {
    // sum(a, b): mov eax,[esp+4]; add eax,[esp+8]; ret -- subtract the same with sub; then 16-bit: push bp; mov bp,sp;
    // mov ax,[bp+4]; add ax,[bp+6]; pop bp; ret
    const std::string code("\x8b\x44\x24\x04\x03\x44\x24\x08\xc3\x8b\x44\x24\x04\x2b\x44\x24\x08\xc3"
                           "\x55\x8b\xec\x8b\x46\x04\x03\x46\x06\x5d\xc3", 29);
    const CodeFile file(code);
    const std::string path = file.path.generic_string();
    const std::string flat = "arch\tx86:LE:32:default:windows\nbytes\t401000\t" + path +
                             "\t0\t12\nF\t401000\tsum\t0\nF\t401009\tsubtract\t0\n";
    const std::string real = "arch\tx86:LE:16:Real Mode:default\nbytes\t10000\t" + path + "\t12\tb\nF\t10000\tsum16\t0\n";
    const std::string languages = std::string(CB_TEST_SOURCE_DIR) + "/../Core.Decompiler/src/decompile/engine/languages";
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    CbHandle program = CB_INVALID_HANDLE;
    EXPECT(Open("early", flat, program, nullptr, 0) == CB_STATUS_NOT_INITIALIZED);
    EXPECT(DcInitialize(languages.c_str(), 0, 60) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(DcInitialize(languages.c_str(), uint64_t{4} << 30, 60) == CB_STATUS_SUCCESS);
    TestProgram(flat, real);
    TestRunsPastTheEnd("arch\tx86:LE:32:default:windows\nbytes\t401000\t" + path + "\t0\t8\nF\t401000\tcut\t0\n");   // (without its ret)
    TestLongFunctions();
    TestAddressTakenAway();
    TestLeavesTheProgram();
    TestArrayFromItsEnd();
    TestStackOneByteDown();
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    return failures;
}
