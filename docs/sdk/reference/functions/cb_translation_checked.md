[The reference](../README.md) · [translate.h](../translate_h.md)

# cb_translation_checked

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

**Samples.** [samples/Translate/main.c](../../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

