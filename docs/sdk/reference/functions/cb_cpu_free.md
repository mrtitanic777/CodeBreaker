[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_free

`emulate.h` · function · since 0.3

Free a CPU and its memory.

```c
void cb_cpu_free(cb_cpu* cpu);
```

| Parameter | |
|---|---|
| `cpu` | NULL (nothing happens), or a CPU. |

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

