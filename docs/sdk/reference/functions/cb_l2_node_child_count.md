[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_node_child_count

`l2.h` · function · since 0.3

How many nodes this node holds (in the slots a walk follows).

```c
size_t cb_l2_node_child_count(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** the count; 0 for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

