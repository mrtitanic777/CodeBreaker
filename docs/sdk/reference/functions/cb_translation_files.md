[The reference](../README.md) · [translate.h](../translate_h.md)

# cb_translation_files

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

**Samples.** [samples/Translate/main.c](../../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

