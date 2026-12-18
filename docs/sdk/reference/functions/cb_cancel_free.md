[The reference](../README.md) · [cb.h](../cb_h.md)

# cb_cancel_free

`cb.h` · function · since 0.2

Free a token.

```c
void cb_cancel_free(cb_cancel* cancel);
```

| Parameter | |
|---|---|
| `cancel` | NULL (nothing happens), or a token no running call is using. |

**Thread safety.** Any thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

