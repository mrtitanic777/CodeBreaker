# cb.h

[The reference](README.md)

```
cb/cb.h -- the CodeBreaker SDK: the version, starting and stopping the library, errors, strings and the handle types.

    cb_init(NULL);                                   once, before any other call that does work
    cb_binary* b;
    if (cb_binary_open("lz32.dll", &b) != CB_OK)     every call that can fail returns a cb_status
        fprintf(stderr, "%s\n", cb_last_error());    and says why, in plain words, on this thread
    ...
    cb_binary_close(b);
    cb_shutdown();

The SDK is a plain C interface: opaque handles (cb_binary, cb_function, cb_instructions), cb_status results, records that point
into the library's own structures (valid while the handle that gave them is open), and cb_string values the caller frees with
cb_string_free. Text is UTF-8 everywhere, paths included. cb.hpp wraps it for C++ (RAII handles, std::string_view, std::span).

A call that may take long takes a cb_work: a progress callback and a cb_cancel token, both optional.

The other headers: binary.h (open any file), disasm.h (instructions of any described CPU), decompile.h (a function or a module
as C), judge.h (a function's verdict: the rebuilt function run beside the original), l2.h (a function as an L2 document, walked),
translate.h (a source file to another language), emulate.h (a CPU from its description: memory, registers, run, trace). Include
them one by one, or include cb.hpp for all of them.
```

## cb_status

`cb.h` · enum · since 0.1

What a call did. CB_OK is 0; every other value is a failure, and cb_last_error() says what failed and what to do.

```c
typedef enum cb_status {
    CB_OK = 0,
    CB_ERROR_INVALID_ARGUMENT = 1, /* a NULL handle or output, an option the call does not take, a name it does not know */
    CB_ERROR_NOT_INITIALIZED = 2,  /* cb_init was not called (or every cb_init was matched by cb_shutdown) */
    CB_ERROR_NOT_FOUND = 3,        /* a file, a function, a processor or a program CodeBreaker needs is not there */
    CB_ERROR_IO = 4,               /* a file could not be read or written */
    CB_ERROR_FORMAT = 5,           /* the input is not what it says it is, or is damaged */
    CB_ERROR_UNSUPPORTED = 6,      /* the input is understood, but this does not do that with it yet */
    CB_ERROR_TOOL = 7,             /* a program CodeBreaker runs (the native decompiler) failed */
    CB_ERROR_BUFFER_TOO_SMALL = 8, /* a caller-owned buffer is too small; the call said how much is needed */
    CB_ERROR_INTERNAL = 9,         /* a bug in CodeBreaker: please report it with the message */
    CB_ERROR_CANCELLED = 10        /* the call stopped early because its cb_work said to (since 0.2) */
} cb_status;
```

## cb_version

`cb.h` · function · since 0.1

The version of the library that is loaded, as CB_SDK_MAKE_VERSION makes it.

```c
uint32_t cb_version(void);
```

Compare it with CB_SDK_VERSION (the headers') to find a program running on another library than it was built with: the same major
version and a minor version at least the headers' is compatible.

**Returns.** the library's version number.

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Samples.** [samples/framework/framework.c](../../../samples/framework/framework.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_version](functions/cb_version.md)

## cb_version_string

`cb.h` · function · since 0.1

The version of the library that is loaded, as text ("major.minor.patch").

```c
const char* cb_version_string(void);
```

**Returns.** a string the library owns, valid while it is loaded.

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Samples.** [samples/framework/framework.c](../../../samples/framework/framework.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_version_string](functions/cb_version_string.md)

## cb_status_name

`cb.h` · function · since 0.1

The name of a status ("CB_ERROR_NOT_FOUND"), for logs.

```c
const char* cb_status_name(cb_status status);
```

| Parameter | |
|---|---|
| `status` | any value; one that is not a cb_status gives "CB_ERROR_UNKNOWN". |

**Returns.** a string the library owns, valid while it is loaded.

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Samples.** [samples/HelloDecompile/main.cpp](../../../samples/HelloDecompile/main.cpp), [samples/WalkL2/main.cpp](../../../samples/WalkL2/main.cpp), [samples/framework/framework.c](../../../samples/framework/framework.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_status_name](functions/cb_status_name.md)

## cb_last_error

`cb.h` · function · since 0.1

What the last call on this thread that failed said: what failed, on which input, and what to do.

```c
const char* cb_last_error(void);
```

A call that succeeds does not change it.

**Returns.** a string the library owns, valid until the next call on this thread that fails; "" when no call has failed.

**Thread safety.** Each thread has its own.

**Samples.** [samples/framework/framework.c](../../../samples/framework/framework.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_last_error](functions/cb_last_error.md)

## cb_init_options

`cb.h` · type · since 0.1

How cb_init sets the library up. Make one with CB_INIT_OPTIONS_INIT and change what you need.

```c
typedef struct cb_init_options {
    uint32_t struct_size;
    const char* data_root;
    const char* state_dir;
} cb_init_options;
```

| Field | |
|---|---|
| `struct_size` | sizeof(cb_init_options): lets a later library tell what an older program gave it. |
| `data_root` | the folder of CodeBreaker's data (config/, languages/). NULL: CB_CHECKOUT_ROOT when set, else share/codebreaker beside the folder cbsdk.dll is in (the installed layout), else the CodeBreaker checkout the library was built in. |
| `state_dir` | a folder CodeBreaker may write to (its caches and knowledge base). NULL: CB_STATE when set, else %LOCALAPPDATA%\CodeBreaker\sdk (Windows) or $HOME/.cache/codebreaker/sdk. |

## CB_INIT_OPTIONS_INIT

`cb.h` · macro · since 0.1

The defaults of cb_init_options.

```c
#define CB_INIT_OPTIONS_INIT {sizeof(cb_init_options), NULL, NULL}
```

## cb_init

`cb.h` · function · since 0.1

Set the library up. Call it once before any other call that does work; each cb_init is matched by a cb_shutdown.

```c
cb_status cb_init(const cb_init_options* options);
```

The first call decides the data root and the state folder. For this process it sets CB_CHECKOUT_ROOT, CB_STATE and, when the data root
has them, CB_LANGUAGES_DIR, CB_DECOMPILER_BIN and CB_THIRD_PARTY_BIN: the settings the engines read (a value already set is kept).

| Parameter | |
|---|---|
| `options` | NULL for the defaults. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a struct_size this library does not know, or a later call naming another data root or state folder than the first; CB_ERROR_NOT_FOUND when the data root has no config/ folder; CB_ERROR_IO when the state folder cannot be made.

**Thread safety.** Any thread; calls are serialized.

**Samples.** [samples/framework/framework.c](../../../samples/framework/framework.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_init](functions/cb_init.md)

## cb_shutdown

`cb.h` · function · since 0.1

Undo one cb_init. The last one frees what the library made (the decompiler and its caches).

```c
void cb_shutdown(void);
```

Close every handle before the last cb_shutdown; a handle used after it is undefined behaviour. A cb_shutdown with no cb_init does nothing.

**Thread safety.** Any thread, when no other call is running.

**Samples.** [samples/framework/framework.c](../../../samples/framework/framework.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_shutdown](functions/cb_shutdown.md)

## cb_string

`cb.h` · type · since 0.1

Text the library made for the caller: data is NUL-terminated UTF-8, size its length without the NUL.

```c
typedef struct cb_string {
    char* data;
    size_t size;
} cb_string;
```

The caller frees it with cb_string_free. A cb_string a call failed to fill is left {NULL, 0}.

| Field | |
|---|---|
| `data` | the text, NUL-terminated; NULL when empty or freed. |
| `size` | its length in bytes, without the NUL. |

## cb_string_free

`cb.h` · function · since 0.1

Free a cb_string the library made, and set it to {NULL, 0}.

```c
void cb_string_free(cb_string* string);
```

| Parameter | |
|---|---|
| `string` | NULL, or a cb_string a call filled (freeing one twice is safe: the first sets it empty). |

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_string_free](functions/cb_string_free.md)

## cb_cancel

`cb.h` · type · since 0.2

A token that asks long calls to stop. Opaque; cb_cancel_create makes one, cb_cancel_free frees it.

```c
typedef struct cb_cancel cb_cancel;
```

## cb_cancel_create

`cb.h` · function · since 0.2

A new token, not yet asking anything to stop.

```c
cb_status cb_cancel_create(cb_cancel** out);
```

| Parameter | |
|---|---|
| `out` | receives the token; free it with cb_cancel_free. Left NULL when the call fails. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL out.

**Ownership.** The caller owns the token, and keeps it until no call that was given it is running.

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_cancel_create](functions/cb_cancel_create.md)

## cb_cancel_request

`cb.h` · function · since 0.2

Ask every call that was given this token to stop.

```c
void cb_cancel_request(cb_cancel* cancel);
```

A call sees it at its next step and returns CB_ERROR_CANCELLED; what it finished before is kept (the decompiler's and the
judge's results stay in the state folder, so asking again goes on from there). The token stays cancelled.

| Parameter | |
|---|---|
| `cancel` | NULL (nothing happens), or a token. |

**Thread safety.** Any thread, at any time, also while calls are using the token.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_cancel_request](functions/cb_cancel_request.md)

## cb_cancel_requested

`cb.h` · function · since 0.2

Whether cb_cancel_request was called on the token.

```c
int cb_cancel_requested(const cb_cancel* cancel);
```

**Returns.** 1 when it was, else 0 (also for a NULL token).

**Thread safety.** Any thread, at any time.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_cancel_requested](functions/cb_cancel_requested.md)

## cb_cancel_free

`cb.h` · function · since 0.2

Free a token.

```c
void cb_cancel_free(cb_cancel* cancel);
```

| Parameter | |
|---|---|
| `cancel` | NULL (nothing happens), or a token no running call is using. |

**Thread safety.** Any thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

[The page of cb_cancel_free](functions/cb_cancel_free.md)

## cb_progress_fn

`cb.h` · callback · since 0.2

Told how far a long call is.

```c
typedef int (*cb_progress_fn)(void* user, const char* step, uint64_t done, uint64_t total);
```

`step` names what it is doing ("decompile", "build", "judge", "analyze"); `done` of `total` are counted in that step's own units
(functions, files); total is 0 when it is not known. Return 0 to go on, anything else to stop the call as cb_cancel_request would.

## cb_work

`cb.h` · type · since 0.2

How a long call reports and stops. Make one with CB_WORK_INIT and set what you need.

```c
typedef struct cb_work {
    uint32_t struct_size;
    cb_progress_fn progress;
    void* user;
    cb_cancel* cancel;
} cb_work;
```

| Field | |
|---|---|
| `struct_size` | sizeof(cb_work). |
| `progress` | NULL, or called from the thread that made the call, at its start, about once a second while it works, and at its end. |
| `user` | handed to progress. |
| `cancel` | NULL, or a token that stops the call. |

## CB_WORK_INIT

`cb.h` · macro · since 0.2

The defaults of cb_work (no progress, no token).

```c
#define CB_WORK_INIT {sizeof(cb_work), NULL, NULL, NULL}
```

## cb_binary

`cb.h` · type · since 0.1

An open file of any format CodeBreaker reads (binary.h). Opaque; cb_binary_open makes one, cb_binary_close frees it.

```c
typedef struct cb_binary cb_binary;
```

## cb_function

`cb.h` · type · since 0.1

One function of an open binary (binary.h, decompile.h). Opaque; owned by its binary, valid until it is closed.

```c
typedef struct cb_function cb_function;
```

## cb_instructions

`cb.h` · type · since 0.1

The instructions one cb_disasm call read (disasm.h). Opaque; cb_instructions_free frees it.

```c
typedef struct cb_instructions cb_instructions;
```

