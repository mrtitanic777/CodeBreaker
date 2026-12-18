[The reference](../README.md) · [emulate.h](../emulate_h.md)

# cb_cpu_registers

`emulate.h` · function · since 0.3

Every register the CPU has (those of at most 8 bytes that are not part of a bigger one), in the description's order.

```c
const cb_register* cb_cpu_registers(const cb_cpu* cpu, size_t* count);
```

| Parameter | |
|---|---|
| `cpu` | the CPU. |
| `count` | receives how many there are. |

**Returns.** the first of count records the CPU owns, valid until it is freed; NULL for a NULL cpu.

**Thread safety.** The CPU's thread.

**Samples.** [samples/Emulate/main.c](../../../../samples/Emulate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

