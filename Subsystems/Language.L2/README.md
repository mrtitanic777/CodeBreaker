# Language.L2

## Purpose

L2, the typed tree every front end writes and every back end reads: the tree and its index, rewriting and desugaring,
the C and C++17 back ends on the tree, and native_l2, the facade the decompiler writes C and C++ through. It sits a
layer below the decompiler, which emits into it.

Split out of the old `src/translate` by stage 2 (docs/MIGRATION.md): the old build already made these files their own
library, `cb_l2`; now they have their own folder too. It leaves the migrated state when it meets every rule of RULES.md.

## Exports

None yet: other components use its C++ headers directly while it is migrated.

## Dependencies

Runtime.lib
