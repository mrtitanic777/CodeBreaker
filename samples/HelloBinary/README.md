# HelloBinary

Opens a file with `cb_binary_open` and prints what it is: `cb_binary_format`, `cb_binary_arch`, the sections, imports, exports,
resources and symbols (records that point into the binary, valid until `cb_binary_close`), and the functions the file names. Plain C.

`--memory` reads the file into memory first and opens it with `cb_binary_open_memory` (the same binary, from bytes). `--analyze`
adds the functions found by reading the code (`cb_binary_analyze`, with a `cb_work` whose progress `--time` shows).

```
HelloBinary lz32.dll
HelloBinary lzexpand.dll                       a 16-bit module: segment:offset addresses
HelloBinary lzexpand.dll --analyze --memory    from memory, with the functions analysis finds
```
