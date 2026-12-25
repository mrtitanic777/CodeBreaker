/* CbEmulator.h: Core.dll's Em functions: machines that run a processor's code.

   A machine is one processor made from its description (the .sla file the decompiler reads it from) with memory of its
   own. The caller puts code and data in its memory, sets registers and the program counter, and runs it to a stop address;
   a function is called by writing its arguments and a return address, and stopping there. Memory never written reads as
   zeros. No system stands behind the code: a call into one is a stop address or a memory routine of the caller's.

   A machine appears as \Machines\<name> and closes with its last handle. Any thread may call; calls on one machine wait for
   each other, and a routine the machine calls may itself call Em functions on it. */
#ifndef CB_EMULATOR_H
#define CB_EMULATOR_H

#include "CbCore.h"

CB_EXTERN_C_BEGIN

/* A variable the description decodes instructions by: x86's "addrsize" and "opsize", ARM's "TMode". */
typedef struct CbMachineVariable {
    const char* name;
    int32_t value;
} CbMachineVariable;

typedef struct CbMachineRequest {
    uint32_t size;           /* the caller sets sizeof(CbMachineRequest) */
    uint32_t objectFlags;    /* 0, CB_OBJECT_PERMANENT, CB_OBJECT_UNIQUE_NAME or both */
    const char* name;        /* its name in \Machines (UTF-8) */
    const char* description; /* the processor's .sla file (UTF-8) */
    const CbMachineVariable* variables;
    uint32_t variableCount;
} CbMachineRequest;

typedef struct CbMachineInfo {
    uint32_t size; /* the caller sets sizeof(CbMachineInfo) */
    uint32_t registerCount;
    uint64_t programCounter; /* the next instruction's address */
    uint64_t stepCount;      /* instructions run since it was opened */
} CbMachineInfo;

typedef struct CbRegisterInfo {
    uint32_t size;      /* the caller sets sizeof(CbRegisterInfo) */
    uint32_t byteCount; /* at most 8 */
    const char* name;   /* good while the machine is open */
} CbRegisterInfo;

/* Why a run ended. */
#define CB_MACHINE_RAN ((uint32_t)0)             /* every step asked for */
#define CB_MACHINE_AT_STOP ((uint32_t)1)         /* before the instruction at a stop address */
#define CB_MACHINE_BAD_INSTRUCTION ((uint32_t)2) /* the bytes there are no instruction; it did not run */
#define CB_MACHINE_FAILED ((uint32_t)3)          /* an instruction could not be carried out, such as a division by zero */

typedef struct CbMachineRun {
    uint32_t size; /* the caller sets sizeof(CbMachineRun) */
    uint32_t stopCount;
    const uint64_t* stops; /* never checked before the first instruction: a run may start at one */
    uint64_t maximumSteps;
    uint64_t stepCount; /* set: instructions this run made */
    uint32_t end;       /* set: CB_MACHINE_* */
} CbMachineRun;

/* Told each instruction's address after it ran. */
typedef void(CB_CALL* CbMachineTraceRoutine)(void* context, uint64_t address);
/* An access of at most 8 bytes the code makes to `space` ("ram", or as the description names it). Not 0: the routine served
   it (a read set `value`, a write is not stored); 0: it goes to the machine's memory. */
typedef uint32_t(CB_CALL* CbMachineReadRoutine)(void* context, const char* space, uint64_t address, uint32_t size, uint64_t* value);
typedef uint32_t(CB_CALL* CbMachineWriteRoutine)(void* context, const char* space, uint64_t address, uint32_t size, uint64_t value);

/* Opens a machine. When it cannot, `reason` (NULL, or `reasonSize` bytes) says why. */
CB_API CbStatus CB_CALL EmOpenMachine(const CbMachineRequest* request, CbHandle* machine, char* reason, size_t reasonSize);
CB_API CbStatus CB_CALL EmQueryMachine(CbHandle machine, CbMachineInfo* info);
/* The index-th register that is no part of a bigger one, in the description's order. */
CB_API CbStatus CB_CALL EmEnumerateRegisters(CbHandle machine, uint32_t index, CbRegisterInfo* info);

/* A register by name, parts too ("EAX", "AX"); CB_STATUS_NOT_FOUND when there is none. A value is cut to its size. */
CB_API CbStatus CB_CALL EmReadRegister(CbHandle machine, const char* name, uint64_t* value);
CB_API CbStatus CB_CALL EmWriteRegister(CbHandle machine, const char* name, uint64_t value);
CB_API CbStatus CB_CALL EmSetProgramCounter(CbHandle machine, uint64_t address);

/* Its memory, without the routines below. `space` NULL: the one code is in; CB_STATUS_NOT_FOUND when there is none. */
CB_API CbStatus CB_CALL EmReadMemory(CbHandle machine, const char* space, uint64_t address, void* buffer, size_t size);
CB_API CbStatus CB_CALL EmWriteMemory(CbHandle machine, const char* space, uint64_t address, const void* bytes, size_t size);

/* Runs from the program counter. CB_STATUS_SUCCESS however the code ended (`end` says how, and `reason` why it failed).
   CB_STATUS_UNHANDLED_EXCEPTION when the machine itself crashed: from then on it only gives that. */
CB_API CbStatus CB_CALL EmRunMachine(CbHandle machine, CbMachineRun* run, char* reason, size_t reasonSize);

/* The routines of a machine; NULL: none. */
CB_API CbStatus CB_CALL EmSetTraceRoutine(CbHandle machine, CbMachineTraceRoutine routine, void* context);
CB_API CbStatus CB_CALL EmSetMemoryRoutines(CbHandle machine, CbMachineReadRoutine read, CbMachineWriteRoutine write, void* context);

CB_EXTERN_C_END

#endif /* CB_EMULATOR_H */
