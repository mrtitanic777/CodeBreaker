[The reference](../README.md) · [binary.h](../binary_h.md)

# cb_binary_analyze

`binary.h` · function · since 0.2

Find the binary's functions by reading its code, and add them to the list cb_binary_function gives.

```c
cb_status cb_binary_analyze(cb_binary* binary, const cb_work* work, size_t* found);
```

A 32-bit PE (x86) is swept: every call target and standard prologue in its code sections starts a function. A 16-bit NE's code is
followed from its entry points and exports. A function found is named as the decompiler names it (sub_10001000, sub_3_01a4) unless
the file names it. Calling it again does nothing.

| Parameter | |
|---|---|
| `binary` | the binary. |
| `work` | NULL, or the progress and the cancel token (step "analyze"). |
| `found` | NULL, or receives how many functions the analysis added. |

**Returns.** CB_OK; CB_ERROR_UNSUPPORTED for a kind of file this version does not analyze (the list stays what the file names); CB_ERROR_NOT_FOUND when a PE needs capstone and it is not beside cbsdk.dll; CB_ERROR_CANCELLED; CB_ERROR_INVALID_ARGUMENT for a NULL binary or a cb_work of another size; CB_ERROR_NOT_INITIALIZED before cb_init.

**Thread safety.** One thread at a time per binary. Every cb_function given before stays valid; indexes move (the list stays in address order).

**Samples.** [samples/HelloBinary/main.c](../../../../samples/HelloBinary/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

