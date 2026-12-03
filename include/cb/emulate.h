/* cb/emulate.h -- a CPU from its description: memory, registers, stepping, running, tracing.
 *
 *     static const uint8_t code[] = {0x3E, 0x05, 0x3D, 0x20, 0xFD, 0x76};      LD A,5 / loop: DEC A / JR NZ,loop / HALT
 *     cb_cpu* cpu;
 *     cb_cpu_create("z80", &cpu);
 *     cb_cpu_load(cpu, 0x0000, code, sizeof code);
 *     cb_cpu_set_pc(cpu, 0x0000);
 *     uint64_t halt = 0x0005;
 *     cb_cpu_run_result r;
 *     cb_cpu_run(cpu, 1000, &halt, &r);                                       11 steps, stopped at 0x0005
 *     uint64_t a;
 *     cb_cpu_reg_get(cpu, "A", &a);                                           0
 *     cb_cpu_free(cpu);
 *
 * CodeBreaker's one emulator: a p-code interpreter that runs any processor from its SLEIGH description, the one the disassembler reads
 * and the decompiler lifts (where there is an exact build of a description, the one that keeps every flag as the chip does, it is the one
 * run). Memory is sparse and byte addressed; a byte never written reads 0. The registers go by the description's names ("A", "HL", "EAX",
 * "D0", "r3"); cb_cpu_registers lists them.
 *
 * A CPU is used by one thread at a time; different CPUs on different threads at once.
 */
#ifndef CB_EMULATE_H
#define CB_EMULATE_H

#include "cb/cb.h"

#ifdef __cplusplus
extern "C" {
#endif

/** cb_cpu: one emulated processor with its memory. Opaque; cb_cpu_create makes one, cb_cpu_free frees it.
 * @since 0.3
 */
typedef struct cb_cpu cb_cpu;

/** cb_register: one register of a CPU.
 * @field name its name, as the description has it ("A", "HL", "EAX").
 * @field size its size in bytes (at most 8).
 * @since 0.3
 */
typedef struct cb_register {
    const char* name;
    uint32_t size;
} cb_register;

/** cb_cpu_stop: why a step or a run ended.
 * @since 0.3
 */
typedef enum cb_cpu_stop {
    CB_CPU_RAN = 0,             /* every step asked for was run */
    CB_CPU_AT_STOP = 1,         /* the pc reached the stop address (the instruction there is not run) */
    CB_CPU_BAD_INSTRUCTION = 2, /* the bytes at the pc are no instruction of the processor's (nothing was run) */
    CB_CPU_ERROR = 3            /* the instruction's p-code failed (the call returns CB_ERROR_UNSUPPORTED); the state may be half updated */
} cb_cpu_stop;

/** cb_cpu_run_result: what a run did.
 * @field steps the instructions run.
 * @field stop a cb_cpu_stop.
 * @since 0.3
 */
typedef struct cb_cpu_run_result {
    uint64_t steps;
    uint32_t stop;
} cb_cpu_run_result;

/** cb_cpu_create: a CPU of a processor that has a description, at rest: memory all 0, registers all 0.
 * @param arch the processor, by a name or an alias cb_arch_find takes ("z80", "6502", "x86-32", "m68k" ...).
 * @param out receives the CPU; free it with cb_cpu_free. Left NULL when the call fails.
 * @return CB_OK; CB_ERROR_NOT_FOUND for a name no processor has, or a description that is not in the data root; CB_ERROR_UNSUPPORTED for
 *   a processor CodeBreaker knows but has no description of; CB_ERROR_INVALID_ARGUMENT for a NULL argument; CB_ERROR_NOT_INITIALIZED
 *   before cb_init.
 * @ownership The caller owns the CPU.
 * @threads Any thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_create(const char* arch, cb_cpu** out);

/** cb_cpu_free: free a CPU and its memory.
 * @param cpu NULL (nothing happens), or a CPU.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API void cb_cpu_free(cb_cpu* cpu);

/** cb_cpu_arch: the name of the processor the CPU is.
 * @param cpu the CPU.
 * @return a string the library owns ("z80"); "" for a NULL cpu.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API const char* cb_cpu_arch(const cb_cpu* cpu);

/** cb_cpu_load: put bytes into memory (the processor's code space), as a ROM or a program is loaded: no watch is told.
 * @param cpu the CPU.
 * @param address where the first byte goes, in the code space's units.
 * @param data the bytes.
 * @param size how many.
 * @return CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu, or NULL data with a size.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_load(cb_cpu* cpu, uint64_t address, const uint8_t* data, size_t size);

/** cb_cpu_read: copy bytes out of memory (the code space).
 * @param cpu the CPU.
 * @param address the first byte.
 * @param out where they go (caller-owned, size bytes).
 * @param size how many.
 * @return CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu, or NULL out with a size.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_read(const cb_cpu* cpu, uint64_t address, uint8_t* out, size_t size);

/** cb_cpu_registers: every register the CPU has (those of at most 8 bytes that are not part of a bigger one), in the description's order.
 * @param cpu the CPU.
 * @param count receives how many there are.
 * @return the first of count records the CPU owns, valid until it is freed; NULL for a NULL cpu.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API const cb_register* cb_cpu_registers(const cb_cpu* cpu, size_t* count);

/** cb_cpu_reg_get: a register's value (a part such as "AX" or "F" reads its part of the bigger one).
 * @param cpu the CPU.
 * @param name the register's name, as the description spells it.
 * @param value receives the value.
 * @return CB_OK; CB_ERROR_NOT_FOUND for a name the processor has no register of; CB_ERROR_INVALID_ARGUMENT for a NULL argument.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_reg_get(const cb_cpu* cpu, const char* name, uint64_t* value);

/** cb_cpu_reg_set: set a register.
 * @param cpu the CPU.
 * @param name the register's name.
 * @param value the value (cut to the register's size).
 * @return CB_OK; CB_ERROR_NOT_FOUND for a name the processor has no register of; CB_ERROR_INVALID_ARGUMENT for a NULL argument.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_reg_set(cb_cpu* cpu, const char* name, uint64_t value);

/** cb_cpu_pc: the address of the next instruction.
 * @param cpu the CPU.
 * @return the pc, in the code space's units; 0 for a NULL cpu.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API uint64_t cb_cpu_pc(const cb_cpu* cpu);

/** cb_cpu_set_pc: where the next instruction is.
 * @param cpu the CPU.
 * @param pc the address.
 * @return CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_set_pc(cb_cpu* cpu, uint64_t pc);

/** cb_cpu_step: run one instruction.
 * @param cpu the CPU.
 * @param stop NULL, or receives CB_CPU_RAN, CB_CPU_BAD_INSTRUCTION or CB_CPU_ERROR.
 * @return CB_OK, also for bytes that are no instruction (stop says so); CB_ERROR_UNSUPPORTED when the instruction's p-code failed (an
 *   operation the description leaves to the machine: cb_last_error names it); CB_ERROR_INVALID_ARGUMENT for a NULL cpu.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_step(cb_cpu* cpu, cb_cpu_stop* stop);

/** cb_cpu_run: run up to max_steps instructions, stopping early at an address, a bad instruction or an error.
 * @param cpu the CPU.
 * @param max_steps the most instructions to run.
 * @param until NULL, or an address to stop at before running the instruction there.
 * @param out NULL, or receives how many ran and why it ended.
 * @return CB_OK, also when it ended early at the stop or at bytes that are no instruction (out says why); CB_ERROR_UNSUPPORTED when an
 *   instruction's p-code failed (out says how many ran before it); CB_ERROR_INVALID_ARGUMENT for a NULL cpu.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API cb_status cb_cpu_run(cb_cpu* cpu, uint64_t max_steps, const uint64_t* until, cb_cpu_run_result* out);

/** cb_cpu_steps: how many instructions the CPU has run since it was made.
 * @param cpu the CPU.
 * @return the count; 0 for a NULL cpu.
 * @threads The CPU's thread.
 * @since 0.3
 */
CB_API uint64_t cb_cpu_steps(const cb_cpu* cpu);

/** cb_cpu_trace_fn: told after each instruction runs, with its address (cb_cpu_pc is then the next one's).
 * @since 0.3
 */
typedef void (*cb_cpu_trace_fn)(void* user, cb_cpu* cpu, uint64_t pc);

/** cb_cpu_trace: be told of each instruction as it runs. A trace makes a run go one instruction at a time (slower).
 * @param cpu the CPU.
 * @param trace NULL to stop tracing, or the function to tell.
 * @param user handed to trace.
 * @return CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu.
 * @threads The CPU's thread; trace is called on it, from cb_cpu_step and cb_cpu_run.
 * @since 0.3
 */
CB_API cb_status cb_cpu_trace(cb_cpu* cpu, cb_cpu_trace_fn trace, void* user);

/** cb_cpu_write_fn: told of each write an instruction makes to memory.
 * It gets the space as the description names it ("RAM", "ram", "io" ...), the address, the size in bytes and the value in the
 * processor's byte order.
 * @since 0.3
 */
typedef void (*cb_cpu_write_fn)(void* user, const char* space, uint64_t address, uint32_t size, uint64_t value);

/** cb_cpu_watch_writes: be told of each write to memory (an I/O port, a screen, a variable). The write still goes to memory.
 * @param cpu the CPU.
 * @param watch NULL to stop watching, or the function to tell.
 * @param user handed to watch.
 * @return CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu.
 * @threads The CPU's thread; watch is called on it, from cb_cpu_step and cb_cpu_run.
 * @since 0.3
 */
CB_API cb_status cb_cpu_watch_writes(cb_cpu* cpu, cb_cpu_write_fn watch, void* user);

#ifdef __cplusplus
}
#endif

#endif
