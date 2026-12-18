[The reference](../README.md) · [binary.h](../binary_h.md)

# cb_binary_symbols

`binary.h` · function · since 0.2

The names the file gives places: its exports, its imports, its entry point, in that order.

```c
const cb_symbol* cb_binary_symbols(const cb_binary* binary, size_t* count);
```

| Parameter | |
|---|---|
| `binary` | the binary. |
| `count` | receives how many there are. |

**Returns.** the first of count records the binary owns; NULL when there are none.

**Samples.** [samples/HelloBinary/main.c](../../../../samples/HelloBinary/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

