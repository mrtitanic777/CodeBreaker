[The reference](../README.md) · [cb.h](../cb_h.md)

# cb_cancel_create

`cb.h` · function · since 0.2

A new token, not yet asking anything to stop.

```c
cb_status cb_cancel_create(cb_cancel** out);
```

| Parameter | |
|---|---|
| `out` | receives the token; free it with cb_cancel_free. Left NULL when the call fails. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL out.

**Ownership.** The caller owns the token, and keeps it until no call that was given it is running.

**Thread safety.** Any thread, at any time (cb_init is not needed).

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp), [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

