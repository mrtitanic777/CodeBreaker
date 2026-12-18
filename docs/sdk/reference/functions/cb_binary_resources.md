[The reference](../README.md) · [binary.h](../binary_h.md)

# cb_binary_resources

`binary.h` · function · since 0.2

Every resource of the binary, type by type, in the order of its resource table (an LE's are not read yet).

```c
const cb_resource* cb_binary_resources(const cb_binary* binary, size_t* count);
```

| Parameter | |
|---|---|
| `binary` | the binary. |
| `count` | receives how many there are. |

**Returns.** the first of count records the binary owns; NULL when there are none.

**Samples.** [samples/HelloBinary/main.c](../../../../samples/HelloBinary/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

