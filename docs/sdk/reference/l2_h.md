# l2.h

[The reference](README.md)

```
cb/l2.h -- L2, CodeBreaker's one intermediate form: a function the decompiler lifted, or any L2 document, as a tree to walk.

    cb_l2_doc* doc;
    cb_l2_open_function(f, NULL, &doc);                     a 32-bit x86 function's L2 document, as the decompiler made it
    const cb_l2_node* root = cb_l2_root(doc);
    printf("%s %s\n", cb_l2_node_kind(root), cb_l2_node_name(root));       "MethodDecl LZCopy"
    for (size_t i = 0; i < cb_l2_node_child_count(root); ++i) walk(cb_l2_node_child(root, i));
    cb_l2_free(doc);

Every front end (the decompiler, the Java, C#, Python readers) writes L2 and every back end reads it, so one walk reads them all. A
node has a kind ("MethodDecl", "Block", "Binary", "Call" ...), a category (declaration, statement or expression), the nodes it holds in
source order, and where it has them a name, a type and a line. cb_l2_write gives a document (or one node and what is under it) as the
L2 JSON every tool of CodeBreaker reads; cb_l2_read makes a tree of such a document.

A document and its node records are used by one thread at a time; different documents on different threads at once.
```

## cb_l2_doc

`l2.h` · type · since 0.3

An L2 document (l2.h). Opaque; cb_l2_open_function or cb_l2_read makes one, cb_l2_free frees it.

```c
typedef struct cb_l2_doc cb_l2_doc;
```

## cb_l2_node

`l2.h` · type · since 0.3

One node of an L2 document. Opaque; owned by its document, valid until it is freed.

```c
typedef struct cb_l2_node cb_l2_node;
```

## cb_l2_category

`l2.h` · enum · since 0.3

What a node is.

```c
typedef enum cb_l2_category {
    CB_L2_DECLARATION = 0, /* a module, a type, a function, a field, a parameter ... */
    CB_L2_STATEMENT = 1,   /* a block, an if, a loop, a return ... */
    CB_L2_EXPRESSION = 2   /* a name, a literal, a call, an operator ... */
} cb_l2_category;
```

## cb_l2_open_function

`l2.h` · function · since 0.3

The L2 document the decompiler made of one function: the tree its C is written from.

```c
cb_status cb_l2_open_function(const cb_function* function, const cb_work* work, cb_l2_doc** out);
```

| Parameter | |
|---|---|
| `function` | a function of a 32-bit x86 PE (cb_binary_function, cb_binary_function_find, cb_binary_function_at). |
| `work` | NULL, or the progress (step "decompile") and the cancel token, as cb_decompile_options.work. |
| `out` | receives the document; free it with cb_l2_free. Left NULL when the call fails. |

**Returns.** CB_OK; CB_ERROR_UNSUPPORTED for a function of another kind of binary (this version lifts 32-bit x86 functions alone); CB_ERROR_NOT_FOUND when the decompiler made no document at that address, or cannot run (cb_decompiler_check); CB_ERROR_TOOL when the native decompiler failed; CB_ERROR_CANCELLED when the work said to stop; CB_ERROR_INVALID_ARGUMENT for a NULL argument; CB_ERROR_NOT_INITIALIZED before cb_init.

**Ownership.** The caller owns the document; it does not need the binary to stay open.

**Thread safety.** One decompile call runs at a time in the process; others wait.

**Samples.** [samples/WalkL2/main.cpp](../../../samples/WalkL2/main.cpp)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_open_function](functions/cb_l2_open_function.md)

## cb_l2_read

`l2.h` · function · since 0.3

An L2 document from its JSON text (what cb_l2_write gives, or any front end of CodeBreaker writes).

```c
cb_status cb_l2_read(const char* json, size_t size, cb_l2_doc** out);
```

| Parameter | |
|---|---|
| `json` | the text, UTF-8; need not be NUL-terminated. A JSON array (a front end's units, a document each) is read as the Module that holds them. |
| `size` | its length in bytes. |
| `out` | receives the document; free it with cb_l2_free. Left NULL when the call fails. |

**Returns.** CB_OK; CB_ERROR_FORMAT for text that is not JSON, or JSON that is not an L2 document (the message says where); CB_ERROR_INVALID_ARGUMENT for a NULL argument.

**Ownership.** The caller owns the document; the text is not kept.

**Thread safety.** Any thread (cb_init is not needed).

**Samples.** [samples/WalkL2/main.cpp](../../../samples/WalkL2/main.cpp)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_read](functions/cb_l2_read.md)

## cb_l2_write

`l2.h` · function · since 0.3

A document, or one node and everything under it, as L2 JSON (two-space indented).

```c
cb_status cb_l2_write(const cb_l2_doc* doc, const cb_l2_node* node, cb_string* out);
```

| Parameter | |
|---|---|
| `doc` | the document. |
| `node` | NULL for the whole document, or one of its nodes. |
| `out` | receives the text. Free it with cb_string_free. |

**Returns.** CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL doc or out, or a node of another document.

**Ownership.** The caller owns the string.

**Thread safety.** The document's thread.

**Samples.** [samples/WalkL2/main.cpp](../../../samples/WalkL2/main.cpp)

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_write](functions/cb_l2_write.md)

## cb_l2_free

`l2.h` · function · since 0.3

Free a document and every node record of it.

```c
void cb_l2_free(cb_l2_doc* doc);
```

| Parameter | |
|---|---|
| `doc` | NULL (nothing happens), or a document. |

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_free](functions/cb_l2_free.md)

## cb_l2_root

`l2.h` · function · since 0.3

The document's root node (for a decompiled function, its declaration).

```c
const cb_l2_node* cb_l2_root(const cb_l2_doc* doc);
```

| Parameter | |
|---|---|
| `doc` | the document. |

**Returns.** the root, owned by the document; NULL for a NULL doc.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_root](functions/cb_l2_root.md)

## cb_l2_node_kind

`l2.h` · function · since 0.3

The node's kind as L2 spells it ("MethodDecl", "Block", "If", "Binary", "Call", "Name", "Literal" ...).

```c
const char* cb_l2_node_kind(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a string the library owns, valid while it is loaded; "" for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_node_kind](functions/cb_l2_node_kind.md)

## cb_l2_node_category

`l2.h` · function · since 0.3

Whether the node is a declaration, a statement or an expression.

```c
cb_l2_category cb_l2_node_category(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a cb_l2_category; CB_L2_DECLARATION for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_node_category](functions/cb_l2_node_category.md)

## cb_l2_node_child_count

`l2.h` · function · since 0.3

How many nodes this node holds (in the slots a walk follows).

```c
size_t cb_l2_node_child_count(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** the count; 0 for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_node_child_count](functions/cb_l2_node_child_count.md)

## cb_l2_node_child

`l2.h` · function · since 0.3

One node this node holds, in source order.

```c
const cb_l2_node* cb_l2_node_child(const cb_l2_node* node, size_t index);
```

| Parameter | |
|---|---|
| `node` | the node. |
| `index` | from 0 to cb_l2_node_child_count - 1. |

**Returns.** the child, owned by the document; NULL for an index past the end or a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_node_child](functions/cb_l2_node_child.md)

## cb_l2_node_name

`l2.h` · function · since 0.3

The name the node declares or uses: a function's, a parameter's, a local's, a called function's, a field's.

```c
const char* cb_l2_node_name(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a string the document owns; "" for a node with no name, or a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_node_name](functions/cb_l2_node_name.md)

## cb_l2_node_type

`l2.h` · function · since 0.3

The type of an expression, as L2 writes it ("i32", "u8*", "void").

```c
const char* cb_l2_node_type(const cb_l2_node* node);
```

Of a declaration, the type of what it declares, where L2 keeps one on the node.

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** a string the document owns; "" when the node has no type, or for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_node_type](functions/cb_l2_node_type.md)

## cb_l2_node_line

`l2.h` · function · since 0.3

The line of the source the node is on (a front end that reads source), or 0 when it has none (a decompiled function).

```c
uint32_t cb_l2_node_line(const cb_l2_node* node);
```

| Parameter | |
|---|---|
| `node` | the node. |

**Returns.** the line, 1-based; 0 when not known, or for a NULL node.

**Thread safety.** The document's thread.

**Tests.** [Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp](../../../Sdk/CodeBreaker.Sdk/src/sdk/sdk_engines_test.cpp)

[The page of cb_l2_node_line](functions/cb_l2_node_line.md)

