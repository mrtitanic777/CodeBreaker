[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_reg_get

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

