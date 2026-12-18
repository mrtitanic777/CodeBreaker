[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_pc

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

