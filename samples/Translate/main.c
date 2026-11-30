/* Translate -- a source file in one language translated into another through L2, and proved: both programs built, run and compared, and
 * the translation handed over only when they agree. Plain C, on translate.h.
 *
 *     Translate primes.py cpp17 out        Python to C++17 (needs Python and a C++17 compiler): CPython and the C++ run beside each other
 *     Translate --list                     every language and every path wired end to end, with the tools each needs
 */
#include <stdio.h>
#include <string.h>

#include "cb/cb.h"
#include "cb/translate.h"
#include "framework.h"

static const char* const verdict_names[] = {"agrees", "refused", "bad input", "did not compile", "differs"};

static void list(void) {
    size_t n, i;
    const cb_language* languages = cb_language_list(&n);
    const cb_translate_path* paths;
    printf("Languages:\n");
    for (i = 0; i < n; ++i)
        printf("  %-10s %-12s %s%s%s%s\n", languages[i].id, languages[i].name, languages[i].reads ? "reads " : "", languages[i].writes ? "writes " : "",
               languages[i].extensions[0] != '\0' ? "from " : "", languages[i].extensions);
    paths = cb_translate_path_list(&n);
    printf("Paths:\n");
    for (i = 0; i < n; ++i) printf("  %s -> %s (needs %s)\n", paths[i].from, paths[i].to, paths[i].needs);
}

/* Told as the translation goes: once per step that begins, on stderr (the counts vary from run to run). */
static int on_progress(void* user, const char* step, uint64_t done, uint64_t total) {
    const fw_args* args = (const fw_args*)user;
    if (args->timing) fprintf(stderr, "[progress] %s %llu/%llu\n", step, (unsigned long long)done, (unsigned long long)total);
    return 0;
}

int main(int argc, char** argv) {
    static const char* const switches[] = {"--list", NULL};
    fw_args args;
    cb_translation* t = NULL;
    cb_translate_options options = CB_TRANSLATE_OPTIONS_INIT;
    cb_work work = CB_WORK_INIT;
    const char* const* files;
    size_t n, i;
    double started;
    fw_parse(argc, argv, "Translate <source file> <language> <out folder> | --list", 0, switches, &args);
    fw_start(&args);
    if (args.flags[0]) {
        list();
        fw_stop();
        return 0;
    }
    if (args.count < 3) {
        fprintf(stderr, "Translate: give a source file, the language to write (cpp17) and an out folder, or --list\n");
        return 2;
    }
    work.progress = on_progress;
    work.user = &args;
    options.work = &work;
    started = fw_seconds();
    fw_check(cb_file_translate(args.values[0], args.values[1], args.values[2], &options, &t), "cb_file_translate");
    fw_timed("cb_file_translate", started);
    printf("%s -> %s: %s\n", fw_file_name(args.values[0]), args.values[1], verdict_names[cb_translation_verdict(t)]);
    if (cb_translation_verdict(t) == CB_TRANSLATION_AGREES) {
        printf("  %s\n", cb_translation_checked(t));
        files = cb_translation_files(t, &n);
        printf("  written into %s:\n", fw_file_name(args.values[2]));
        for (i = 0; i < n; ++i) printf("    %s\n", files[i]);
    } else
        printf("  not handed over: %s\n", cb_translation_detail(t));
    {
        const int agrees = cb_translation_verdict(t) == CB_TRANSLATION_AGREES;
        cb_translation_free(t);
        fw_stop();
        return agrees ? 0 : 1;
    }
}
