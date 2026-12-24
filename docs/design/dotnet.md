[Documentation](../README.md) / Design

# The .NET decompiler and Java to C#

CodeBreaker turns a .NET program back into C# with its own C++ port of ILSpy's decompiler engine, and writes C# for Java (and other
languages) with the same back end. (Java is decompiled by CodeBreaker's C++ port of Fernflower.) This page covers the port, how the port reaches [L2](l2.md) (the shared program tree), and Java to
C# through the one C# back end.

## At a glance

| Question | Answer |
|---|---|
| What decompiles a .NET program? | A C++20 port of ILSpy 11.0's engine, inside the program; no .NET and no `ilspycmd` needed |
| How is it proved? | The C# it writes is the C# `ilspycmd` 11.0 writes, byte for byte, on 117 of the 121 inputs of the stage 14 check (2026-11-27); the other four are known differences |
| How does it reach L2? | Stages 13 and 14: the ILAst is lowered into L2, and ILSpy's builders read L2 |
| How does Java become C#? | Stage 15: Java lowered into L2, a rule set restates it as .NET, ILSpy's writer writes it |
| Biggest open item | Stage 15, step 4 is not finished (raw generic types, some methods Fernflower cannot decompile) |

**Jump to:** [The port](#the-net-decompiler) · [Stages](#stages-of-the-port) · [Proof](#how-each-stage-is-proved) ·
[ILAst in L2](#the-ilast-in-l2) · [Java to C#](#java-to-c-through-the-one-c-back-end) · [Status](#status)

## The .NET decompiler

Any PE file with a CLR header (32- or 64-bit, an `.exe` or a `.dll`) is decompiled in the program, with no .NET and no `ilspycmd`
installed. Convert's `dotnet` route and the XNA lane call it in-process (`Subsystems/Xna/src/run.cpp`).

- If the `ilspycmd` setting names a program, that program runs instead, which is how its output is compared.
- An obfuscated assembly is cleaned by `de4dot` first, which is still a separate program.

### Provenance and licence

- **Upstream:** [ILSpy](https://github.com/icsharpcode/ILSpy), tag v11.0 (commit `cdeae656f`), its engine `ICSharpCode.Decompiler`. The
  licence is MIT, copyright the ILSpy team. `Subsystems/DotNet/src/decompiler/NOTICE` keeps both, and every header names the upstream classes it
  ports.
- **The oracle:** the installed `ilspycmd` 11.0.0.9375 is the oracle for every stage: the same version as the port.
- **Size:** ILSpy's engine at v11.0 is about 86,000 lines of C# code (not counting blank lines, comments and lone braces).
  `Subsystems/DotNet` is about 180,000 lines of C++ today, tests and goldens included.
- **Language:** the decompiler is typed C++20, ported the way Fernflower was ported to `Subsystems/Java/src/decompiler`.

ILSpy does not read metadata itself. It uses .NET's `System.Reflection.Metadata`, which is part of .NET, not of ILSpy. So
`Subsystems/DotNet/src/metadata` is CodeBreaker's own reader, written from the ECMA-335 standard on top of `formats/pe`. It uses the same names
as `System.Reflection.Metadata` where the port calls it, so the ported code reads like the original.

### Rules for the port

- **Typed, idiomatic C++20.** Classes for ILSpy's classes, virtual visitors or one dispatch over the opcode where C# uses generic
  visitors, UTF-8 `std::string` for text, names in CodeBreaker's style.
- **Arenas for trees.** The ILAst lives in an `ILArena` per method, as C# relies on the garbage collector.
- **Iteration order is upstream's** wherever output depends on it (a C# `Dictionary` keeps insertion order in practice, so the port
  uses ordered containers), so the text matches byte for byte.
- **Instructions by hand.** `Instructions.cs` is generated upstream from `Instructions.tt`. The port writes the instruction classes
  by hand, as readable C++, not a generator.
- **.NET's own text and number rules** that output depends on (Unicode categories, the "R" number format, decimal arithmetic, ICU
  culture order) are copied exactly. The oracle `NetText` copies them from .NET and they are checked on 16,000 values.
- **What is not upstream says so** in its header ("Not upstream code"). Examples: the CIL lane, the `L2Body` the builders read, the
  plain lowering, and one flag on `EntityDeclaration` that asks the output visitor for an expression body.

### Left out of the plan

Nothing CodeBreaker does needs these: PDB writing (`DebugInfo/`), `Instrumentation/`, `DebugSteps/` and WebCil. Only the interface
headers of debug information and instrumentation exist in `Subsystems/DotNet/src/decompiler`.

The solution writer and the single-file bundle reader were also left out of the plan but are there: `ilspycmd/solution_writer`,
`single_file_bundle`.

## Stages of the port

Each stage ended with something that ran and its area tests (the `dotnet.` tests of `cb_tests`). Upstream sizes are C# code lines.

| # | Stage | Upstream | C# lines | State |
|---|---|---|---:|---|
| 0 | ECMA-335 metadata reader | None; CodeBreaker's own | — | Done 2026-11-26 |
| 1 | ILSpy's metadata layer | `Metadata/` | 3,800 | Done 2026-11-26 |
| 2 | IL disassembler | `Disassembler/`, `Output/` | 3,200 | Done 2026-11-26 |
| 3 | Type system | `TypeSystem/`, `Semantics/`, `Util/` | 13,450 | Done 2026-11-26 |
| 4 | IL AST | `IL/` root, `IL/Instructions/` | 12,400 | Done 2026-11-26 |
| 5 | Control flow | `IL/ControlFlow/`, `FlowAnalysis/` | 6,300 | Done 2026-11-27 |
| 6a, 6b | IL transforms: core, then C# features | `IL/Transforms/` | 13,200 | Done 2026-11-27 |
| 7 | C# syntax tree and writer | `CSharp/Syntax/`, `OutputVisitor/` | 10,500 | Done 2026-11-27 |
| 8 | C# resolver | `CSharp/Resolver/` | 5,350 | Done 2026-11-27 |
| 9 | C# from ILAst | `CSharp/` root (the builders) | 9,200 | Done 2026-11-27 |
| 10 | C# transforms | `CSharp/Transforms/` | 3,900 | Done 2026-11-27 |
| 11 | Project output, resources, documentation | `ProjectDecompiler/`, `Humanizer/`, `Documentation/` | 2,550 | Done 2026-11-27 |
| 12 | `ilspycmd`'s command line, and the switch | `ilspycmd/`; `app/convert_backends`, `xna/run` | — | Done 2026-11-27 |
| 13 | L2 carries the ILAst losslessly | Ours | — | Done 2026-11-27, except the document round trip with entities |
| 14 | The builders read L2 | Ours | — | Done 2026-11-27 |
| 15 | Java to C# through the same back end | Ours | — | Partly done 2026-11-28 and 2026-11-29 |

Stages 0 to 4 are in `dotnet/metadata` and `dotnet/decompiler/{metadata,disassembler,il,typesystem,util,output}`.

## How each stage is proved

The finish line, for every test assembly: the C# the port writes is the C# `ilspycmd` 11.0 writes, byte for byte.

- **The oracle.** Small C# programs in `Subsystems/DotNet/tests/testdata/oracle/` (like Java's `GraphDump.java`) dump what each stage makes. They
  are built against ICSharpCode.Decompiler 11.0 from NuGet.
- **The oracle programs:** `MetadataDump` (tables), `TypeSystemDump` (the type system), `DecompilerDump` (the ILAst, after a named
  transform), `NetText` (.NET's text rules).
- **Making the inputs:** `Subsystems\DotNet\tests\testdata\build.cmd` makes the inputs and goldens and needs the .NET 9 SDK and `ilspycmd` 11.0.
  The tests themselves need neither.
- **The goldens in the repository** are for the test assembly `Sample` (32-bit and 64-bit): its metadata, IL, type system and ILAst,
  and the text `ilspycmd` writes for 87 command cases (`golden/ilspycmd`: its help, listings, table dumps and errors).

> [!IMPORTANT]
> The wide inputs are not in the repository, so the results below cannot be repeated from the repository alone.

- **The wide inputs:** ILSpy's own Pretty test cases (115 files, MIT, compiled once with Roslyn; 112 build with Roslyn 4) and real
  assemblies, run from a work folder outside the checkout.
- **The real assemblies:** System.Linq, System.Text.Json, System.Private.Xml, System.Core, Microsoft.VisualBasic, CoreLib 9, mscorlib
  2.0 and 4.0, WinForms, WPF's PresentationFramework, XNA 3.1, Roslyn's CodeAnalysis, an ARM64 build and two C++/CLI mixed-mode
  assemblies.

### Results

All 2026-11-26 and 2026-11-27.

| Stage | What matched the oracle |
|---|---|
| 0 | The metadata dump, line for line: CoreLib 9, Framework 2.0, WinForms, XNA 3.1 |
| 1, 2 | `ilspycmd -il`, byte for byte, on the test assemblies and seven real ones, up to CoreLib's 1.39 million lines, ten times as fast |
| 3 | ILSpy's own type system as text, line for line, on 15 real assemblies (CoreLib 9: 190,000 lines) |
| 4 | The ILReader's ILAst byte for byte: all 112 Pretty cases (174,000 lines, 6,377 methods) and ten real assemblies |
| 5 to 12 | The ILAst after all 39 IL transforms and the C# of all 112 Pretty cases (see below) |
| 14 | 117 of 121 inputs (112 Pretty, 6 real, 3 x64) identical to `ilspycmd`; the other 4 are known differences, the same as before stage 14 |

- **Stage 4 speed:** CoreLib 9 in 2.4 s against ILSpy's 4.5 s.
- **Stages 5 to 12 also matched:** the C# of System.Linq, System.Text.Json, System.Private.Xml, System.Core, Microsoft.VisualBasic, an
  ARM64 build and two C++/CLI assemblies; and `ilspycmd`'s help, listings, IL, table dumps and errors.

One known difference in the checks: System.Private.Xml differs from ILSpy in one regex-generator method's compound assignment before
any lowering (the port's own dump, without L2, is the same text).

## The ILAst in L2

Stages 13 and 14 put the .NET decompiler on L2. ILSpy's stages 4 to 6 are the one CIL analysis. After the whole transform pipeline a
method's ILAst is lowered into L2 (`dotnet/cil`, the "CIL lane"), and ILSpy's builders (stage 9) read L2 to write C#.

Decided 2026-11-26: nothing is kept on the side. What the builders read is in L2: stack types, signedness, lifting, the call form,
conversion kinds, the type system's entities, IL offsets. L2 grew slots for what it did not have. The same back end writes C# for
every other front end, taking the plain form where an IL fact is absent.

### Rules the lowering follows

The design note was reviewed 2026-11-26 and its four open questions answered:

- The growth in size is allowed and measured.
- `is_signed` applies to every signed binary operator.
- A decimal is the class `System.Decimal` with the literal's exact text.
- An `Intrinsic` needs a binding review (a name needs a schema entry and a reason it is not a general node).

The rules:

1. One L2 node per ILAst instruction, in the same shape and child order. The builders decide on the ILAst's shape, so any
   restructuring would change the C#. Making the tree simpler for other back ends is a separate, optional pass.
2. A fact other languages share gets a typed slot in `ir.hpp`. A CIL-only residue goes in a namespaced `Info` key (`cil.*`), never
   a new struct member. A CIL-only operation is an `Intrinsic` named `cil.*` (or `cs.dynamic.*`).
3. Entities are references, not names. A type-system object (`IType`, `IMethod`, `IField`, ...) is an opaque `Entity` handle on the
   `Type` or `Sym` made from it, and the name, owner and signature other lanes read are filled in too, so a back end that ignores
   entities still works. One `TypeP` per `IType`, one `SymP` per member and variable.
4. L2 holds the declared state only. What the ILAst derives (parents, use counts, incoming edge counts, entry points) is not
   stored; `ir::TreeIndex` (`translate/ir_index.hpp`) computes it on demand.
5. A back end that does not know a new slot must decline when it is set, never ignore it.

### Proof of stage 13

The round trip ILAst to L2 to ILAst (test `translate.cil.round_trip.*`, 2026-11-27). Every method is read, the whole transform
pipeline runs, the function is lowered and lifted back.

The lifted function must write the same ILAst text with IL ranges and child indexes shown, and agree field by field where the text
is silent (variable kinds, indexes, stack kinds, flags, use counts, edge counts, prefixes, constants' bits, switch labels).

- **Result:** on 125 assemblies, 150,980 methods, 0 refused, 0 different. The lifted dump equals the oracle's on 124 (the exception is
  the System.Private.Xml method above).
- **Memory:** 7.67 million L2 nodes for 5.58 million instructions, the largest method 524,300 nodes.
- **A test with teeth** (`notices_a_changed_fact`) shows that a dropped origin, cleared flags, a turned sign, a changed stack kind, a
  call made virtual, a moved variable index and a changed region kind are each noticed.

### Proof of stage 14

2026-11-27: the builders read 1,590,708 instructions from L2 and none through the ILAst.

- **Compared with the ILAst:** with `CB_DN_L2_CHECK=1` every fact and match is also read from the ILAst and compared: 1,849,622
  compared, 0 different.
- **Same output:** the C# of the 121 inputs is byte for byte what it was before stage 14.
- **Cost:** 52,856 bodies, 0 refused by the lowering, which takes 4.3% of the transforms' time.
- **Still on the ILAst:** kinds with no node or symbol in a kept body still read the ILAst, and an instruction the builders make
  themselves is lowered when first translated.

### Open in 13 and 14

- `ClrEntity::key()` is a stable text of an entity, but no `ir::EntityScope` resolves it, so a lowered tree written as an L2 document
  cannot be read back with its entities.
- A back end other than C# needs a `desugar_cil` pass to read a CIL tree (structure `Region`s, turn address pairs into field and index
  accesses, turn lifting into null tests). It is not written.
- The IL transform APIs the C# side calls with an instruction (`AssignVariableNames`, `DelegateConstruction`'s display-class
  analysis) and some shapes of `DeclareVariables` and the foreach transform still read the ILAst.

<details>
<summary>The ILAst to L2 mapping, by section number (code cites these)</summary>

Stack kinds are `Node.stack` (`stk`), prefix and state bits are `Node.flags` (`fl`), CIL-only residue is `Info` (`info`). Every
node also carries its IL range as one `OriginSpan`. In a statement slot, an expression-kind result is wrapped in `ExprStmt`.

### 1. The mapping

**1.1 Context rule.** An instruction is in statement context when its parent slot is one of these:

- a block's instruction list, or a container's blocks;
- a statement `if` branch;
- a try body, handler, finally or fault;
- a statement switch section;
- a lock, using or pinned body, or a function body.

Everything else is expression context. So `IfInstruction` is `If` or `Cond`; `SwitchInstruction` is `Switch` or `SwitchExpr` (arms
wrapped in `Yield`); `Throw` is `Throw` or `ThrowExpr`; `BlockContainer` is `Region` in both.

**1.2 Structure and control flow.**

| ILAst | L2 |
|---|---|
| `ILFunction` top-level | `MethodDecl` (with `locals`, `captures`, `nested`, `scope`, mods `iterator` and `async`) |
| `ILFunction` delegate, expression tree | `Lambda` (expression tree: mod `expression_tree`) |
| `ILFunction` local function | `MethodDecl` with mod `local`, in the parent's `nested` |
| `BlockContainer` | `Region{kind, blocks}`; each block a `Labeled` named `IL_xxxx`, made unique per method (`_2`, `_3`) |
| `Block` (control flow) | `Labeled` in a container, else `Block` |
| `Block` (initializers, call-inline-assign, named args, deconstruction, interpolated string) | `BlockExpr{role, stmts, result}` |
| `Branch` | `Goto{label}` |
| `Leave` to the function's body, or to another container | `Return`, or `Break{label, value}` |
| `IfInstruction` | `If` or `Cond` |
| `NullCoalescingInstruction` | `Binary` with op `??` and `coalesce` |
| `SwitchInstruction`, `SwitchSection` | `Switch` or `SwitchExpr`, `Case{ranges, null_label}` |
| `TryCatch`, handler, `TryFinally`, `TryFault` | `Try`, `Catch{sym, types, filter, body}`, `Try{finally_body}`, `Try{fault_body}` |
| `LockInstruction`, `UsingInstruction`, `PinnedRegion` | `Sync`, `Try{resources}`, `Fixed` |
| `YieldReturn`, `Await`, `Nop` | `YieldReturn`, `Await{awaiter, result}`, `Empty{note, kind}` |
| `InvalidBranch`, `InvalidExpression`, `DebugBreak` | `Unsupported`, `Intrinsic debug.break` |

**1.3 Variables.** `LdLoc` is `Name{sym}`, `LdLoca` is `Unary &` of it, `StLoc` is `Assign`. An `ILVariable` is a `Sym` with a `role`
(`VarRole`, which merges the 14 variable kinds by their general meaning; `cil.kind_exact` keeps the original).

**1.4 Arithmetic, comparison, conversion.**

- Binary numeric instructions and comparisons are `Binary{op, is_signed, overflow, left_stk, right_stk, lift}`.
- `Conv` is `Cast{conv, from_stk, from_signed, overflow, lift}`.
- Compound assignments are `Assign{op, eval, via, ...}`.
- `AddressOf` is `Unary &`, `SizeOf` is `SizeOf`, `DefaultValue` is `Default`, `Ckfinite` is an `Intrinsic cil.ckfinite`.

**1.5 Constants.** `LdcI4`, `LdcI8`, `LdcF4`, `LdcF8`, `LdStr` and `LdNull` are `Lit` (a NaN or negative zero keeps its bits in
`text`; strings are WTF-8 so lone surrogates survive). `LdcDecimal` is a `Lit` of class `System.Decimal` with the exact text.

**1.6 Calls, objects, members, arrays, memory.**

- `Call` and `CallVirt` are `Call{form}` with the method as an entity on `sym`; `NewObj` is `New`.
- `CallIndirect` is `Call{form=indirect, fn}`; `LdFtn` is `AddressOf`; `LdVirtFtn` and `LdVirtDelegate` are `MethodRef`.
- `LdFlda`, `LdsFlda` are `Unary &` of `Select`; `LdObj`, `StObj` are `Unary *` and an assignment through it.
- `Box`, `Unbox`, `UnboxAny`, `CastClass`, `IsInst` are `Cast` with a `conv`.
- `NewArr`, `LdLen`, `LdElema` are `NewArray`, `Length` and `Index`; `LocAlloc` is `StackAlloc`.
- `Cpblk`, `Initblk` are `Intrinsic mem.copy`, `mem.fill`; `Throw`, `Rethrow` are `Throw` and `ThrowExpr`.
- The rest (`ldtoken`, `arglist`, `mkrefany`, `StringToInt`, ...) are `Intrinsic cil.*`.

**1.7 Null propagation, patterns, deconstruction.** `NullableUnwrap` and `NullableRewrap` are `OptionalUnwrap` and `OptionalChain`;
`MatchInstruction` is `PatternMatch`; `DeconstructInstruction` is `Destructure`.

**1.8 C# `dynamic`.** Every `Dynamic*Instruction` is an `Intrinsic cs.dynamic.<kind>`, with binder flags and per-argument
information in `imms` and `argmeta`.

### 2.6 New node kinds

Twelve, each with its children in ILAst child order: `Region`, `BlockExpr`, `Fixed`, `ThrowExpr`, `OptionalChain`,
`OptionalUnwrap`, `PatternMatch`, `Destructure`, `Default`, `SizeOf`, `StackAlloc`, `Intrinsic`.

Optional slots were added to `Binary`, `Unary`, `Cast`, `Assign`, `Call`, `Index`, `Break`, `Try`, `Catch`, `Switch`, `Case`,
`Await`, `MethodRef`, `Empty`, `MethodDecl`, `Lambda` and `Module`. All are absent by default, so older producers and consumers are
unchanged. The sources are `ir.hpp` and `config/translate/l2.schema.json`.

### 2.8 Derived state

`ir::TreeIndex` computes each node's parent and child index, each variable's loads, stores and address-takings in preorder and
whether it has a single definition, and each label's block and incoming jumps. It is built on demand and kept current through its
own rewrites (`replace`, insert).

### 4. The round-trip proof

`lower` and `lift` (L2 back to ILAst) are checked on every method, after the whole transform pipeline, by:

- the same ILAst text (with IL ranges and child indexes shown);
- deep equality of every state field the text hides;
- ILAst invariants on the lifted function;
- the document round trip (JSON back to the same JSON, schema-valid);
- a mutation check that every non-derived slot is needed;
- memory and speed.

Stage 14's proof is the same one level up: the C# the builders write from L2 equals what they write from the ILAst and what `ilspycmd`
writes. Any ILAst kind not yet read from L2 falls back to the ILAst.

</details>

## Java to C# through the one C# back end

Stage 15: Java reaches C# through L2, and ILSpy's C# writer writes it.

The flow, from the three front ends and the CIL lane to the files:

```mermaid
flowchart TD
    FF["Fernflower<br/>java/decompiler/lower_l2"] --> L2
    JV["javac front end<br/>java/frontend"] --> L2
    CS["C# front end<br/>(Roslyn's tree)"] --> L2
    L2["L2 units"] --> RULES["rule set java<br/>L2 to L2, Java as .NET"]
    L2 --> PLAIN
    RULES --> PLAIN["plain lowering, L2SyntaxBuilder<br/>L2 to ILSpy's C# syntax tree"]
    CIL["CIL units, stage 14<br/>ILSpy's builders"] --> TREE
    PLAIN --> TREE["ILSpy's C# syntax tree"]
    TREE --> OUT["C# transforms that read the tree only,<br/>output visitor, parentheses"]
    OUT --> FILES[".cs files and a ledger"]
```

### How it works

- **Java reaches L2** from Fernflower's own result, not by printing Java text first (`java/decompiler/lower_l2`). It walks what
  Fernflower's `ClassWriter` walks and makes what javac's tree of the written text would lower to, so the two routes into L2 give the
  same shape.
- **The JDK's class headers:** it reads `jmods/java.base.jmod` (option `lower_l2::Options::jdk`) to name a library member by the
  class that declares it, as javac does, and to know it takes varargs.
- **What cannot be written is declined, never guessed:** the rule set throws `Decline` with a reason, and the method becomes
  `throw new System.NotSupportedException("CB-GAP: ...")` with a ledger line.

**The rule set java** (`translate/rules/java_csharp`) is an L2 to L2 pass over a copy of the units. It restates Java as .NET:

- **Types and names:** `String` to `System.String`, dispatch modifiers, `main` to `Main`, construction order.
- **Library calls** go through the API-mapping registry (`config/java/api_maps/java.csharp.json`, 140 C# templates read into L2 once),
  so the back end gets a call and never text.
- **Strings and references:** string conversion and reference comparison.
- **Jumps:** labelled break and continue as `goto`, try-with-resources with suppressed exceptions, `finally` that jumps.
- **Library types:** streams and `Optional` (the runtime's `JStream`), boxes that may hold null (`int?`, read through `JLib.Unbox`).
- **Classes:** local and anonymous classes hoisted to members with their captured locals (`cap_x`), inner classes that reach their
  outer instance (`outer_`), lambdas of the program's own interfaces (`JFn`), enums of objects (`JEnum`), comparator and iterable
  classes.

`L2CSharpProgram` runs it when its options carry the registry.

**The plain lowering** (`dotnet/decompiler/csharp/l2_syntax_builder`) turns each L2 node into the syntax node C# writes it with.
ILSpy's `CSharpOutputVisitor` and `InsertParenthesesVisitor` write the text; no text is built by hand.

ILSpy's builders cannot do this job for Java yet. Each fact they read is an IL fact (an `IType`, an `ILInstruction`, a pattern of the
ILAst) and a Java unit has none. The plan is that once a builder's cases read only L2 they fold into the plain lowering, leaving one
lowering that takes an IL fact where L2 has one. That has not been done.

<details>
<summary>What each Java construct is in L2, and who writes it (18 rows)</summary>

| Java | L2 | Written by |
|---|---|---|
| Package, imports | `Unit{package, imports}` | Plain: namespace and usings |
| Class, interface, enum, record | `ClassDecl{kind}` | Rules: a record becomes a sealed class with javac's members; an enum of objects a class |
| Nested, inner, local, anonymous class | `ClassDecl{outer}`, `LocalClass`, `New{body}` | Rules: hoisted to members of the outer class |
| Field initialiser, `static {}` | `FieldDecl{init}`, `MethodDecl{static_init}` | Rules: Java's order; statics in one static constructor |
| Method, `this(...)`, `super(...)` | `MethodDecl`, `CtorCall` | Rules: `virtual`, `override`, `sealed`; Object's methods to `ToString`, `Equals`, `GetHashCode` |
| Generics, wildcards | `ClassType{args}`, `TypeParam`, `WildcardType` | Rules: wildcards erased to their bound |
| Primitive and boxed types | `PrimType`, `ClassType java.lang.Integer` | Rules: `int`, or `int?` where a null can reach it |
| String `+` | `Concat` | Rules: `JavaRt.Str` for parts Java turns into text differently |
| Arithmetic, `>>>` | `Binary{op, overflow}` | Rules: `>>>` to an unsigned shift; constant overflow to `unchecked` |
| `instanceof`, switch, switch expression | `InstanceOf{binding}`, `Switch`, `SwitchExpr` | Rules: fall-through to `goto case`; an enum of objects switches on its ordinal |
| Labelled `break` and `continue` | `Labeled`, `Break{label}` | Rules: `goto` a label |
| Try, catch, finally, multi-catch, resources | `Try`, `Catch{types}` | Rules: a multi-catch to `catch (Exception e) when (...)` |
| `synchronized` | `Sync` | Plain: `lock` |
| Lambda, method reference | `Lambda`, `MethodRef` | Rules: `Func`, `Action`, or a `JFn` class |
| `assert` | `Assert` | Rules: `Debug.Assert` (dropped, as javac's run without `-ea`) |
| Arrays, `.length` | `NewArray`, `Length`, `Index` | Rules: a negative size throws Java's exception where the program catches it |
| `X.class`, reflection | `ClassLit` | Rules: `typeof(X)` and the reflection shims |

</details>

### Steps and proof

| Step | What | State |
|---|---|---|
| 2 | The plain lowering | Done 2026-11-27; see the first note below |
| 3 | The rule set java | Done 2026-11-28; see the second note below |
| 4 | Fernflower lowered into L2 | Partly done, below |
| 5 | The switch, and the old writer deleted | Done 2026-11-28; see the third note below |

- **Step 2:** it writes the ten C# corpus programs; each builds with Roslyn and prints what its original prints. The diff against the
  old writer's goldens was reviewed and is layout only.
- **Step 3:** calc, fixtures, modern and features build with Roslyn and print what the old translation printed. Calc, fixtures and
  modern also print what the JVM prints.
- **Step 5:** `translate_file`'s Java to C# and C# to C# routes, `pairs::java_to_csharp`, `pairs::csharp_to_csharp` and the registered
  back end use the new path. `translate/backends/csharp*` and its goldens are gone.

The tests: `dotnet.l2_csharp.corpus.*`, `.java.*`, `.unit.*` and `.harness.recorded_programs_agree`, `java.decompiler.lower_l2.*`, and
`translate.csharp.pairs.decompiled_*`. The first four are the old writer's tests, moved and reviewed. The harness keeps each file's
length and CRC-32 and the ledger of the translator's test programs, and `CB_L2CS_HARNESS_RECORD=1` records it.

Step 5's review found five bugs, fixed:

- A switch-expression arm of several constants written with `||` (now the `or` pattern, a non-upstream `PatternOr`).
- An enum-typed number written bare.
- A double a float cannot hold written as an infinity.
- `Number.intValue()` and its siblings written as the object.
- `o instanceof Box` of a raw generic class testing one instantiation.

**Step 4's proof** compares each Fernflower class lowered into L2 with javac's front end lowering Fernflower's own text, as
documents (positions and what only the JDK knows aside). Calc, fixtures and 11 of the 20 kits are the same document. `modern` cannot
be (its lambdas are passed where the bytecode's interfaces are raw, so javac types them as `Object`).

Through the whole path (`pairs::jvm_to_csharp`: class files, Fernflower, L2, rule set, C# back end, run beside the JVM), calc,
fixtures and 8 kits agree with the JVM (2026-11-28).

## Status

Measured 2026-11-26 to 2026-11-29 and not re-run since. The .NET decompiler is done through stage 14 and is what Convert and the XNA lane use. The wide-corpus proofs
above are dated results from outside the repository.

**Limits and open work.**

- **Stage 15, step 4 is not finished.** Open: raw generic types from the bytecode where C# needs the arguments (`modern`'s raw
  `Iterator`, `JumpKit`'s raw `Op<T>`, `LocalKit`'s `List.of` with no inferred type).
- **Methods Fernflower cannot decompile:** `CollectionKit`, `LibraryKit`, `TryKit`.
- **Also open:** the original tool's jar through the lowering, and the Java back end reading these units (item 4 in [engines](engines.md)).
- **What does not build in the harness is the input's own:** `cs_back` declares a property `Item` beside an indexer, `cs_corpus` and
  `cs_own` hold several `Main`s, `cs_gen`'s `Exercise` holds a pointer (declined), and Minecraft's `NoiseMain` needs classes its
  units lack.
- **No user-facing command** calls Fernflower's lowering: `translate_file`'s Java to C# route reads Java source through the javac
  front end. Only `pairs::jvm_to_csharp`, the judge and the tests call it.
- **Still external programs,** both optional: the `ilspycmd` setting and `de4dot`.

The full record, as of 3.0.0: [DOTNET_DECOMPILER_PLAN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/DOTNET_DECOMPILER_PLAN.md)
and [JAVA_TO_CSHARP_L2.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/JAVA_TO_CSHARP_L2.md).
