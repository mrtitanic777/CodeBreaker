# The compiler middle on L2 (ENGINE_UNIFICATION.md item 6)

One optimizer and one code generator under every language, from L2 down. L2 is `translate::ir` (src/translate/ir.hpp), the
typed tree the decompiler, the translators' front ends and the .NET and Java lanes emit. The first back end is x86cc
(src/build/x86cc): OpenWatcom's C compilers wcc386 (32-bit) and wcc (16-bit), compiled from their own source into CodeBreaker
and run in-process. x64 stays with MSVC and ml64 (the 2026-11-26 exception: OpenWatcom has no Win64 code generator), reached
as it is today, through C text.

## What x86cc is made of

A compile is four parts, each with its own run state (run/cbrun.hpp): the front end (`FrontRun`: scanner, preprocessor,
declarations, expressions, statements, pragmas), the code generator (`BackRun`), the inline assembler and the runtime support.
Between the scanner and the object there are three representations:

1. **The front end's tree.** The parser does not build a syntax tree and then type it: it calls semantic actions as it reads
   (`AddOp`, `BinOp`, `RelOp`, `IntOp`, `ShiftOp`, `AsgnOp`, `CnvOp` in expr/cmath.cpp; the leaves `VarLeaf`, `IntLeaf` in
   expr/cexpr.cpp), and each statement becomes a typed expression tree (`TREEPTR`, opcodes `OPR_*`) appended to the function's
   list by `AddStmt` (stmt/cstmt.cpp): `OPR_FUNCTION`, `OPR_LABELCOUNT`, `OPR_RETURN`, `OPR_JUMPFALSE`, `OPR_LABEL`,
   `OPR_FUNCEND` ... The usual arithmetic conversions, implicit casts, constant folding (expr/cfold.cpp) and the symbol weights
   the register allocator later reads (`IncSymWeight`: a use inside a loop counts 16 times more) are all done here.
2. **The cg interface.** output/cgen.cpp walks those lists and calls the code generator: `CGProcDecl`, `CGParmDecl`,
   `CGAutoDecl`, `CGFEName`, `CGInteger`, `CGBinary`, `CGUnary`, `CGAssign`, `CGCall`, `CGCompare`, `CGFlow`, `CGControl`,
   `CGReturn`, the data calls `DG*` and the segment calls `BE*` (codegen/interface/cgprotos.h). This is OpenWatcom's real
   middle: its C, C++ and FORTRAN front ends all drive the same code generator through it. The code generator asks the front end
   back through the callbacks of codegen/interface/cgfertns.h: `FEName`, `FEExtName`, `FEAttr`, `FEAuxInfo` (calling
   conventions, registers saved, pragmas), `FESegID`, `FEBack`, `FEParmType`, `FEDbgType` ... (front/driver/cfeinfo.cpp).
3. **The code generator's instructions.** codegen/tree folds and addresses the cg calls' trees, and codegen/interface/generate.cpp
   lowers each routine into blocks of instructions and runs the passes below, then the x86 encoder writes OMF.

## The passes there are, and where they run

| Where | Pass | Source |
|---|---|---|
| front end's tree | constant folding (`FoldExprTree`, `DoConstFold` on every `AddStmt`) | front/expr/cfold.cpp |
| front end's tree | inline expansion of small functions (`-oe`), pruning unreferenced static functions | front/output/cgen.cpp |
| cg calls' trees | folding at construction, address folding, the address modes | codegen/tree |
| instructions | `FixReturns`, `BlockTrim`, `TailRecursion`, `InsDead`, `FixMemRefs` | codegen/ir, codegen/optimize |
| instructions | `PreOptimize`: common subexpressions, propagation, load/store, multiply by constants | codegen/optimize |
| instructions | `PropNullInfo`, conflicts, `SplitVars` and the loop optimizations (`-ol`: induction variables, invariants, unrolling) | codegen/optimize, codegen/analysis |
| instructions | `AxeDeadCode`, `FixIndex`, `FixSegments`, x87 and integer register allocation, `PostOptimize` | codegen/regalloc, x86/x87 |
| instructions | the stack map, block order, prologue and epilogue, instruction scheduling (`-or`), the peephole optimizer | codegen/schedule, codegen/peephole |

What runs on L2: nothing, to begin with. Everything after the cg interface is machine work and stays in the code generator.
The front end's passes are language rules (C's conversions, C's folding), so they stay where C semantics are applied. A pass
moves up to L2 only when a second back end needs it (the C++17 or C# writers, the 16-bit target, a native compile of Java or
C#) and only when moving it is proven: the front end's copy switched off and L2's switched on give the same objects on the
corpus. The candidates, in the order they are likely to be needed: constant folding with L2's stated rules (`Overflow`,
`Binary::is_signed`), unreferenced-function pruning, tail-call marking, inlining decisions.

## How L2 reaches it: two seams, in order

**Seam 1, the front end's semantic actions (now).** L2 is lowered into the front end's tree by calling the same semantic
actions the parser calls, in the same order, from the typed tree instead of from tokens. The interface is
`x86cc::BodyBuilder` (build/x86cc/l2body.hpp), which knows neither OpenWatcom's types nor translate::ir's: `name`, `integer`,
`binary`, `return_value` ... ; the front end implements it (front/stmt/cstmt.cpp, beside `Statement`, whose beginning and end of a body it shares) and the L2 side drives it (build/l2cc). A
compile on this seam is a normal compile of a C unit whose function bodies are empty (`int add(int a, int b) {}`): the
declarations, types, prototypes and pragmas go through the front end's declaration parser as text (the text L2 already
carries for a C unit: `Module::header`, the prototypes the C back end writes), and when the parser reaches a body that L2 gives,
`Statement` is replaced by the builder's walk of the tree (`L2Statement`). From the front end's tree down nothing changes, so
an L2 function whose tree matches the C text's gives the same object by construction, and the proof is a byte compare.

Why this seam first: identical objects are the strongest proof there is, and they are only reachable if every detail the C
parser applies (conversions, folding, the symbol weights that steer register allocation, label numbering, the end-of-function
label and dead-code flags) is applied by the same code. A lowering straight into the cg interface would have to re-create all
of them before its first identical object.

**Seam 2, the cg interface (later).** L2 is lowered straight into the cg calls, with the front-end callbacks answered from L2's
symbols and types (an L2 `FrontRun` beside the C one: names, attributes, calling conventions from `FnType`, segments from
`SegmentRef`). This is the seam for L2 that did not come from C: a Java, C# or Python program compiled natively with no C
semantics in between, where L2's own rules (Java's wrapping `int`, C#'s checked arithmetic) are stated in the tree. Its proof is
behaviour (the equivalence judges), and for L2 that did come from C, identical objects against seam 1.

The readable source CodeBreaker hands over stays C text (the premise: readable, compiles, behaves as the original). The text
path keeps proving that the deliverable compiles; the L2 path is proven to give the same object as the text path, so either
proves the other, and the L2 path saves writing and re-scanning the bodies.

## The targets

1. wcc386, 32-bit flat (Win32, Win95 PE, DOS extenders): first.
2. wcc, 16-bit segmented (Win16 NE, DOS): the same front end source, so the same `L2Statement` and builder compiled into
   cb_wcc_i86; near, far and huge pointers come from L2's `PtrType::space` and `SegmentRef`, the memory model from the unit's
   `CompilerTarget` and the compile's switches.
3. x64: MSVC and ml64 through C text, as today. A Win64 code generator for OpenWatcom is not part of this item.

## The proof

1. **Identical objects (seam 1).** For every function of a corpus, compile it both ways in the same folder, from a file of the
   same name and time (the object's module name and dependency record carry them), with the same switches: today's path (L2 to
   C text by translate/backends/c, then x86cc) and the L2 path (declarations as text, the body from the tree). Report, per
   corpus, functions the same, declined (a construct not lowered yet: today's path is used) and different (a bug; never
   accepted). The corpora: the decompiler's L2 documents of lz32.dll (93 functions) and the 16-bit lzexpand.dll (46)
   (`translate.l2.decompiler_documents_lose_nothing`), then the captured compiles of test-inputs/x86cc/gate (176), then the
   Win95 module builds.
2. **Identical behaviour**, where objects differ on purpose (a pass moved to L2 with a different result, seam 2, languages other
   than C): the per-function equivalence judge on the Unicorn oracle, and at milestones the MINI.CAB boot to Setup.
3. **Nothing else moves.** x86cc.replay (every captured compile the same in-process) stays 176 of 176: with no L2 bodies given the
   front end runs exactly as before.
4. **Never slower.** Compile time both ways over each corpus, in the report of each step.

## Step order

1. This document.
2. The first vertical slice: `BodyBuilder` with names, integer literals, the binary arithmetic, bitwise, shift and comparison
   operators and `return`; `L2Statement`; `l2cc::compile` for one `MethodDecl`; one small function the same object both ways.
3. Statements: locals, assignments and compound assignments, `if`/`else`, the loops, `break`/`continue`, labels and `goto`,
   `switch`.
4. Expressions: calls (prototyped), casts, unary operators, pointers, indexing, fields, `&&`/`||`, `?:`, the comma.
5. The corpus harness on lz32 and lzexpand's L2 documents: the same / declined / different, and the times.
6. wcc (16-bit): the builder in cb_wcc_i86; far and near pointers, segments; the 16-bit corpus.
7. Declarations from the tree (types, prototypes, globals, struct layouts through the front end's declaration actions), so no
   text is scanned at all.
8. Seam 2: L2 into the cg interface, the callbacks from L2; a Java or C# program compiled natively, judged by behaviour.
9. The build lanes compile through L2 by default wherever the corpus shows the same objects; the text path stays the check of
   the deliverable.

## Status

- 2026-11-28: this plan.
- 2026-11-28: step 2, the first vertical slice. `x86cc::BodyBuilder` and `BodySource` (build/x86cc/l2body.hpp); the front end's
  `L2Statement` (front/stmt/cstmt.cpp: `Statement`'s beginning and end of a body are now `BeginFuncBody` and `EndFuncBody`, shared),
  `NameLeaf` and `IntConstLeaf` (front/expr/cexpr.cpp: what `SymLeaf` and `ConstLeaf` make, without tokens); `x86cc::compile` takes
  the bodies; `l2cc::compile`, `declines` and `head` (build/l2cc). Lowered: parameters, integer literals, the sixteen binary
  arithmetic, shift, bitwise and comparison operators, `return` with and without a value. The same object both ways, byte for
  byte, on wcc386 (`add`; `a - b * 3`, `(x << 2) ^ y` on unsigned, `a / b + a % b`, `a < b`, a 64-bit multiply and a void
  return in one unit, with the default switches and with `-ox -s`) and on wcc (a 16-bit `a + (b & 255)`, large model), and a
  different body gives a different object (`build.l2cc.*`, 4 tests). x86cc.replay unchanged: 176 of 176 captured compiles the same.
  Not yet: locals, the other statements, calls, casts, pointers; line numbers (`-d1` and up: the stub's lines are not the
  text's); the corpus harness (step 5).
- 2026-11-28: steps 3 to 5. The builder takes every statement and expression the C back end writes for the decompiler's
  documents: labels, `if`/`else` (and `else if`, and a bare jump as the then-branch), `while`, `do`, `for`, `switch` with its
  cases and default, `break`, `continue`, `goto`, `{ }`; names (an undeclared one called is a function, as the parser makes it),
  integer and character literals typed as the scanner types their spelling, the unary operators, casts, assignments and the
  compound ones, calls with and without parameters (prototyped or not, any convention the heading declares: `__stdcall`,
  `__cdecl16far`, ...), `.`, `->`, `[]`, `&&`, `||` and the comma. A statement's call says what the text has after it (`Next`:
  another statement, `else`, the block's `}`, a do's `while`), which is what decides how the parser closes the blocks it ends.
  The front end gained the token-free halves of its actions (FoundSymLeaf, DotOpOf, ArrowOpOf, StartFuncOf, FinishCall, StartBlock,
  NewLoopOf, ElseOf; the parser's own paths call them, unchanged in what they do) and L2TypeName, which reads a cast's type through
  the declarator parser from its text. The definition's text the L2 way compiles is the C back end's own head and locals.
  The corpus (`build.l2cc.corpus_lz32_and_lzexpand`): each function of lz32's and lzexpand's L2 documents compiled both ways with
  a header made from the documents (the decompiler's prelude, the structures, globals and headings they name). Before (the first
  slice): lz32 0 of 93 the same, lzexpand 1 of 46. Now: lz32 83 the same, 0 different, 4 declined (a macro called: CONCAT22 and
  the like), 6 not compiled by the text path either; lzexpand 19 the same, 0 different, 3 declined (macros), 24 not compiled by the
  text path (the C back end's text without the module's passes: MK_FP, `a2._2_2_` pieces). x86cc.replay 176 of 176; the options
  corpus as before (2,741 of 2,967, the same 226 differing, by their scratch path). Speed: the functions that are the same take
  about as long either way (the text written and compiled against the stub written and the body built; within the shared
  machine's noise, the L2 way 0 to 8% slower), so the L2 way is not yet a speed-up. Next: the decompiler's helper macros as trees
  (CONCATxy, SUBxy ...), the module's passes on the tree so the text path's failures go, then the Win95 builds.
- 2026-11-28: the helper macros. A call of a macro the unit defines (the decompiler's CONCAT22, CONCAT31, CARRY2 ..., the period's
  MAKELONG and MAKEWORD, a global written as a macro) is lowered as the expression it stands for: the builder gives the macro as
  the unit defines it (`BodyBuilder::macro`: its replacement list token by token, from the front end's own macro table, so the
  16-bit and 32-bit headers' different definitions, and period16's, are each what is read), and build/l2cc reads that list as C
  (casts, the binary and unary operators, calls, `[]`, `.`, `->`, a macro inside another), building each parameter's argument from
  the tree where the list names it (twice where it is named twice, as the preprocessor's text has it). What a list holds that is
  not read (`?:`, `sizeof`, `#`, strings) declines the function. Corpus: lz32 87 the same (was 83), 0 different, 0 declined (was 4),
  6 not compiled by the text path; lzexpand 22 the same (was 19), 0 different, 0 declined (was 3), 24 not compiled by the text
  path. x86cc.replay 176 of 176; the options corpus the same 2,741 of 2,967 (the same 226 differing) as the program before the
  change. Speed, best of 5: lz32's 87 233 ms through L2 against 208 ms from their text, lzexpand's 22 42 against 40 ms (the L2 way
  still 5 to 12% slower).
- 2026-11-28: casts' types from the tree (the plan's step 3 of this round, done before the build path). A cast's type is made by
  the front end from its parts rather than read from its text by the declarator parser: its base by `BodyBuilder::base_type`
  (the front end's L2BaseType in declare/ctype.cpp: what DeclSpecifiers makes of the scalar keywords or of one typedef name, with
  the modifiers the typedef carries), then one `BodyBuilder::pointer_to` for each PtrType of the tree (and the one `*` of a
  function pointer: `code *`), each the `*` step of Pointer (L2PointerTo in declare/cdecl2.cpp: the pending modifiers become the
  pointer's flags). The base is named as the C back end names it, and the tree's pointers are checked against the back end's
  text; what the front end cannot make without reading (a macro, a tag, an array) is read from its text as before, and counted.
  A macro's casts are made the same way from its tokens. Corpus: lz32 87 the same with all 298 of their casts' types made from
  the tree (0 read), lzexpand 22 with all 226 made; 0 different. x86cc.replay 176 of 176; the options corpus unchanged (2,741 of
  2,967, the same 226). Speed: within the noise of the machine, the L2 way still about 5 to 10% slower than the text.
- 2026-11-28: measured through the real build path. `CB_L2CC_MEASURE=1` asks a module build (16-bit: module_build16, 32-bit:
  module_build32) to compile each function again through L2 beside its own compiles (build/l2cc/measure.hpp): the function's tree
  against the very text the build compiled (the build's record of each object: its options and text), with the module's header
  (m.h, in the period's spelling on 16-bit: the lowering spells the casts' types as WORD, LONG ... and CONCAT22/CONCAT11 as
  MAKELONG/MAKEWORD, as period16 does the text). The statements decide: the head and the locals are the build's own text (the
  module's passes write them otherwise: `__export`, old-style parameters, `__far` locals, `= codebreaker_ds()`), the statements
  come from the tree. Each function is the same, different (a bug), declined, or rewritten (its statements are the module's passes'
  text, which the tree does not hold: tried anyway, and counted the same when the passes' text compiles to the tree's code).
  Counts with the build's own header and options: lzexpand 12 of 46 the same (7 of them with statements the passes rewrote to
  the same code; all 12 with the build's head and locals), 0 different, 0 declined, 34 rewritten (33 by the C back end's 16-bit
  passes, 1 by the build's text passes); lz32 37 of 39 the same, 0 different, 0 declined, 2 rewritten (by the build's text passes:
  addresses relocated as text). The images are the same with and without measuring (lzexpand byte for byte; lz32 but for the time
  stamps two builds of it always differ in). Speed on the real path: lzexpand's 12 in 106 ms through L2 against 57 ms from their
  text, lz32's 37 in 266 against 165 ms (the L2 way writes and scans the definition and builds the body; not yet a saving).
  What the 34 need is the module's passes on the tree: the C back end's 16-bit passes (translate/backends/c/passes*.cpp) do not
  change the tree, they mark nodes and give them text (`Now::marks`, `whole`, `ren`: the `_far` cast, MK_FP, the data segment's
  globals by name, `(int *)0x0` as `0`), so the lowering cannot see them; either the passes make tree nodes, or the back end
  hands its marks over by node beside its tree. That, the build's own text passes (calls by address named, function pointer
  stores, the unspecified AX result, the 32-bit relocations) on the tree, and the line numbers (-d1) remain.
- 2026-11-29: the C back end's marks handed to the lowering, and the tree the build wrote from. Two things kept the real build's
  lzexpand functions from compiling through L2. (1) The tree measured was the decompiler's document before the module's 16-bit
  passes on it (globals16, farptr16, calls16, structs16, the results' names: Track 1's fixes, which change the document); now, with
  CB_L2CC_MEASURE=1, the decompiler keeps the tree it wrote from (`FunctionNotes::written`, translate/native_l2.hpp `Written`).
  (2) The C back end's passes mark nodes and give them text rather than change the tree; now the writer hands those over when asked
  (`Library::function(..., handed)`, ctree `Handover`): by the node's place in its walk of the body as given (`handed_order`), an
  expression written as other text (the passes' whole rewrites, the frame's, aliases', `_ss` names), a cast's type written otherwise
  (`_far`, `_near`, `_ds`, callee-pops), a statement left out, lines written before or after one. The lowering (build/l2cc `Hand`)
  builds those nodes from that text, read as C by the macro reader (now with assignments, `++`/`--`, characters), and a literal the
  decompiler spelled by a header's name (LZERROR_BADINHANDLE) likewise; a statement mark it does not place fails the function. The
  report names the functions declined or rewritten; CB_L2CC_KEEP=1 also keeps each rewritten one's folder (l2.obj, l2.run.txt,
  handed.txt). Real build path, before -> after: lzexpand 9 -> 43 the same of 46 (34 of them with 426 nodes built from the passes'
  text), 0 different, 0 declined, 37 -> 3 rewritten (sub_11_034E by the build's text passes; sub_11_00D8 and sub_7_01E0 by the
  module's passes); lz32 unchanged, 37 of 39 the same, 2 rewritten by the build's text passes. Images: lzexpand the same byte for
  byte measured before the change, measured after, and not measured. Proof: build.l2cc 7/7; x86cc_replay 176 of 176 (the front end is
  not touched, so the options corpus was not rerun). Speed: lzexpand's 43 in 411 ms through L2 against 363 ms from their text (still
  about 10 to 40% slower on the shared machine: the L2 way writes and scans the definition, and now also reads the handed texts).
  Hand-over (the worktree was removed): left is sub_7_01E0 (the front end refuses `codebreaker_frame.axStack_1a` built through
  the handed text: "Expression for '.' must be a 'structure' or 'union'", and lvalue errors -- the `_Packed struct` frame local, or
  the period16 spelling of the handed text (`uint1`/`int2` are spelled before period16 in handed.txt), to be found), sub_11_00D8
  (the build's cut of its text fails: `int_CX` ... dropped and renamed by the passes), the build's own text passes on the tree
  (calls by address named, function-pointer stores, the unspecified-AX result, 32-bit relocations: sub_11_034E, lz32's two), then
  making the commonest handed texts real tree nodes (the frame's fields as Select, `_far` casts as far PtrTypes, MK_FP as a call).
