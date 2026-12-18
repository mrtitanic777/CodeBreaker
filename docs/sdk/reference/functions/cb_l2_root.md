[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_root

`l2.h` · function · since 0.3

The document's root node (for a decompiled function, its declaration).

```c
const cb_l2_node* cb_l2_root(const cb_l2_doc* doc);
```

| Parameter | |
|---|---|
| `doc` | the document. |

**Returns.** the root, owned by the document; NULL for a NULL doc.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

