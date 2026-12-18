[The reference](../README.md) · [l2.h](../l2_h.md)

# cb_l2_node_kind

`l2.h` · function · since 0.3

The node's kind as L2 spells it ("MethodDecl", "Block", "If", "Binary", "Call", "Name", "Literal" ...).

```c
const char* cb_l2_node_kind(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a string the library owns, valid while it is loaded; "" for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

