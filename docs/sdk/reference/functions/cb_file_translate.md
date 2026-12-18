[The reference](../README.md) · [translate.h](../translate_h.md)

# cb_file_translate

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

**Samples.** [samples/Translate/main.c](../../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

