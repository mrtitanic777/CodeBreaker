[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_read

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

