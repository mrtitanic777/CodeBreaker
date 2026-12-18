[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_read

`l2.h` · function · since 0.3

An L2 document from its JSON text (what cb_l2_write gives, or any front end of CodeBreaker writes).

```c
cb_status cb_l2_read(const char* json, size_t size, cb_l2_doc** out);
```

| Parameter | |
|---|---|
| `json` | the text, UTF-8; need not be NUL-terminated. A JSON array (a front end's units, a document each) is read as the Module that holds them. |
| `size` | its length in bytes. |
| `out` | receives the document; free it with cb_l2_free. Left NULL when the call fails. |

**Returns.** CB_OK; CB_ERROR_FORMAT for text that is not JSON, or JSON that is not an L2 document (the message says where); CB_ERROR_INVALID_ARGUMENT for a NULL argument.

**Ownership.** The caller owns the document; the text is not kept.

**Thread safety.** Any thread (cb_init is not needed).

**Samples.** [samples/WalkL2/main.cpp](../../../../samples/WalkL2/main.cpp)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

