[The reference](../README.md) · [cb.h](../cb_h.md)

# cb_cancel_request

`cb.h` · function · since 0.2

Ask every call that was given this token to stop.

```c
void cb_cancel_request(cb_cancel* cancel);
```

A call sees it at its next step and returns CB_ERROR_CANCELLED; what it finished before is kept (the decompiler's and the
judge's results stay in the state folder, so asking again goes on from there). The token stays cancelled.

| Parameter | |
|---|---|
| `cancel` | NULL (nothing happens), or a token. |

**Thread safety.** Any thread, at any time, also while calls are using the token.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

