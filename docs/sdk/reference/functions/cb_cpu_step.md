[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_step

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

