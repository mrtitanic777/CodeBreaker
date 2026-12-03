/* cb/l2.h -- L2, CodeBreaker's one intermediate form: a function the decompiler lifted, or any L2 document, as a tree to walk.
 *
 *     cb_l2_doc* doc;
 *     cb_l2_open_function(f, NULL, &doc);                     a 32-bit x86 function's L2 document, as the decompiler made it
 *     const cb_l2_node* root = cb_l2_root(doc);
 *     printf("%s %s\n", cb_l2_node_kind(root), cb_l2_node_name(root));       "MethodDecl LZCopy"
 *     for (size_t i = 0; i < cb_l2_node_child_count(root); ++i) walk(cb_l2_node_child(root, i));
 *     cb_l2_free(doc);
 *
 * Every front end (the decompiler, the Java, C#, Python readers) writes L2 and every back end reads it, so one walk reads them all. A
 * node has a kind ("MethodDecl", "Block", "Binary", "Call" ...), a category (declaration, statement or expression), the nodes it holds in
 * source order, and where it has them a name, a type and a line. cb_l2_write gives a document (or one node and what is under it) as the
 * L2 JSON every tool of CodeBreaker reads; cb_l2_read makes a tree of such a document.
 *
 * A document and its node records are used by one thread at a time; different documents on different threads at once.
 */
#ifndef CB_L2_H
#define CB_L2_H

#include "cb/binary.h"
#include "cb/cb.h"

#ifdef __cplusplus
extern "C" {
#endif

/** cb_l2_doc: an L2 document (l2.h). Opaque; cb_l2_open_function or cb_l2_read makes one, cb_l2_free frees it.
 * @since 0.3
 */
typedef struct cb_l2_doc cb_l2_doc;

/** cb_l2_node: one node of an L2 document. Opaque; owned by its document, valid until it is freed.
 * @since 0.3
 */
typedef struct cb_l2_node cb_l2_node;

/** cb_l2_category: what a node is.
 * @since 0.3
 */
typedef enum cb_l2_category {
    CB_L2_DECLARATION = 0, /* a module, a type, a function, a field, a parameter ... */
    CB_L2_STATEMENT = 1,   /* a block, an if, a loop, a return ... */
    CB_L2_EXPRESSION = 2   /* a name, a literal, a call, an operator ... */
} cb_l2_category;

/** cb_l2_open_function: the L2 document the decompiler made of one function: the tree its C is written from.
 * @param function a function of a 32-bit x86 PE (cb_binary_function, cb_binary_function_find, cb_binary_function_at).
 * @param work NULL, or the progress (step "decompile") and the cancel token, as cb_decompile_options.work.
 * @param out receives the document; free it with cb_l2_free. Left NULL when the call fails.
 * @return CB_OK; CB_ERROR_UNSUPPORTED for a function of another kind of binary (this version lifts 32-bit x86 functions alone);
 *   CB_ERROR_NOT_FOUND when the decompiler made no document at that address, or cannot run (cb_decompiler_check); CB_ERROR_TOOL when the
 *   native decompiler failed; CB_ERROR_CANCELLED when the work said to stop; CB_ERROR_INVALID_ARGUMENT for a NULL argument;
 *   CB_ERROR_NOT_INITIALIZED before cb_init.
 * @ownership The caller owns the document; it does not need the binary to stay open.
 * @threads One decompile call runs at a time in the process; others wait.
 * @since 0.3
 */
CB_API cb_status cb_l2_open_function(const cb_function* function, const cb_work* work, cb_l2_doc** out);

/** cb_l2_read: an L2 document from its JSON text (what cb_l2_write gives, or any front end of CodeBreaker writes).
 * @param json the text, UTF-8; need not be NUL-terminated. A JSON array (a front end's units, a document each) is read as the Module
 *   that holds them.
 * @param size its length in bytes.
 * @param out receives the document; free it with cb_l2_free. Left NULL when the call fails.
 * @return CB_OK; CB_ERROR_FORMAT for text that is not JSON, or JSON that is not an L2 document (the message says where);
 *   CB_ERROR_INVALID_ARGUMENT for a NULL argument.
 * @ownership The caller owns the document; the text is not kept.
 * @threads Any thread (cb_init is not needed).
 * @since 0.3
 */
CB_API cb_status cb_l2_read(const char* json, size_t size, cb_l2_doc** out);

/** cb_l2_write: a document, or one node and everything under it, as L2 JSON (two-space indented).
 * @param doc the document.
 * @param node NULL for the whole document, or one of its nodes.
 * @param out receives the text. Free it with cb_string_free.
 * @return CB_OK; CB_ERROR_INVALID_ARGUMENT for a NULL doc or out, or a node of another document.
 * @ownership The caller owns the string.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API cb_status cb_l2_write(const cb_l2_doc* doc, const cb_l2_node* node, cb_string* out);

/** cb_l2_free: free a document and every node record of it.
 * @param doc NULL (nothing happens), or a document.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API void cb_l2_free(cb_l2_doc* doc);

/** cb_l2_root: the document's root node (for a decompiled function, its declaration).
 * @param doc the document.
 * @return the root, owned by the document; NULL for a NULL doc.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API const cb_l2_node* cb_l2_root(const cb_l2_doc* doc);

/** cb_l2_node_kind: the node's kind as L2 spells it ("MethodDecl", "Block", "If", "Binary", "Call", "Name", "Literal" ...).
 * @param node the node.
 * @return a string the library owns, valid while it is loaded; "" for a NULL node.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API const char* cb_l2_node_kind(const cb_l2_node* node);

/** cb_l2_node_category: whether the node is a declaration, a statement or an expression.
 * @param node the node.
 * @return a cb_l2_category; CB_L2_DECLARATION for a NULL node.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API cb_l2_category cb_l2_node_category(const cb_l2_node* node);

/** cb_l2_node_child_count: how many nodes this node holds (in the slots a walk follows).
 * @param node the node.
 * @return the count; 0 for a NULL node.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API size_t cb_l2_node_child_count(const cb_l2_node* node);

/** cb_l2_node_child: one node this node holds, in source order.
 * @param node the node.
 * @param index from 0 to cb_l2_node_child_count - 1.
 * @return the child, owned by the document; NULL for an index past the end or a NULL node.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API const cb_l2_node* cb_l2_node_child(const cb_l2_node* node, size_t index);

/** cb_l2_node_name: the name the node declares or uses: a function's, a parameter's, a local's, a called function's, a field's.
 * @param node the node.
 * @return a string the document owns; "" for a node with no name, or a NULL node.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API const char* cb_l2_node_name(const cb_l2_node* node);

/** cb_l2_node_type: the type of an expression, as L2 writes it ("i32", "u8*", "void").
 * Of a declaration, the type of what it declares, where L2 keeps one on the node.
 * @param node the node.
 * @return a string the document owns; "" when the node has no type, or for a NULL node.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API const char* cb_l2_node_type(const cb_l2_node* node);

/** cb_l2_node_line: the line of the source the node is on (a front end that reads source), or 0 when it has none (a decompiled function).
 * @param node the node.
 * @return the line, 1-based; 0 when not known, or for a NULL node.
 * @threads The document's thread.
 * @since 0.3
 */
CB_API uint32_t cb_l2_node_line(const cb_l2_node* node);

#ifdef __cplusplus
}
#endif

#endif
