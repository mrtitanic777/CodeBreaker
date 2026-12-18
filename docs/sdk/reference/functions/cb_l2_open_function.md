[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_open_function

`l2.h` · function · since 0.3

The L2 document the decompiler made of one function: the tree its C is written from.

```c
cb_status cb_l2_open_function(const cb_function* function, const cb_work* work, cb_l2_doc** out);
```

| Parameter | |
|---|---|
| `function` | a function of a 32-bit x86 PE (cb_binary_function, cb_binary_function_find, cb_binary_function_at). |
| `work` | NULL, or the progress (step "decompile") and the cancel token, as cb_decompile_options.work. |
| `out` | receives the document; free it with cb_l2_free. Left NULL when the call fails. |

**Returns.** CB_OK; CB_ERROR_UNSUPPORTED for a function of another kind of binary (this version lifts 32-bit x86 functions alone); CB_ERROR_NOT_FOUND when the decompiler made no document at that address, or cannot run (cb_decompiler_check); CB_ERROR_TOOL when the native decompiler failed; CB_ERROR_CANCELLED when the work said to stop; CB_ERROR_INVALID_ARGUMENT for a NULL argument; CB_ERROR_NOT_INITIALIZED before cb_init.

**Ownership.** The caller owns the document; it does not need the binary to stay open.

**Thread safety.** One decompile call runs at a time in the process; others wait.

**Samples.** [samples/WalkL2/main.cpp](../../../../samples/WalkL2/main.cpp)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

