[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_free

`l2.h` · function · since 0.3

Free a document and every node record of it.

```c
void cb_l2_free(cb_l2_doc* doc);
```

| Parameter | |
|---|---|
| `doc` | NULL (nothing happens), or a document. |

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

