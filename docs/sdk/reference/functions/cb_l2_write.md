[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_write

`l2.h` · function · since 0.3

A document, or one node and everything under it, as L2 JSON (two-space indented).

```c
cb_status cb_l2_write(const cb_l2_doc* doc, const cb_l2_node* node, cb_string* out);
```

| Parameter | |
|---|---|
| `doc` | the document. |
| `node` | NULL for the whole document, or one of its nodes. |
| `out` | receives the text. Free it with cb_string_free. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL doc or out, or a node of another document.

**Ownership.** The caller owns the string.

**Thread safety.** The document's thread.

**Samples.** [samples/WalkL2/main.cpp](../../../../samples/WalkL2/main.cpp)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

