[The reference](../README.md) · [binary.h](../binary_h.md)

# cb_binary_format

`binary.h` · function · since 0.1

What the file is: "PE", "NE", "LE", "LX", "W3" or "MZ" for an executable.

```c
const char* cb_binary_format(const cb_binary* binary);
```

Any other file CodeBreaker identified gives the format line of what it was ("NES ROM", "Xbox 360 XEX" ...). A file that a format
driver you added claims (a Formats.*.dll beside cbsdk.dll) gives the driver's name for it.

**Returns.** a string the binary owns; "" when the file is not one CodeBreaker knows, or for a NULL binary.

**Samples.** [samples/DisasmAnyCpu/main.c](../../../../samples/DisasmAnyCpu/main.c), [samples/HelloBinary/main.c](../../../../samples/HelloBinary/main.c)

**Tests.** [sdk/CodeBreaker.Sdk/tests/sdk_test.cpp](../../../../sdk/CodeBreaker.Sdk/tests/sdk_test.cpp)

