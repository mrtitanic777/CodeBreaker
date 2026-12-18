[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_node_child

`l2.h` · function · since 0.3

One node this node holds, in source order.

```c
const cb_l2_node* cb_l2_node_child(const cb_l2_node* node, size_t index);
```

| Parameter | |
|---|---|
| `node` | the node. |
| `index` | from 0 to cb_l2_node_child_count - 1. |

**Returns.** the child, owned by the document; NULL for an index past the end or a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

