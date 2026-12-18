[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_run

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

