[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_node_line

`l2.h` · function · since 0.3

The line of the source the node is on (a front end that reads source), or 0 when it has none (a decompiled function).

```c
uint32_t cb_l2_node_line(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** the line, 1-based; 0 when not known, or for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

