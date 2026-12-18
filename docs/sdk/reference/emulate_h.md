# emulate.h

[The reference](README.md)

```
cb/emulate.h -- a CPU from its description: memory, registers, stepping, running, tracing.

    static const uint8_t code[] = {0x3E, 0x05, 0x3D, 0x20, 0xFD, 0x76};      LD A,5 / loop: DEC A / JR NZ,loop / HALT
    cb_cpu* cpu;
    cb_cpu_create("z80", &cpu);
    cb_cpu_load(cpu, 0x0000, code, sizeof code);
    cb_cpu_set_pc(cpu, 0x0000);
    uint64_t halt = 0x0005;
    cb_cpu_run_result r;
    cb_cpu_run(cpu, 1000, &halt, &r);                                       11 steps, stopped at 0x0005
    uint64_t a;
    cb_cpu_reg_get(cpu, "A", &a);                                           0
    cb_cpu_free(cpu);

CodeBreaker's one emulator: a p-code interpreter that runs any processor from its SLEIGH description, the one the disassembler reads
and the decompiler lifts (where there is an exact build of a description, the one that keeps every flag as the chip does, it is the one
run). Memory is sparse and byte addressed; a byte never written reads 0. The registers go by the description's names ("A", "HL", "EAX",
"D0", "r3"); cb_cpu_registers lists them.

A CPU is used by one thread at a time; different CPUs on different threads at once.
```

## cb_cpu

`emulate.h` · type · since 0.3

One emulated processor with its memory. Opaque; cb_cpu_create makes one, cb_cpu_free frees it.

```c
typedef struct cb_cpu cb_cpu;
```

## cb_register

`emulate.h` · type · since 0.3

One register of a CPU.

```c
typedef struct cb_register {
    const char* name;
    uint32_t size;
} cb_register;
```

| Field | |
|---|---|
| `name` | its name, as the description has it ("A", "HL", "EAX"). |
| `size` | its size in bytes (at most 8). |

## cb_cpu_stop

`emulate.h` · enum · since 0.3

Why a step or a run ended.

```c
typedef enum cb_cpu_stop {
    CB_CPU_RAN = 0,             /* every step asked for was run */
    CB_CPU_AT_STOP = 1,         /* the pc reached the stop address (the instruction there is not run) */
    CB_CPU_BAD_INSTRUCTION = 2, /* the bytes at the pc are no instruction of the processor's (nothing was run) */
    CB_CPU_ERROR = 3            /* the instruction's p-code failed (the call returns CB_ERROR_UNSUPPORTED); the state may be half updated */
} cb_cpu_stop;
```

## cb_cpu_run_result

`emulate.h` · type · since 0.3

What a run did.

```c
typedef struct cb_cpu_run_result {
    uint64_t steps;
    uint32_t stop;
} cb_cpu_run_result;
```

| Field | |
|---|---|
| `steps` | the instructions run. |
| `stop` | a cb_cpu_stop. |

## cb_cpu_create

`emulate.h` · function · since 0.3

A CPU of a processor that has a description, at rest: memory all 0, registers all 0.

```c
cb_status cb_cpu_create(const char* arch, cb_cpu** out);
```

| Parameter | |
|---|---|
| `arch` | the processor, by a name or an alias cb_arch_find takes ("z80", "6502", "x86-32", "m68k" ...). |
| `out` | receives the CPU; free it with cb_cpu_free. Left NULL when the call fails. |

**Returns.** CB_OK; CB_ERROR_NOT_FOUND for a name no processor has, or a description that is not in the data root; CB_ERROR_UNSUPPORTED for a processor CodeBreaker knows but has no description of; CB_ERROR_INVALID_ARGUMENT for a NULL argument; CB_ERROR_NOT_INITIALIZED before cb_init.

**Ownership.** The caller owns the CPU.

**Thread safety.** Any thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_create](functions/cb_cpu_create.md)

## cb_cpu_free

`emulate.h` · function · since 0.3

Free a CPU and its memory.

```c
void cb_cpu_free(cb_cpu* cpu);
```

| Parameter | |
|---|---|
| `cpu` | NULL (nothing happens), or a CPU. |

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_free](functions/cb_cpu_free.md)

## cb_cpu_arch

`emulate.h` · function · since 0.3

The name of the processor the CPU is.

```c
const char* cb_cpu_arch(const cb_cpu* cpu);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |

**Returns.** a string the library owns ("z80"); "" for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_arch](functions/cb_cpu_arch.md)

## cb_cpu_load

`emulate.h` · function · since 0.3

Put bytes into memory (the processor's code space), as a ROM or a program is loaded: no watch is told.

```c
cb_status cb_cpu_load(cb_cpu* cpu, uint64_t address, const uint8_t* data, size_t size);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `address` | where the first byte goes, in the code space's units. |
| `data` | the bytes. |
| `size` | how many. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu, or NULL data with a size.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_load](functions/cb_cpu_load.md)

## cb_cpu_read

`emulate.h` · function · since 0.3

Copy bytes out of memory (the code space).

```c
cb_status cb_cpu_read(const cb_cpu* cpu, uint64_t address, uint8_t* out, size_t size);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `address` | the first byte. |
| `out` | where they go (caller-owned, size bytes). |
| `size` | how many. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu, or NULL out with a size.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_read](functions/cb_cpu_read.md)

## cb_cpu_registers

`emulate.h` · function · since 0.3

Every register the CPU has (those of at most 8 bytes that are not part of a bigger one), in the description's order.

```c
const cb_register* cb_cpu_registers(const cb_cpu* cpu, size_t* count);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `count` | receives how many there are. |

**Returns.** the first of count records the CPU owns, valid until it is freed; NULL for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_registers](functions/cb_cpu_registers.md)

## cb_cpu_reg_get

`emulate.h` · function · since 0.3

A register's value (a part such as "AX" or "F" reads its part of the bigger one).

```c
cb_status cb_cpu_reg_get(const cb_cpu* cpu, const char* name, uint64_t* value);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `name` | the register's name, as the description spells it. |
| `value` | receives the value. |

**Returns.** CB_OK; CB_ERROR_NOT_FOUND for a name the processor has no register of; CB_ERROR_INVALID_ARGUMENT for a NULL argument.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_reg_get](functions/cb_cpu_reg_get.md)

## cb_cpu_reg_set

`emulate.h` · function · since 0.3

Set a register.

```c
cb_status cb_cpu_reg_set(cb_cpu* cpu, const char* name, uint64_t value);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `name` | the register's name. |
| `value` | the value (cut to the register's size). |

**Returns.** CB_OK; CB_ERROR_NOT_FOUND for a name the processor has no register of; CB_ERROR_INVALID_ARGUMENT for a NULL argument.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_reg_set](functions/cb_cpu_reg_set.md)

## cb_cpu_pc

`emulate.h` · function · since 0.3

The address of the next instruction.

```c
uint64_t cb_cpu_pc(const cb_cpu* cpu);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |

**Returns.** the pc, in the code space's units; 0 for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_pc](functions/cb_cpu_pc.md)

## cb_cpu_set_pc

`emulate.h` · function · since 0.3

Where the next instruction is.

```c
cb_status cb_cpu_set_pc(cb_cpu* cpu, uint64_t pc);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `pc` | the address. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_set_pc](functions/cb_cpu_set_pc.md)

## cb_cpu_step

`emulate.h` · function · since 0.3

Run one instruction.

```c
cb_status cb_cpu_step(cb_cpu* cpu, cb_cpu_stop* stop);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `stop` | NULL, or receives CB_CPU_RAN, CB_CPU_BAD_INSTRUCTION or CB_CPU_ERROR. |

**Returns.** CB_OK, also for bytes that are no instruction (stop says so); CB_ERROR_UNSUPPORTED when the instruction's p-code failed (an operation the description leaves to the machine: cb_last_error names it); CB_ERROR_INVALID_ARGUMENT for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_step](functions/cb_cpu_step.md)

## cb_cpu_run

`emulate.h` · function · since 0.3

Run up to max_steps instructions, stopping early at an address, a bad instruction or an error.

```c
cb_status cb_cpu_run(cb_cpu* cpu, uint64_t max_steps, const uint64_t* until, cb_cpu_run_result* out);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `max_steps` | the most instructions to run. |
| `until` | NULL, or an address to stop at before running the instruction there. |
| `out` | NULL, or receives how many ran and why it ended. |

**Returns.** CB_OK, also when it ended early at the stop or at bytes that are no instruction (out says why); CB_ERROR_UNSUPPORTED when an instruction's p-code failed (out says how many ran before it); CB_ERROR_INVALID_ARGUMENT for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_run](functions/cb_cpu_run.md)

## cb_cpu_steps

`emulate.h` · function · since 0.3

How many instructions the CPU has run since it was made.

```c
uint64_t cb_cpu_steps(const cb_cpu* cpu);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |

**Returns.** the count; 0 for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_steps](functions/cb_cpu_steps.md)

## cb_cpu_trace_fn

`emulate.h` · callback · since 0.3

Told after each instruction runs, with its address (cb_cpu_pc is then the next one's).

```c
typedef void (*cb_cpu_trace_fn)(void* user, cb_cpu* cpu, uint64_t pc);
```

## cb_cpu_trace

`emulate.h` · function · since 0.3

Be told of each instruction as it runs. A trace makes a run go one instruction at a time (slower).

```c
cb_status cb_cpu_trace(cb_cpu* cpu, cb_cpu_trace_fn trace, void* user);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `trace` | NULL to stop tracing, or the function to tell. |
| `user` | handed to trace. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu.

**Thread safety.** The CPU's thread; trace is called on it, from cb_cpu_step and cb_cpu_run.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_trace](functions/cb_cpu_trace.md)

## cb_cpu_write_fn

`emulate.h` · callback · since 0.3

Told of each write an instruction makes to memory.

```c
typedef void (*cb_cpu_write_fn)(void* user, const char* space, uint64_t address, uint32_t size, uint64_t value);
```

It gets the space as the description names it ("RAM", "ram", "io" ...), the address, the size in bytes and the value in the
processor's byte order.

## cb_cpu_watch_writes

`emulate.h` · function · since 0.3

Be told of each write to memory (an I/O port, a screen, a variable). The write still goes to memory.

```c
cb_status cb_cpu_watch_writes(cb_cpu* cpu, cb_cpu_write_fn watch, void* user);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `watch` | NULL to stop watching, or the function to tell. |
| `user` | handed to watch. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu.

**Thread safety.** The CPU's thread; watch is called on it, from cb_cpu_step and cb_cpu_run.

**Samples.** [samples/Emulate/main.c](../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_cpu_watch_writes](functions/cb_cpu_watch_writes.md)

