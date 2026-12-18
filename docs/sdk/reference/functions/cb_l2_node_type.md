[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_node_type

`l2.h` · function · since 0.3

The type of an expression, as L2 writes it ("i32", "u8*", "void").

```c
const char* cb_l2_node_type(const cb_l2_node* node);
```

Of a declaration, the type of what it declares, where L2 keeps one on the node.

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a string the document owns; "" when the node has no type, or for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

