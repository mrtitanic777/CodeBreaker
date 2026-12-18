# translate.h

[The reference](README.md)

```
cb/translate.h -- a source file in one language translated into another through L2, and proved: both programs built, run and
compared.

    cb_translation* t;
    if (cb_file_translate("primes.py", "cpp17", "out", NULL, &t) == CB_OK) {
        if (cb_translation_verdict(t) == CB_TRANSLATION_AGREES) puts(cb_translation_checked(t));    out/ holds primes.cpp
        else printf("not handed over: %s\n", cb_translation_detail(t));
        cb_translation_free(t);
    }

Every front end writes L2 and every back end reads it; a path is a pair of them that is wired end to end with a proof
(cb_translate_path_list). A translation is never handed over unless both programs ran and did the same: CB_TRANSLATION_AGREES is the
only verdict that writes files into the out folder. Each path needs its tools on this computer (Python and a C++17 compiler for
python -> cpp17, the .NET SDK for C#, a JDK for Java); the path's `needs` names them.
```

## cb_language

`translate.h` · type · since 0.3

One language CodeBreaker reads or writes.

```c
typedef struct cb_language {
    const char* id;
    const char* name;
    const char* extensions;
    uint32_t reads;
    uint32_t writes;
} cb_language;
```

| Field | |
|---|---|
| `id` | the name the calls take ("python", "cpp17", "csharp", "java" ...). |
| `name` | as people write it ("Python", "C++17"). |
| `extensions` | the file extensions it is read from, separated by spaces (".py"); "" for a language that is only written. |
| `reads` | 1 when a front end reads it. |
| `writes` | 1 when a back end writes it. |

## cb_language_list

`translate.h` · function · since 0.3

Every language, in a fixed order.

```c
const cb_language* cb_language_list(size_t* count);
```

| Parameter | |
|---|---|
| `count` | receives how many there are. |

**Returns.** the first of count records the library owns, valid while it is loaded.

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_language_list](functions/cb_language_list.md)

## cb_translate_path

`translate.h` · type · since 0.3

One translation wired end to end.

```c
typedef struct cb_translate_path {
    const char* from;
    const char* to;
    const char* proof;
    const char* needs;
} cb_translate_path;
```

| Field | |
|---|---|
| `from` | the language it reads (a cb_language id). |
| `to` | the language it writes. |
| `proof` | how a translation along it is proved, in words. |
| `needs` | the tools it needs, separated by spaces ("python cxx"). |

## cb_translate_path_list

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

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_translate_path_list](functions/cb_translate_path_list.md)

## cb_translation_verdict_kind

`translate.h` · enum · since 0.3

How a translation ended.

```c
typedef enum cb_translation_verdict_kind {
    CB_TRANSLATION_AGREES = 0,         /* translated, built, run beside the original: the same output and exit code */
    CB_TRANSLATION_REFUSED = 1,        /* the front end or the back end declined something in the program */
    CB_TRANSLATION_BAD_INPUT = 2,      /* the original did not build or run, so there is nothing to compare with */
    CB_TRANSLATION_COMPILE_FAILED = 3, /* the translation was written but did not build */
    CB_TRANSLATION_DIFFERS = 4         /* both ran and did not do the same */
} cb_translation_verdict_kind;
```

## cb_translation

`translate.h` · type · since 0.3

What cb_file_translate did. Opaque; cb_translation_free frees it.

```c
typedef struct cb_translation cb_translation;
```

## cb_translate_options

`translate.h` · type · since 0.3

How cb_file_translate works. Make one with CB_TRANSLATE_OPTIONS_INIT.

```c
typedef struct cb_translate_options {
    uint32_t struct_size;
    const char* from;
    const cb_work* work;
} cb_translate_options;
```

| Field | |
|---|---|
| `struct_size` | sizeof(cb_translate_options). |
| `from` | the language of the input (a cb_language id); NULL: the one its extension says. |
| `work` | NULL, or the progress (steps "translate": functions written; "check": the proof's steps) and the cancel token, seen between steps. |

## CB_TRANSLATE_OPTIONS_INIT

`translate.h` · macro · since 0.3

The defaults of cb_translate_options.

```c
#define CB_TRANSLATE_OPTIONS_INIT {sizeof(cb_translate_options), NULL, NULL}
```

## cb_file_translate

`translate.h` · function · since 0.3

Translate one source file and prove the result.

```c
cb_status cb_file_translate(const char* input, const char* to, const char* out_dir, const cb_translate_options* options, cb_translation** out);
```

| Parameter | |
|---|---|
| `input` | the source file, UTF-8. |
| `to` | the language to write (a cb_language id: "cpp17"). |
| `out_dir` | the folder the translation is written into (made); written only when the verdict is CB_TRANSLATION_AGREES. |
| `options` | NULL for the defaults. |
| `out` | receives what happened; free it with cb_translation_free. Left NULL when the call fails. |

**Returns.** CB_OK whenever the translation ran to a verdict (read it with cb_translation_verdict); CB_ERROR_NOT_FOUND for a missing input file, or a tool the path needs that is not on this computer (the message names it); CB_ERROR_UNSUPPORTED when no path goes from the input's language to `to`; CB_ERROR_CANCELLED when the options' work said to stop; CB_ERROR_INVALID_ARGUMENT for a NULL argument; CB_ERROR_NOT_INITIALIZED before cb_init.

**Ownership.** The caller owns the translation. The working files are made under the state folder and removed.

**Thread safety.** Any thread; calls on different files run side by side.

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_file_translate](functions/cb_file_translate.md)

## cb_translation_verdict

`translate.h` · function · since 0.3

How the translation ended.

```c
cb_translation_verdict_kind cb_translation_verdict(const cb_translation* translation);
```

| Parameter | |
|---|---|
| `translation` | the translation. |

**Returns.** a cb_translation_verdict_kind; CB_TRANSLATION_REFUSED for a NULL translation.

**Thread safety.** Any thread.

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_translation_verdict](functions/cb_translation_verdict.md)

## cb_translation_detail

`translate.h` · function · since 0.3

Why it did not agree, or the first difference.

```c
const char* cb_translation_detail(const cb_translation* translation);
```

| Parameter | |
|---|---|
| `translation` | the translation. |

**Returns.** a string the translation owns; "" when it agrees, or for a NULL translation.

**Thread safety.** Any thread.

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_translation_detail](functions/cb_translation_detail.md)

## cb_translation_checked

`translate.h` · function · since 0.3

When it agrees, what was run beside what, in a sentence.

```c
const char* cb_translation_checked(const cb_translation* translation);
```

| Parameter | |
|---|---|
| `translation` | the translation. |

**Returns.** a string the translation owns; "" when it did not agree, or for a NULL translation.

**Thread safety.** Any thread.

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_translation_checked](functions/cb_translation_checked.md)

## cb_translation_files

`translate.h` · function · since 0.3

What was written into the out folder, relative to it, with / between folders.

```c
const char* const* cb_translation_files(const cb_translation* translation, size_t* count);
```

| Parameter | |
|---|---|
| `translation` | the translation. |
| `count` | receives how many there are (0 when it did not agree). |

**Returns.** the first of count strings the translation owns; NULL when there are none.

**Thread safety.** Any thread.

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_translation_files](functions/cb_translation_files.md)

## cb_translation_free

`translate.h` · function · since 0.3

Free a translation (the files it wrote stay).

```c
void cb_translation_free(cb_translation* translation);
```

| Parameter | |
|---|---|
| `translation` | NULL (nothing happens), or a translation. |

**Thread safety.** Any thread.

**Samples.** [samples/Translate/main.c](../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_translation_free](functions/cb_translation_free.md)

