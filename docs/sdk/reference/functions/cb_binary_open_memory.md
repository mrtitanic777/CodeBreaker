[The reference](../README.md) · [binary.h](../binary_h.md)

# cb_binary_open_memory

`binary.h` · function · since 0.2

Open a file that is in memory (a download, a member of an archive) and read what it is, as cb_binary_open does.

```c
cb_status cb_binary_open_memory(const void* data, size_t size, const char* name, cb_binary** out);
```

| Parameter | |
|---|---|
| `data` | the file's bytes. They are copied: the buffer may be freed when the call returns. |
| `size` | how many bytes; 0 makes an empty binary (its format is ""). |
| `name` | the file's name, UTF-8 ("lz32.dll"): a few formats are known by it, and cb_binary_path gives it back. NULL is "memory". |
| `out` | receives the binary; close it with cb_binary_close. Left NULL when the call fails. |

**Returns.** CB_OK, also for bytes CodeBreaker does not recognise; CB_ERROR_INVALID_ARGUMENT for a NULL out, or NULL data with a size; CB_ERROR_NOT_INITIALIZED before cb_init.

**Ownership.** The caller owns the binary. The calls that run programs on a file (decompile, judge, l2) write the bytes once to the state folder (cb_init), under their digest, when they first need one.

**Thread safety.** Any thread.

**Samples.** [samples/HelloBinary/main.c](../../../../samples/HelloBinary/main.c)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp](../../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_test.cpp)

