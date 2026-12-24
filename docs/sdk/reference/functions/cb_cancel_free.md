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

**Tests.** [sdk/CodeBreaker.Sdk/tests/sdk_engines_test.cpp](../../../../sdk/CodeBreaker.Sdk/tests/sdk_engines_test.cpp), [sdk/CodeBreaker.Sdk/tests/sdk_test.cpp](../../../../sdk/CodeBreaker.Sdk/tests/sdk_test.cpp)

