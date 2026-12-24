[Documentation](../README.md) / Design

# The .NET decompiler and Java to C#

CodeBreaker turns a .NET program back into C# with its own C++ port of ILSpy's decompiler engine, and writes C# for Java and other
languages with the same back end. (Java is decompiled by CodeBreaker's C++ port of Fernflower.) This page covers the port, how it
reaches [L2](l2.md), and Java to C#.

## At a glance

| Question | Answer |
|---|---|
| What decompiles a .NET program? | A C++20 port of ILSpy 11.0's engine, inside the program; no .NET and no `ilspycmd` needed |
| How well does it match? | The C# it writes is byte for byte `ilspycmd` 11.0's on 117 of 121 inputs (2026-11-27); the other four are known differences |
| How does it use L2? | The ILAst is lowered into L2, and ILSpy's builders read L2 |
| How does Java become C#? | Java lowered into L2, a rule set restates it as .NET, ILSpy's writer writes it |
| Biggest open item | Decompiled Java bytecode to C# (stage 15, step 4) is not finished |

**Jump to:** [The port](#the-net-decompiler) · [Stages](#stages-of-the-port) · [Proof](#how-each-stage-is-proved) ·
[ILAst in L2](#the-ilast-in-l2) · [Java to C#](#java-to-c-through-the-one-c-back-end) · [Limits](#limits-and-open-work)

## The .NET decompiler

Any PE file with a CLR header (32- or 64-bit, `.exe` or `.dll`) is decompiled in the program. Convert's `dotnet` route and the XNA
lane call it in-process (`subsystems/Xna/src/run.cpp`).

- If the `ilspycmd` setting names a program, that runs instead, which is how its output is compared.
- An obfuscated assembly is cleaned first by `de4dot`, a separate program, where it is found.

### Provenance and licence

- **Upstream:** [ILSpy](https://github.com/icsharpcode/ILSpy), tag v11.0 (commit `cdeae656f`), engine `ICSharpCode.Decompiler`. MIT
  licence, copyright the ILSpy team. `subsystems/DotNet/src/decompiler/NOTICE` keeps both, and every header names the upstream
  classes it ports.
- **The oracle** for every stage is `ilspycmd` 11.0.0.9375, the same version as the port.
- **Size:** upstream is about 86,000 lines of C# code (without blank lines, comments and lone braces); `subsystems/DotNet` is about
  170,000 lines of `.cpp` and `.hpp`, tests included.
- **Metadata:** ILSpy uses .NET's `System.Reflection.Metadata`, which is not part of ILSpy. `subsystems/DotNet/src/metadata` is
  CodeBreaker's own reader, written from ECMA-335 on top of `formats/pe`, with the same names where the port calls it.

### Rules for the port

- **Typed, idiomatic C++20:** classes for ILSpy's classes, virtual visitors or one dispatch over the opcode, UTF-8 `std::string`.
- **Arenas for trees:** the ILAst lives in an `ILArena` per method.
- **Iteration order is upstream's** wherever output depends on it (a C# `Dictionary` keeps insertion order in practice, so ordered
  containers are used).
- **Instructions by hand:** upstream generates `Instructions.cs` from a template; the port writes readable classes.
- **.NET's own text and number rules** that output depends on (Unicode categories, the "R" format, decimal arithmetic, ICU culture
  order) are copied exactly; the oracle `NetText` checks them on 16,000 values.
- **Non-upstream code says so** in its header ("Not upstream code"): the CIL lane, `L2Body`, the plain lowering, one flag on
  `EntityDeclaration`.

Left out: PDB writing (`DebugInfo/`), `Instrumentation/`, `DebugSteps/` and WebCil (only interface headers of the first two exist).

## Stages of the port

Each stage ended with something that ran and its tests (`dotnet.*` in `cb_tests`). The code cites these numbers.

| # | Stage | Upstream | State |
|---|---|---|---|
| 0 | ECMA-335 metadata reader | CodeBreaker's own | Done |
| 1 | ILSpy's metadata layer | `Metadata/` | Done |
| 2 | IL disassembler | `Disassembler/`, `Output/` | Done |
| 3 | Type system | `TypeSystem/`, `Semantics/`, `Util/` | Done |
| 4 | IL AST | `IL/`, `IL/Instructions/` | Done |
| 5 | Control flow | `IL/ControlFlow/`, `FlowAnalysis/` | Done |
| 6a, 6b | IL transforms: core, then C# features | `IL/Transforms/` | Done |
| 7 | C# syntax tree and writer | `CSharp/Syntax/`, `OutputVisitor/` | Done |
| 8 | C# resolver | `CSharp/Resolver/` | Done |
| 9 | C# from ILAst | `CSharp/` builders | Done |
| 10 | C# transforms | `CSharp/Transforms/` | Done |
| 11 | Project output, resources, documentation | `ProjectDecompiler/`, `Humanizer/`, `Documentation/` | Done |
| 12 | `ilspycmd`'s command line, and the switch to the port | `ilspycmd/` | Done |
| 13 | L2 carries the ILAst losslessly | Ours | Done, except the document round trip with entities |
| 14 | The builders read L2 | Ours | Done |
| 15 | Java to C# through the same back end | Ours | Partly done |

## How each stage is proved

The finish line for every test assembly: the C# the port writes is the C# `ilspycmd` 11.0 writes, byte for byte.

- **Oracle programs** in `subsystems/DotNet/tests/testdata/oracle/` (`MetadataDump`, `TypeSystemDump`, `DecompilerDump`, `NetText`),
  built against ICSharpCode.Decompiler 11.0 from NuGet, dump what each stage makes. `testdata\build.cmd` makes inputs and goldens and
  needs the .NET 9 SDK and `ilspycmd` 11.0; the tests need neither.
- **Goldens in the repository** are for the assembly `Sample` (32 and 64-bit): metadata, IL, type system, ILAst and `ilspycmd`'s
  text for its command cases (`golden/ilspycmd`).

> [!IMPORTANT]
> The wide inputs are not in the repository, so the results below cannot be repeated from it alone. They are ILSpy's Pretty test
> cases (115 files, MIT; 112 build with Roslyn 4) and real assemblies: System.Linq, System.Text.Json, System.Private.Xml,
> System.Core, Microsoft.VisualBasic, CoreLib 9, mscorlib 2.0 and 4.0, WinForms, PresentationFramework, XNA 3.1, Roslyn's
> CodeAnalysis, an ARM64 build and two C++/CLI assemblies.

Results (2026-11-26 and 2026-11-27):

| Stage | What matched the oracle |
|---|---|
| 0 | The metadata dump line for line: CoreLib 9, Framework 2.0, WinForms, XNA 3.1 |
| 1, 2 | `ilspycmd -il` byte for byte on the test and seven real assemblies, up to CoreLib's 1.39 million lines, ten times as fast |
| 3 | The type system as text on 15 real assemblies (CoreLib 9: 190,000 lines) |
| 4 | The ILAst byte for byte: all 112 Pretty cases (174,000 lines, 6,377 methods) and ten real assemblies. CoreLib 9 in 2.4 s against ILSpy's 4.5 s |
| 5 to 12 | The ILAst after all 39 IL transforms and the C# of all 112 Pretty cases, the C# of several real assemblies, and `ilspycmd`'s help, listings, IL, table dumps and errors |
| 14 | 117 of 121 inputs (112 Pretty, 6 real, 3 x64) identical to `ilspycmd`; the other 4 differ as they did before stage 14 |

One known difference: System.Private.Xml differs from ILSpy in one regex-generator method's compound assignment before any lowering.

## The ILAst in L2

After the whole transform pipeline a method's ILAst is lowered into L2 (`dotnet/cil`, the CIL lane) and ILSpy's builders read L2 to
write C#. ILSpy's stages 4 to 6 are the one CIL analysis. Nothing is kept on the side: stack types, signedness, lifting, call form,
conversion kinds, type-system entities and IL offsets are all in L2.

### Rules the lowering follows

A design review settled four points: growth in size is allowed and measured; `is_signed` applies to every signed binary operator; a
decimal is the class `System.Decimal` with the literal's exact text; an `Intrinsic` needs a binding review (a schema entry and a
reason it is not a general node).

1. One L2 node per ILAst instruction, same shape and child order: the builders decide on the ILAst's shape, so restructuring would
   change the C#. Simplifying for other back ends is a separate, optional pass.
2. A fact other languages share gets a typed slot in `ir.hpp`; CIL-only residue goes in a namespaced `Info` key (`cil.*`), never a new
   struct member. A CIL-only operation is an `Intrinsic` `cil.*` or `cs.dynamic.*`.
3. Entities are references, not names: a type-system object is an opaque `Entity` handle on the `Type` or `Sym` made from it, with
   name, owner and signature filled in too so a back end that ignores entities still works.
4. L2 holds declared state only. Parents, use counts, edge counts and entry points are computed on demand by `ir::TreeIndex`
   (`translate/ir_index.hpp`).
5. A back end that does not know a new slot must decline when it is set, never ignore it.

### Proof

**Stage 13,** the round trip ILAst to L2 to ILAst (`translate.cil.round_trip.*`): the lifted function must write the same ILAst text
with IL ranges and child indexes, and agree field by field where the text is silent. On 125 assemblies and 150,980 methods: 0
refused, 0 different; the lifted dump equals the oracle's on 124 (the exception is the System.Private.Xml method). 7.67 million L2
nodes for 5.58 million instructions, the largest method 524,300 nodes. A test with teeth (`notices_a_changed_fact`) shows that a
dropped origin, cleared flags, a turned sign, a changed stack or region kind, a call made virtual or a moved variable index is
noticed.

**Stage 14** (2026-11-27): the builders read 1,590,708 instructions from L2 and none through the ILAst. With `CB_DN_L2_CHECK=1` every
fact is also read from the ILAst and compared: 1,849,622 compared, 0 different. 52,856 bodies, 0 refused by the lowering, which takes
4.3% of the transforms' time. Kinds with no node or symbol in a kept body still read the ILAst, and an instruction the builders make
themselves is lowered when first translated.

### Open in 13 and 14

- `ClrEntity::key()` is a stable text, but no `ir::EntityScope` resolves it, so a lowered tree written as an L2 document cannot be
  read back with its entities.
- A back end other than C# needs a `desugar_cil` pass (structure `Region`s, turn address pairs into field and index accesses, turn
  lifting into null tests). It is not written.
- `AssignVariableNames`, `DelegateConstruction`'s display-class analysis and some shapes of `DeclareVariables` and the foreach
  transform still read the ILAst.

### The mapping, by section number

Code cites these numbers. Stack kinds are `Node.stack` (`stk`), prefix and state bits `Node.flags` (`fl`), CIL-only residue `Info`
(`info`). Every node also carries its IL range as one `OriginSpan`. In a statement slot an expression result is wrapped in
`ExprStmt`.

#### 1. The mapping

**1.1 Context.** An instruction is in statement context when its parent slot is a block's instruction list or a container's blocks, a
statement `if` branch, a try body, handler, finally or fault, a statement switch section, a lock, using or pinned body, or a function
body; otherwise expression context. So `IfInstruction` is `If` or `Cond`, `SwitchInstruction` is `Switch` or `SwitchExpr` (arms
wrapped in `Yield`), `Throw` is `Throw` or `ThrowExpr`; `BlockContainer` is `Region` in both.

**1.2 Structure and control flow.**

| ILAst | L2 |
|---|---|
| `ILFunction` top-level | `MethodDecl` (with `locals`, `captures`, `nested`, `scope`, mods `iterator`, `async`) |
| `ILFunction` delegate, expression tree | `Lambda` (expression tree: mod `expression_tree`) |
| `ILFunction` local function | `MethodDecl` with mod `local`, in the parent's `nested` |
| `BlockContainer` | `Region{kind, blocks}`; each block a `Labeled` named `IL_xxxx`, unique per method (`_2`, `_3`) |
| `Block` (control flow) | `Labeled` in a container, else `Block` |
| `Block` (initializers, call-inline-assign, named args, deconstruction, interpolated string) | `BlockExpr{role, stmts, result}` |
| `Branch` | `Goto{label}` |
| `Leave` to the function's body, or another container | `Return`, or `Break{label, value}` |
| `IfInstruction` | `If` or `Cond` |
| `NullCoalescingInstruction` | `Binary` with op `??` and `coalesce` |
| `SwitchInstruction`, `SwitchSection` | `Switch` or `SwitchExpr`, `Case{ranges, null_label}` |
| `TryCatch`, handler, `TryFinally`, `TryFault` | `Try`, `Catch{sym, types, filter, body}`, `Try{finally_body}`, `Try{fault_body}` |
| `LockInstruction`, `UsingInstruction`, `PinnedRegion` | `Sync`, `Try{resources}`, `Fixed` |
| `YieldReturn`, `Await`, `Nop` | `YieldReturn`, `Await{awaiter, result}`, `Empty{note, kind}` |
| `InvalidBranch`, `InvalidExpression`, `DebugBreak` | `Unsupported`, `Intrinsic debug.break` |

**1.3 Variables.** `LdLoc` is `Name{sym}`, `LdLoca` `Unary &` of it, `StLoc` `Assign`. An `ILVariable` is a `Sym` with a `role`
(`VarRole`, merging the 14 variable kinds; `cil.kind_exact` keeps the original).

**1.4 Arithmetic, comparison, conversion.** Binary numeric and comparisons are `Binary{op, is_signed, overflow, left_stk, right_stk,
lift}`; `Conv` is `Cast{conv, from_stk, from_signed, overflow, lift}`; compound assignments `Assign{op, eval, via, ...}`; `AddressOf`
`Unary &`; `SizeOf`, `DefaultValue` as `SizeOf`, `Default`; `Ckfinite` `Intrinsic cil.ckfinite`.

**1.5 Constants.** `LdcI4`, `LdcI8`, `LdcF4`, `LdcF8`, `LdStr`, `LdNull` are `Lit` (NaN and negative zero keep their bits in `text`;
strings are WTF-8 so lone surrogates survive). `LdcDecimal` is a `Lit` of class `System.Decimal` with the exact text.

**1.6 Calls, objects, members, arrays, memory.** `Call`, `CallVirt` are `Call{form}` with the method as an entity on `sym`; `NewObj`
is `New`; `CallIndirect` `Call{form=indirect, fn}`; `LdFtn` `AddressOf`; `LdVirtFtn`, `LdVirtDelegate` `MethodRef`; `LdFlda`,
`LdsFlda` `Unary &` of `Select`; `LdObj`, `StObj` `Unary *` and an assignment through it; `Box`, `Unbox`, `UnboxAny`, `CastClass`,
`IsInst` `Cast` with a `conv`; `NewArr`, `LdLen`, `LdElema` `NewArray`, `Length`, `Index`; `LocAlloc` `StackAlloc`; `Cpblk`,
`Initblk` `Intrinsic mem.copy`, `mem.fill`; `Throw`, `Rethrow` `Throw`, `ThrowExpr`; the rest (`ldtoken`, `arglist`, `mkrefany`,
`StringToInt`, ...) `Intrinsic cil.*`.

**1.7 Null propagation, patterns, deconstruction.** `NullableUnwrap`, `NullableRewrap` are `OptionalUnwrap`, `OptionalChain`;
`MatchInstruction` `PatternMatch`; `DeconstructInstruction` `Destructure`.

**1.8 C# `dynamic`.** Every `Dynamic*Instruction` is `Intrinsic cs.dynamic.<kind>`, binder flags and per-argument information in
`imms` and `argmeta`.

#### 2.6 New node kinds

Twelve, children in ILAst order: `Region`, `BlockExpr`, `Fixed`, `ThrowExpr`, `OptionalChain`, `OptionalUnwrap`, `PatternMatch`,
`Destructure`, `Default`, `SizeOf`, `StackAlloc`, `Intrinsic`. Optional slots, absent by default, were added to `Binary`, `Unary`,
`Cast`, `Assign`, `Call`, `Index`, `Break`, `Try`, `Catch`, `Switch`, `Case`, `Await`, `MethodRef`, `Empty`, `MethodDecl`, `Lambda`
and `Module`. See `ir.hpp` and `config/translate/l2.schema.json`.

#### 2.8 Derived state

`ir::TreeIndex` computes each node's parent and child index, each variable's loads, stores and address-takings in preorder (and
whether it has a single definition), and each label's block and incoming jumps; built on demand and kept current through its own
rewrites.

#### 4. The round-trip proof

`lower` and `lift` are checked on every method after the transform pipeline by: the same ILAst text (IL ranges and child indexes
shown); deep equality of every state field the text hides; ILAst invariants on the lifted function; the document round trip (JSON
back to the same JSON, schema-valid); a mutation check that every non-derived slot is needed; memory and speed.

## Java to C# through the one C# back end

Stage 15: Java reaches C# through L2, and ILSpy's C# writer writes it.

```mermaid
flowchart TD
    FF["Fernflower<br/>java/decompiler/lower_l2"] --> L2["L2 units"]
    JV["javac front end"] --> L2
    CS["C# front end"] --> L2
    L2 --> RULES["rule set java<br/>Java as .NET"]
    L2 --> PLAIN["plain lowering, L2SyntaxBuilder"]
    RULES --> PLAIN
    PLAIN --> TREE["ILSpy's C# syntax tree"]
    CIL["CIL units<br/>ILSpy's builders"] --> TREE
    TREE --> FILES["tree transforms, output visitor:<br/>.cs files and a ledger"]
```

### How it works

- **From Fernflower** (`java/decompiler/lower_l2`), Java reaches L2 without printing Java text first: it walks what `ClassWriter`
  walks and makes what javac's tree of that text would lower to. It reads `jmods/java.base.jmod` (`lower_l2::Options::jdk`) to name a
  library member by the class that declares it and to know it takes varargs.
- **What cannot be written is declined:** the rule set throws `Decline` and the method becomes
  `throw new System.NotSupportedException("CB-GAP: ...")` with a ledger line.
- **The rule set java** (`translate/rules/java_csharp`, run by `L2CSharpProgram` when its options carry the registry) restates a copy
  of the units as .NET. Library calls go through the API-mapping registry (`config/java/api_maps/java.csharp.json`).
- **The plain lowering** (`dotnet/decompiler/csharp/l2_syntax_builder`) turns each L2 node into syntax nodes; ILSpy's
  `CSharpOutputVisitor` and `InsertParenthesesVisitor` write the text.

ILSpy's own builders cannot do this for Java: every fact they read is an IL fact (an `IType`, an `ILInstruction`, an ILAst pattern)
a Java unit lacks. Folding them into the plain lowering as they come to read only L2 has not been done.

### What each Java construct is in L2

| Java | L2 | Written by |
|---|---|---|
| Package, imports | `Unit{package, imports}` | Plain: namespace and usings |
| Class, interface, enum, record | `ClassDecl{kind}` | Rules: a record is a sealed class with javac's members; an enum of objects a class |
| Nested, inner, local, anonymous class | `ClassDecl{outer}`, `LocalClass`, `New{body}` | Rules: hoisted to members, captures as `cap_x`, the outer instance as `outer_` |
| Field initialiser, `static {}` | `FieldDecl{init}`, `MethodDecl{static_init}` | Rules: Java's order; statics in one static constructor |
| Method, `this(...)`, `super(...)` | `MethodDecl`, `CtorCall` | Rules: `virtual`, `override`, `sealed`; `ToString`, `Equals`, `GetHashCode`; `main` to `Main` |
| Generics, wildcards | `ClassType{args}`, `TypeParam`, `WildcardType` | Rules: wildcards erased to their bound |
| Primitive and boxed types | `PrimType`, `ClassType` | Rules: `int`, or `int?` where a null can reach it (read through `JLib.Unbox`) |
| String `+` | `Concat` | Rules: `JavaRt.Str` for parts Java turns into text differently |
| Arithmetic, `>>>` | `Binary{op, overflow}` | Rules: unsigned shift; constant overflow to `unchecked` |
| `instanceof`, switch | `InstanceOf{binding}`, `Switch`, `SwitchExpr` | Rules: fall-through to `goto case`; an enum of objects switches on its ordinal |
| Labelled `break`, `continue` | `Labeled`, `Break{label}` | Rules: `goto` |
| Try, multi-catch, resources | `Try`, `Catch{types}` | Rules: `catch (Exception e) when (...)`; suppressed exceptions kept; `finally` that jumps |
| `synchronized` | `Sync` | Plain: `lock` |
| Lambda, method reference | `Lambda`, `MethodRef` | Rules: `Func`, `Action`, or a `JFn` class |
| Streams, `Optional`, comparators, iterables | calls | Rules: the runtime's `JStream` and generated classes |
| `assert` | `Assert` | Rules: `Debug.Assert` (dropped, as when javac's code runs without `-ea`) |
| Arrays, `.length` | `NewArray`, `Length`, `Index` | Rules: a negative size throws Java's exception where the program catches it |
| `X.class`, reflection | `ClassLit` | Rules: `typeof(X)` and reflection shims |

### Steps and proof

| Step | What | State |
|---|---|---|
| 2 | The plain lowering | Done: it writes the ten C# corpus programs, each building with Roslyn and printing what the original prints |
| 3 | The rule set java | Done: calc, fixtures, modern and features build and print what the old translation printed; the first three also what the JVM prints |
| 4 | Fernflower lowered into L2 | Partly done |
| 5 | Switch to this path, delete the old writer | Done: `translate_file`'s Java to C# and C# to C#, `pairs::java_to_csharp`, `pairs::csharp_to_csharp` and the back end use it |

Tests: `dotnet.l2_csharp.*`, `java.decompiler.lower_l2.*`, `translate.csharp.pairs.decompiled_*`. The harness keeps each file's length
and CRC-32 and the ledger of the translator's test programs; `CB_L2CS_HARNESS_RECORD=1` records it.

**Step 4's proof** compares each Fernflower class lowered into L2 with javac lowering Fernflower's own text (positions and what only
the JDK knows aside). Calc, fixtures and 11 of the 20 kits are the same document; `modern` cannot be (its lambdas go where the
bytecode's interfaces are raw, so javac types them as `Object`). Through the whole path (`pairs::jvm_to_csharp`, class files to run
beside the JVM) calc, fixtures and 8 kits agree (2026-11-28).

## Limits and open work

Measured 2026-11-26 to 2026-11-29 and not re-run.

- **Stage 15, step 4:** raw generic types from bytecode where C# needs the arguments (`modern`'s raw `Iterator`, `JumpKit`'s raw
  `Op<T>`, `LocalKit`'s `List.of` with no inferred type).
- **Methods Fernflower cannot decompile:** in `CollectionKit`, `LibraryKit`, `TryKit`.
- **No user-facing command** calls Fernflower's lowering: `translate_file`'s Java to C# route reads Java source through javac. Only
  `pairs::jvm_to_csharp` and the tests call it.
- Not done: the original tool's jar through the lowering, and the Java back end reading these units.
- **Harness failures that are the input's own:** `cs_back` declares a property `Item` beside an indexer, `cs_corpus` and `cs_own` hold
  several `Main`s, `cs_gen`'s `Exercise` holds a pointer (declined), and Minecraft's `NoiseMain` needs classes its units lack.
- **External programs,** both optional: the `ilspycmd` setting and `de4dot`.
