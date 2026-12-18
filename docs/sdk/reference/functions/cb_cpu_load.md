[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_load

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

