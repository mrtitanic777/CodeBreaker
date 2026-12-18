[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_watch_writes

`emulate.h` · function · since 0.3

Be told of each write to memory (an I/O port, a screen, a variable). The write still goes to memory.

```c
cb_status cb_cpu_watch_writes(cb_cpu* cpu, cb_cpu_write_fn watch, void* user);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `watch` | NULL to stop watching, or the function to tell. |
| `user` | handed to watch. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL cpu.

**Thread safety.** The CPU's thread; watch is called on it, from cb_cpu_step and cb_cpu_run.

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

