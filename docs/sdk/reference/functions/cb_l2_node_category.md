[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_node_category

`l2.h` · function · since 0.3

Whether the node is a declaration, a statement or an expression.

```c
cb_l2_category cb_l2_node_category(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a cb_l2_category; CB_L2_DECLARATION for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

