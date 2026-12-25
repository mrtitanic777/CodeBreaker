// Core.dll's Em functions: a 6502 loop and an x86 function run, their registers, memory, routines and ends, and threads.
#include "CbEmulator.h"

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
        std::fprintf(stderr, "EmulatorTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

CbHandle Open(const char* name, const char* description, const std::vector<CbMachineVariable>& variables = {}) {
    const std::string path = std::string(CB_TEST_SOURCE_DIR) + "/../Core.Decompiler/src/decompile/engine/languages/" + description;
    CbMachineRequest request{};
    request.size = sizeof request;
    request.objectFlags = CB_OBJECT_UNIQUE_NAME;
    request.name = name;
    request.description = path.c_str();
    request.variables = variables.data();
    request.variableCount = static_cast<uint32_t>(variables.size());
    CbHandle machine = CB_INVALID_HANDLE;
    char reason[256];
    EXPECT(EmOpenMachine(&request, &machine, reason, sizeof reason) == CB_STATUS_SUCCESS);
    return machine;
}

CbMachineRun Run(CbHandle machine, uint64_t start, uint64_t stop, uint64_t steps = 100000) {
    CbMachineRun run{};
    run.size = sizeof run;
    run.stops = &stop;
    run.stopCount = 1;
    run.maximumSteps = steps;
    EXPECT(EmSetProgramCounter(machine, start) == CB_STATUS_SUCCESS);
    EXPECT(EmRunMachine(machine, &run, nullptr, 0) == CB_STATUS_SUCCESS);
    run.stops = nullptr;
    return run;
}

uint64_t Register(CbHandle machine, const char* name) {
    uint64_t value = 0;
    EXPECT(EmReadRegister(machine, name, &value) == CB_STATUS_SUCCESS);
    return value;
}

struct Seen {
    CbHandle machine;
    int instructions = 0;
    std::string writes;
};

void CB_CALL CountInstruction(void* context, uint64_t) {
    Seen& seen = *static_cast<Seen*>(context);
    CbMachineInfo info{};
    info.size = sizeof info;
    EXPECT(EmQueryMachine(seen.machine, &info) == CB_STATUS_SUCCESS);  // a routine may ask its machine
    ++seen.instructions;
}

uint32_t CB_CALL KeepWrite(void* context, const char* space, uint64_t address, uint32_t size, uint64_t value) {
    static_cast<Seen*>(context)->writes +=
        std::string(space) + ":" + std::to_string(address) + ":" + std::to_string(size) + "=" + std::to_string(value) + " ";
    return 0;
}

uint32_t CB_CALL GiveSeven(void*, const char*, uint64_t address, uint32_t, uint64_t* value) {
    if (address != 0xD012) {
        return 0;
    }
    *value = 7;
    return 1;
}

// LDX #2 / loop: TXA / STA $0200,X / DEX / BNE loop / LDA $D012 / BRK
void TestRoutines() {
    const uint8_t code[] = {0xA2, 0x02, 0x8A, 0x9D, 0x00, 0x02, 0xCA, 0xD0, 0xF9, 0xAD, 0x12, 0xD0, 0x00};
    const CbHandle machine = Open("6502", "6502.sla");
    EXPECT(EmWriteMemory(machine, nullptr, 0x8000, code, sizeof code) == CB_STATUS_SUCCESS);
    Seen seen{machine, 0, ""};
    EXPECT(EmSetTraceRoutine(machine, CountInstruction, &seen) == CB_STATUS_SUCCESS);
    EXPECT(EmSetMemoryRoutines(machine, GiveSeven, KeepWrite, &seen) == CB_STATUS_SUCCESS);
    const CbMachineRun run = Run(machine, 0x8000, 0x800C);
    EXPECT(run.end == CB_MACHINE_AT_STOP && run.stepCount == 10);
    EXPECT(seen.instructions == 10 && seen.writes == "RAM:514:1=2 RAM:513:1=1 ");
    EXPECT(Register(machine, "A") == 7);
    uint8_t written[2] = {};
    EXPECT(EmReadMemory(machine, "RAM", 0x0201, written, sizeof written) == CB_STATUS_SUCCESS && written[0] == 1 && written[1] == 2);
    EXPECT(EmReadMemory(machine, "nowhere", 0, written, 1) == CB_STATUS_NOT_FOUND);
    EXPECT(EmSetTraceRoutine(machine, nullptr, nullptr) == CB_STATUS_SUCCESS);
    EXPECT(EmSetMemoryRoutines(machine, nullptr, nullptr, nullptr) == CB_STATUS_SUCCESS);
    EXPECT(Run(machine, 0x8000, 0x800C).end == CB_MACHINE_AT_STOP && seen.instructions == 10 && Register(machine, "A") == 0);
    EXPECT(Run(machine, 0x8000, 0xFFFF, 3).end == CB_MACHINE_RAN);
    CbMachineInfo info{};
    info.size = sizeof info;
    EXPECT(EmQueryMachine(machine, &info) == CB_STATUS_SUCCESS && info.stepCount == 23 && info.registerCount > 3);
    CbRegisterInfo named{};
    named.size = sizeof named;
    EXPECT(EmEnumerateRegisters(machine, 0, &named) == CB_STATUS_SUCCESS && named.byteCount != 0 && named.name[0] != '\0');
    EXPECT(EmEnumerateRegisters(machine, info.registerCount, &named) == CB_STATUS_NO_MORE_ENTRIES);
    EXPECT(ObCloseHandle(machine) == CB_STATUS_SUCCESS && EmQueryMachine(machine, &info) == CB_STATUS_INVALID_HANDLE);
}

// int divide(int a, int b) { return a / b; } called with its arguments and a return address on the stack.
void CallDivide(CbHandle machine, uint32_t a, uint32_t b, CbMachineRun& run) {
    const uint8_t code[] = {0x8B, 0x44, 0x24, 0x04, 0x99, 0xF7, 0x7C, 0x24, 0x08, 0xC3};
    const uint32_t stack[] = {0xDEAD0000, a, b};
    EXPECT(EmWriteMemory(machine, nullptr, 0x401000, code, sizeof code) == CB_STATUS_SUCCESS);
    EXPECT(EmWriteMemory(machine, nullptr, 0x8000, stack, sizeof stack) == CB_STATUS_SUCCESS);
    EXPECT(EmWriteRegister(machine, "ESP", 0x8000) == CB_STATUS_SUCCESS);
    run = Run(machine, 0x401000, 0xDEAD0000);
}

void TestFunction() {
    const CbHandle machine = Open("x86", "x86.sla", {{"addrsize", 1}, {"opsize", 1}});
    CbMachineRun run{};
    CallDivide(machine, 100, 7, run);
    EXPECT(run.end == CB_MACHINE_AT_STOP && run.stepCount == 4);
    EXPECT(Register(machine, "EAX") == 14 && Register(machine, "DL") == 2 && Register(machine, "ESP") == 0x8004);
    CallDivide(machine, 100, 0, run);
    EXPECT(run.end == CB_MACHINE_FAILED && run.stepCount == 2);  // the machine goes on after it
    CallDivide(machine, static_cast<uint32_t>(-100), 7, run);
    EXPECT(run.end == CB_MACHINE_AT_STOP && Register(machine, "EAX") == static_cast<uint32_t>(-14));
    uint64_t value = 0;
    EXPECT(EmReadRegister(machine, "NOPE", &value) == CB_STATUS_NOT_FOUND && EmWriteRegister(machine, "NOPE", 1) == CB_STATUS_NOT_FOUND);
    EXPECT(ObCloseHandle(machine) == CB_STATUS_SUCCESS);
}

void TestThreads() {
    std::vector<std::thread> threads;
    std::vector<uint64_t> answers(4);
    for (uint32_t i = 0; i < answers.size(); ++i) {
        threads.emplace_back([i, &answers] {
            const CbHandle machine = Open("shared", "x86.sla", {{"addrsize", 1}, {"opsize", 1}});
            for (uint32_t n = 1; n <= 200; ++n) {
                CbMachineRun run{};
                CallDivide(machine, n * (i + 1), n, run);
                answers[i] += Register(machine, "EAX");
            }
            EXPECT(ObCloseHandle(machine) == CB_STATUS_SUCCESS);
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    EXPECT(answers == (std::vector<uint64_t>{200, 400, 600, 800}));
}

void CB_CALL Crash(void*, uint64_t) {
    int* volatile nowhere = nullptr;
    *nowhere = 1;
}

// Only the machine that crashed is lost. (Elsewhere than on Windows a crash ends the process: core/crash_guard.hpp.)
void TestCrash() {
    if (std::filesystem::path::preferred_separator != '\\') {
        return;
    }
    const CbHandle lost = Open("lost", "x86.sla", {{"addrsize", 1}, {"opsize", 1}});
    const CbHandle other = Open("other", "x86.sla", {{"addrsize", 1}, {"opsize", 1}});
    const uint8_t code[] = {0x40, 0x40};  // inc eax, twice
    EXPECT(EmWriteMemory(lost, nullptr, 0, code, sizeof code) == CB_STATUS_SUCCESS);
    EXPECT(EmSetTraceRoutine(lost, Crash, nullptr) == CB_STATUS_SUCCESS);
    CbMachineRun run{};
    run.size = sizeof run;
    run.maximumSteps = 2;
    char reason[64] = "";
    EXPECT(EmRunMachine(lost, &run, reason, sizeof reason) == CB_STATUS_UNHANDLED_EXCEPTION && std::strstr(reason, "crashed") != nullptr);
    EXPECT(EmRunMachine(lost, &run, nullptr, 0) == CB_STATUS_UNHANDLED_EXCEPTION);
    EXPECT(EmSetProgramCounter(lost, 0) == CB_STATUS_UNHANDLED_EXCEPTION);
    CallDivide(other, 100, 7, run);
    EXPECT(run.end == CB_MACHINE_AT_STOP && Register(other, "EAX") == 14);
    EXPECT(ObCloseHandle(lost) == CB_STATUS_SUCCESS && ObCloseHandle(other) == CB_STATUS_SUCCESS);
}

void TestRefusals() {
    CbMachineRequest request{};
    CbHandle machine = CB_INVALID_HANDLE;
    char reason[256] = "";
    EXPECT(EmOpenMachine(&request, &machine, reason, sizeof reason) == CB_STATUS_INVALID_PARAMETER);
    request.size = sizeof request;
    request.name = "none";
    request.description = "no such description.sla";
    EXPECT(EmOpenMachine(&request, &machine, reason, sizeof reason) == CB_STATUS_FILE_NOT_FOUND);
    EXPECT(std::strstr(reason, "no such description") != nullptr);
    CbMachineRun run{};
    run.size = sizeof run;
    EXPECT(EmRunMachine(CB_INVALID_HANDLE, &run, nullptr, 0) == CB_STATUS_INVALID_HANDLE);
}

}  // namespace

int RunEmulatorTests() {
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    TestRoutines();
    TestFunction();
    TestThreads();
    TestCrash();
    TestRefusals();
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    return failures;
}
