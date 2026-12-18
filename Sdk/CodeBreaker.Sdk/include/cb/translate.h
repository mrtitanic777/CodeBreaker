/* cb/translate.h -- a source file in one language translated into another through L2, and proved: both programs built, run and
 * compared.
 *
 *     cb_translation* t;
 *     if (cb_file_translate("primes.py", "cpp17", "out", NULL, &t) == CB_OK) {
 *         if (cb_translation_verdict(t) == CB_TRANSLATION_AGREES) puts(cb_translation_checked(t));    out/ holds primes.cpp
 *         else printf("not handed over: %s\n", cb_translation_detail(t));
 *         cb_translation_free(t);
 *     }
 *
 * Every front end writes L2 and every back end reads it; a path is a pair of them that is wired end to end with a proof
 * (cb_translate_path_list). A translation is never handed over unless both programs ran and did the same: CB_TRANSLATION_AGREES is the
 * only verdict that writes files into the out folder. Each path needs its tools on this computer (Python and a C++17 compiler for
 * python -> cpp17, the .NET SDK for C#, a JDK for Java); the path's `needs` names them.
 */
#ifndef CB_TRANSLATE_H
#define CB_TRANSLATE_H

#include "cb/cb.h"

#ifdef __cplusplus
extern "C" {
#endif

/** cb_language: one language CodeBreaker reads or writes.
 * @field id the name the calls take ("python", "cpp17", "csharp", "java" ...).
 * @field name as people write it ("Python", "C++17").
 * @field extensions the file extensions it is read from, separated by spaces (".py"); "" for a language that is only written.
 * @field reads 1 when a front end reads it.
 * @field writes 1 when a back end writes it.
 * @since 0.3
 */
typedef struct cb_language {
    const char* id;
    const char* name;
    const char* extensions;
    uint32_t reads;
    uint32_t writes;
} cb_language;

/** cb_language_list: every language, in a fixed order.
 * @param count receives how many there are.
 * @return the first of count records the library owns, valid while it is loaded.
 * @threads Any thread, at any time (cb_init is not needed).
 * @since 0.3
 */
CB_API const cb_language* cb_language_list(size_t* count);

/** cb_translate_path: one translation wired end to end.
 * @field from the language it reads (a cb_language id).
 * @field to the language it writes.
 * @field proof how a translation along it is proved, in words.
 * @field needs the tools it needs, separated by spaces ("python cxx").
 * @since 0.3
 */
typedef struct cb_translate_path {
    const char* from;
    const char* to;
    const char* proof;
    const char* needs;
} cb_translate_path;

/** cb_translate_path_list: every path, in a fixed order.
 * @param count receives how many there are.
 * @return the first of count records the library owns, valid while it is loaded.
 * @threads Any thread, at any time (cb_init is not needed).
 * @since 0.3
 */
CB_API const cb_translate_path* cb_translate_path_list(size_t* count);

/** cb_translation_verdict_kind: how a translation ended.
 * @since 0.3
 */
typedef enum cb_translation_verdict_kind {
    CB_TRANSLATION_AGREES = 0,         /* translated, built, run beside the original: the same output and exit code */
    CB_TRANSLATION_REFUSED = 1,        /* the front end or the back end declined something in the program */
    CB_TRANSLATION_BAD_INPUT = 2,      /* the original did not build or run, so there is nothing to compare with */
    CB_TRANSLATION_COMPILE_FAILED = 3, /* the translation was written but did not build */
    CB_TRANSLATION_DIFFERS = 4         /* both ran and did not do the same */
} cb_translation_verdict_kind;

/** cb_translation: what cb_file_translate did. Opaque; cb_translation_free frees it.
 * @since 0.3
 */
typedef struct cb_translation cb_translation;

/** cb_translate_options: how cb_file_translate works. Make one with CB_TRANSLATE_OPTIONS_INIT.
 * @field struct_size sizeof(cb_translate_options).
 * @field from the language of the input (a cb_language id); NULL: the one its extension says.
 * @field work NULL, or the progress (steps "translate": functions written; "check": the proof's steps) and the cancel token, seen
 *   between steps.
 * @since 0.3
 */
typedef struct cb_translate_options {
    uint32_t struct_size;
    const char* from;
    const cb_work* work;
} cb_translate_options;

/** CB_TRANSLATE_OPTIONS_INIT: the defaults of cb_translate_options.
 * @since 0.3
 */
#define CB_TRANSLATE_OPTIONS_INIT {sizeof(cb_translate_options), NULL, NULL}

/** cb_file_translate: translate one source file and prove the result.
 * @param input the source file, UTF-8.
 * @param to the language to write (a cb_language id: "cpp17").
 * @param out_dir the folder the translation is written into (made); written only when the verdict is CB_TRANSLATION_AGREES.
 * @param options NULL for the defaults.
 * @param out receives what happened; free it with cb_translation_free. Left NULL when the call fails.
 * @return CB_OK whenever the translation ran to a verdict (read it with cb_translation_verdict); CB_ERROR_NOT_FOUND for a missing input
 *   file, or a tool the path needs that is not on this computer (the message names it); CB_ERROR_UNSUPPORTED when no path goes from the
 *   input's language to `to`; CB_ERROR_CANCELLED when the options' work said to stop; CB_ERROR_INVALID_ARGUMENT for a NULL argument;
 *   CB_ERROR_NOT_INITIALIZED before cb_init.
 * @ownership The caller owns the translation. The working files are made under the state folder and removed.
 * @threads Any thread; calls on different files run side by side.
 * @since 0.3
 */
CB_API cb_status cb_file_translate(const char* input, const char* to, const char* out_dir, const cb_translate_options* options, cb_translation** out);

/** cb_translation_verdict: how the translation ended.
 * @param translation the translation.
 * @return a cb_translation_verdict_kind; CB_TRANSLATION_REFUSED for a NULL translation.
 * @threads Any thread.
 * @since 0.3
 */
CB_API cb_translation_verdict_kind cb_translation_verdict(const cb_translation* translation);

/** cb_translation_detail: why it did not agree, or the first difference.
 * @param translation the translation.
 * @return a string the translation owns; "" when it agrees, or for a NULL translation.
 * @threads Any thread.
 * @since 0.3
 */
CB_API const char* cb_translation_detail(const cb_translation* translation);

/** cb_translation_checked: when it agrees, what was run beside what, in a sentence.
 * @param translation the translation.
 * @return a string the translation owns; "" when it did not agree, or for a NULL translation.
 * @threads Any thread.
 * @since 0.3
 */
CB_API const char* cb_translation_checked(const cb_translation* translation);

/** cb_translation_files: what was written into the out folder, relative to it, with / between folders.
 * @param translation the translation.
 * @param count receives how many there are (0 when it did not agree).
 * @return the first of count strings the translation owns; NULL when there are none.
 * @threads Any thread.
 * @since 0.3
 */
CB_API const char* const* cb_translation_files(const cb_translation* translation, size_t* count);

/** cb_translation_free: free a translation (the files it wrote stay).
 * @param translation NULL (nothing happens), or a translation.
 * @threads Any thread.
 * @since 0.3
 */
CB_API void cb_translation_free(cb_translation* translation);

#ifdef __cplusplus
}
#endif

#endif
