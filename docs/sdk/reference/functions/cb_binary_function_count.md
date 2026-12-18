[The reference](../README.md) · [binary.h](../binary_h.md)

# cb_binary_function_count

`binary.h` · function · since 0.1

How many functions the binary lists.

```c
size_t cb_binary_function_count(const cb_binary* binary);
```

Its entry point and the exports that are code, and after cb_binary_analyze the functions it found.

**Returns.** the count; 0 for a NULL binary.

**Samples.** [samples/HelloBinary/main.c](../../../../samples/HelloBinary/main.c), [samples/JudgeTwoBuilds/main.c](../../../../samples/JudgeTwoBuilds/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

