[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_create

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

