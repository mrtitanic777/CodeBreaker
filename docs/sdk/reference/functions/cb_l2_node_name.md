[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_node_name

`l2.h` · function · since 0.3

The name the node declares or uses: a function's, a parameter's, a local's, a called function's, a field's.

```c
const char* cb_l2_node_name(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a string the document owns; "" for a node with no name, or a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

