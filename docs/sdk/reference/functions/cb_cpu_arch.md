[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_arch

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

