[The reference](../README.md) · [judge.h](../judge_h.md)

# cb_module_judge

`judge.h` · function · since 0.3

Judge every function of a binary, or read what the store kept of an earlier run.

```c
cb_status cb_module_judge(cb_binary* binary, const cb_judge_options* options, cb_judge_info* info);
```

| Parameter | |
|---|---|
| `binary` | the binary. |
| `options` | NULL for the defaults. |
| `info` | NULL, or receives the module's tally. |

**Returns.** CB_OK; CB_ERROR_UNSUPPORTED for a kind of file nothing judges yet; CB_ERROR_NOT_FOUND when the lane's tools are not on this computer (the message names them: win32 needs OpenWatcom, set CB_OPENWATCOM to its folder); CB_ERROR_TOOL when a tool failed; CB_ERROR_CANCELLED when the options' work said to stop; CB_ERROR_INVALID_ARGUMENT for a NULL binary; CB_ERROR_NOT_INITIALIZED before cb_init.

**Ownership.** The strings in info are the binary's, valid until it is closed.

**Thread safety.** One judge or decompile call runs at a time in the process; others wait.

**Samples.** [samples/JudgeTwoBuilds/main.c](../../../../samples/JudgeTwoBuilds/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

