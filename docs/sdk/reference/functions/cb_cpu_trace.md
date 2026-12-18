[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_trace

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

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

