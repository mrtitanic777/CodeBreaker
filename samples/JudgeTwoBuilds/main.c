/* JudgeTwoBuilds -- the original build of a program beside the one rebuilt from CodeBreaker's source: every function decompiled, compiled
 * with its lane's toolchain and run beside the original in the emulator, and the verdicts printed. Plain C, on judge.h.
 *
 *     JudgeTwoBuilds lz32.dll              the module's tally, and the verdict of each function the file names
 *     JudgeTwoBuilds lz32.dll LZCopy       one function's verdict
 *
 * The win32 lane builds with CodeBreaker's own compiler, which is in Core.dll. The verdicts are kept in the state folder, so a second run reads
 * them (only what changed is judged again).
 */
#include <stdio.h>
#include <string.h>

#include "cb/binary.h"
#include "cb/cb.h"
#include "cb/judge.h"
#include "framework.h"

static const char* const class_titles[CB_VERDICT_CLASSES] = {"verified", "weak", "identified", "unverified", "not judged", "does not compile", "no source"};

static int on_progress(void* user, const char* step, uint64_t done, uint64_t total) {
    const fw_args* args = (const fw_args*)user;
    if (args->timing) fprintf(stderr, "[progress] %s %llu/%llu\n", step, (unsigned long long)done, (unsigned long long)total);
    return 0;
}

static void print_verdict(const cb_function* f) {
    cb_verdict v;
    char at[32];
    const cb_status s = cb_function_verdict(f, NULL, &v);
    if (s == CB_ERROR_NOT_FOUND) {   /* (a function the lane does not judge: a data export, an entry point it leaves to the runtime) */
        printf("  %-24s %-12s not one the lane judges\n", cb_function_name(f), fw_address(cb_function_address(f), at));
        return;
    }
    fw_check(s, "cb_function_verdict");
    printf("  %-24s %-12s %s", cb_function_name(f), fw_address(cb_function_address(f), at), v.word);
    if (v.reason[0] != '\0' && v.verdict_class != CB_VERDICT_VERIFIED) printf(" (%s)", v.reason);
    printf("\n");
}

int main(int argc, char** argv) {
    fw_args args;
    cb_binary* binary = NULL;
    cb_judge_info info;
    cb_judge_options options = CB_JUDGE_OPTIONS_INIT;
    cb_work work = CB_WORK_INIT;
    size_t i;
    double started;
    fw_parse(argc, argv, "JudgeTwoBuilds <file> [function]", 1, NULL, &args);
    fw_start(&args);
    fw_check(cb_binary_open(args.values[0], &binary), "cb_binary_open");
    work.progress = on_progress;
    work.user = &args;
    options.work = &work;
    started = fw_seconds();
    fw_check(cb_module_judge(binary, &options, &info), "cb_module_judge");
    fw_timed("cb_module_judge", started);
    printf("%s: the %s lane judged %zu functions\n", fw_file_name(args.values[0]), info.lane, info.functions);
    for (i = 0; i < CB_VERDICT_CLASSES; ++i)
        if (info.by_class[i] != 0) printf("  %-18s %zu\n", class_titles[i], info.by_class[i]);
    printf("\n");
    if (args.count > 1) {
        const cb_function* f = NULL;
        fw_check(cb_binary_function_find(binary, args.values[1], &f), "cb_binary_function_find");
        print_verdict(f);
    } else {
        const size_t n = cb_binary_function_count(binary);
        printf("The functions %s names:\n", fw_file_name(args.values[0]));
        for (i = 0; i < n; ++i) print_verdict(cb_binary_function(binary, i));
    }
    cb_binary_close(binary);
    fw_stop();
    return 0;
}
