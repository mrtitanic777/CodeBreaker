[The reference](../README.md) · [cb.h](../cb_h.md)

# cb_cancel_requested

`cb.h` · function · since 0.2

Whether cb_cancel_request was called on the token.

```c
int cb_cancel_requested(const cb_cancel* cancel);
```

**Returns.** 1 when it was, else 0 (also for a NULL token).

**Thread safety.** Any thread, at any time.

**Tests.** [src/sdk/sdk_test.cpp](../../../../src/sdk/sdk_test.cpp)

