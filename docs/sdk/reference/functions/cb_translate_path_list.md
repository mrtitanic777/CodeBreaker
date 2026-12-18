[The reference](../README.md) · [translate.h](../translate_h.md)

# cb_translate_path_list

`translate.h` · function · since 0.3

Every path, in a fixed order.

```c
const cb_translate_path* cb_translate_path_list(size_t* count);
```

| Parameter | |
|---|---|
| `count` | receives how many there are. |

**Returns.** the first of count records the library owns, valid while it is loaded.

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Samples.** [samples/Translate/main.c](../../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

