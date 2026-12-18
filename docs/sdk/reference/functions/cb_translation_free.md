[The reference](../README.md) · [translate.h](../translate_h.md)

# cb_translation_free

`translate.h` · function · since 0.3

Free a translation (the files it wrote stay).

```c
void cb_translation_free(cb_translation* translation);
```

| Parameter | |
|---|---|
| `translation` | NULL (nothing happens), or a translation. |

**Thread safety.** Any thread.

**Samples.** [samples/Translate/main.c](../../../../samples/Translate/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

