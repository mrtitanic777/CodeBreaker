[The reference](../README.md) · [judge.h](../judge_h.md)

# cb_function_verdict

`judge.h` · function · since 0.3

The verdict of one function, judging its module first when this binary has not been judged yet.

```c
cb_status cb_function_verdict(const cb_function* function, const cb_judge_options* options, cb_verdict* out);
```

| Parameter | |
|---|---|
| `function` | the function (cb_binary_function, cb_binary_function_find, cb_binary_function_at). |
| `options` | NULL for the defaults (used only when the module is judged by this call). |
| `out` | receives the verdict. |

**Returns.** CB_OK; CB_ERROR_NOT_FOUND when the judge has no verdict for a function at that address (it is not one the lane judges), or the lane's tools are missing; otherwise what cb_module_judge returns.

**Ownership.** The strings in out are the binary's, valid until it is closed.

**Thread safety.** One judge or decompile call runs at a time in the process; others wait.

**Samples.** [samples/JudgeTwoBuilds/main.c](../../../../samples/JudgeTwoBuilds/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

