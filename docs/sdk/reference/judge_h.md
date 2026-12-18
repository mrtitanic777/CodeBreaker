# judge.h

[The reference](README.md)

```
cb/judge.h -- whether the rebuilt functions behave as the original's: each function decompiled, built with its lane's toolchain and run
beside the original in the emulator, and the verdict kept.

    cb_judge_info info;
    if (cb_module_judge(binary, NULL, &info) == CB_OK)
        printf("%zu verified of %zu\n", info.by_class[CB_VERDICT_VERIFIED], info.functions);
    cb_verdict v;
    if (cb_function_verdict(f, NULL, &v) == CB_OK) printf("%s: %s\n", v.word, v.reason);

The same judge `codebreaker check` runs: the module's lane (win32 builds with OpenWatcom, found through CB_OPENWATCOM or the checkout's
toolchains/), the function store of the state folder (cb_init), and the verdicts kept there under the module's content and the judge's
profile, so asking again judges only what changed (nothing, for the same file: a warm call reads the store). A module is judged once per
binary handle; its verdicts are kept with it.

The judge calls are serialized with the decompile calls: one runs at a time in the process.
```

## cb_verdict_class

`judge.h` · enum · since 0.3

What the judge found of a function, best first.

```c
typedef enum cb_verdict_class {
    CB_VERDICT_VERIFIED = 0,   /* behaves as the original, on inputs that covered it */
    CB_VERDICT_WEAK = 1,       /* a match, but a limit makes it weaker than it looks (a run cut short, a stand-in callee) */
    CB_VERDICT_IDENTIFIED = 2, /* a runtime library's function: linked, not written */
    CB_VERDICT_UNVERIFIED = 3, /* the judge found it behaves otherwise */
    CB_VERDICT_NOT_JUDGED = 4, /* it could not be run */
    CB_VERDICT_NO_COMPILE = 5, /* its C does not compile */
    CB_VERDICT_NO_SOURCE = 6   /* nothing was made of it */
} cb_verdict_class;
```

## CB_VERDICT_CLASSES

`judge.h` · macro · since 0.3

How many cb_verdict_class values there are (the size of cb_judge_info.by_class).

```c
#define CB_VERDICT_CLASSES 7
```

## cb_judge_options

`judge.h` · type · since 0.3

How a judge call works. Make one with CB_JUDGE_OPTIONS_INIT.

```c
typedef struct cb_judge_options {
    uint32_t struct_size;
    const cb_work* work;
} cb_judge_options;
```

| Field | |
|---|---|
| `struct_size` | sizeof(cb_judge_options). |
| `work` | NULL, or the progress (steps "prepare", "build" and "judge": functions run of those to run) and the cancel token. The judge tells from its own threads, one call at a time. A stop is seen between functions; what was judged is kept in the store. |

## CB_JUDGE_OPTIONS_INIT

`judge.h` · macro · since 0.3

The defaults of cb_judge_options.

```c
#define CB_JUDGE_OPTIONS_INIT {sizeof(cb_judge_options), NULL}
```

## cb_judge_info

`judge.h` · type · since 0.3

What cb_module_judge found.

```c
typedef struct cb_judge_info {
    const char* lane;
    size_t functions;
    size_t judged;
    size_t kept;
    size_t by_class[CB_VERDICT_CLASSES];
} cb_judge_info;
```

| Field | |
|---|---|
| `lane` | the lane that judged the module ("win32", "ne" ...), owned by the binary. |
| `functions` | every function of the module the lane judges. |
| `judged` | of those, judged by this call (the others had a verdict for their C in the store). |
| `kept` | of those, whose verdict was kept because the code built is the code that was judged. |
| `by_class` | the module's functions by cb_verdict_class. |

## cb_verdict

`judge.h` · type · since 0.3

What the judge said of one function.

```c
typedef struct cb_verdict {
    uint32_t verdict_class;
    const char* word;
    const char* reason;
    const char* built_name;
    const char* key;
} cb_verdict;
```

| Field | |
|---|---|
| `verdict_class` | a cb_verdict_class. |
| `word` | the class as the store spells it ("verified", "weak", "identified", "unverified", "not-judged", "no-compile", "no-source"). |
| `reason` | why the judge said so, or the compiler's message; "" when it said nothing. |
| `built_name` | the name the lane built the function by; "" when it built nothing. |
| `key` | the function's key in the store (its address in lower-case hex: "bfea1000"). |

## cb_module_judge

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

**Samples.** [samples/JudgeTwoBuilds/main.c](../../../samples/JudgeTwoBuilds/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_module_judge](functions/cb_module_judge.md)

## cb_function_verdict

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

**Samples.** [samples/JudgeTwoBuilds/main.c](../../../samples/JudgeTwoBuilds/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_function_verdict](functions/cb_function_verdict.md)

