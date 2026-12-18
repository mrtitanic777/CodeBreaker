[The reference](../README.md) · [translate.h](../translate_h.md)

# cb_translation_verdict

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

**Samples.** [samples/Translate/main.c](../../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

