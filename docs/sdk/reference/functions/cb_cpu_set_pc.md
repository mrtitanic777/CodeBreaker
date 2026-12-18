[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_set_pc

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

