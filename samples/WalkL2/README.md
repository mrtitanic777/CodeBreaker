# WalkL2

A function as L2, CodeBreaker's one intermediate form: `cb_l2_open_function` gives the document the decompiler made of a 32-bit x86
function (the tree its C is written from), and the walk prints each node's kind, category, name, type and line (`cb_l2_node_*`) and
counts the kinds. The same walk reads any L2 document (`--read`: a C# program's, a Java program's) through `cb_l2_read`. At the end the
document is written as L2 JSON (`cb_l2_write`), read back, and the two trees compared. In C++, through `cb.hpp` (`L2Doc`, `L2Node`).

```
WalkL2 lz32.dll LZCopy
WalkL2 --read csharp_sieve.l2.json
```
