/* HelloBinary -- open a file with the CodeBreaker SDK and print what it is: its format, processor, sections, imports, exports, resources,
 * symbols and functions. Plain C, on the C interface (binary.h).
 *
 *     HelloBinary lz32.dll
 *     HelloBinary lzexpand.dll --analyze --memory      the file read into memory first; the functions found by reading the code too
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cb/binary.h"
#include "cb/cb.h"
#include "framework.h"

/* The file's bytes, read the plain C way (what a program that has a file in memory already would skip). */
static unsigned char* read_whole(const char* path, size_t* size) {
    FILE* f = fopen(path, "rb");
    unsigned char* data;
    long n;
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (unsigned char*)malloc(n > 0 ? (size_t)n : 1);
    *size = data != NULL && n > 0 ? fread(data, 1, (size_t)n, f) : 0;
    fclose(f);
    return data;
}

/* The analysis tells its progress: shown with --time, on stderr (stdout is the same on every run). */
static int told(void* user, const char* step, uint64_t done, uint64_t total) {
    if (*(const int*)user) fprintf(stderr, "%s: %llu of %llu\n", step, (unsigned long long)done, (unsigned long long)total);
    return 0;
}

int main(int argc, char** argv) {
    static const char* const switches[] = {"--analyze", "--memory", NULL};
    fw_args args;
    cb_binary* binary = NULL;
    const cb_section* sections;
    const cb_import* imports;
    const cb_export* exports;
    const cb_resource* resources;
    const cb_symbol* symbols;
    size_t count, i, modules = 0, found = 0, kinds[4] = {0, 0, 0, 0};
    char address[32];
    double t;

    fw_parse(argc, argv, "HelloBinary <file> [--analyze] [--memory]", 1, switches, &args);
    fw_start(&args);

    t = fw_seconds();
    if (args.flags[1]) {
        size_t size = 0;
        unsigned char* data = read_whole(args.values[0], &size);
        if (data == NULL) {
            fprintf(stderr, "HelloBinary: cannot read %s\n", args.values[0]);
            fw_stop();
            return 1;
        }
        fw_check(cb_binary_open_memory(data, size, fw_file_name(args.values[0]), &binary), "cb_binary_open_memory");
        free(data); /* (the binary has its own copy) */
        fw_timed("cb_binary_open_memory", t);
    } else {
        fw_check(cb_binary_open(args.values[0], &binary), "cb_binary_open");
        fw_timed("cb_binary_open", t);
    }

    printf("file      %s\n", fw_file_name(cb_binary_path(binary)));
    printf("format    %s (%s)\n", cb_binary_format(binary), cb_binary_kind(binary));
    printf("arch      %s\n", cb_binary_arch(binary)[0] ? cb_binary_arch(binary) : "(none)");
    printf("size      %llu bytes\n", (unsigned long long)cb_binary_size(binary));
    printf("base      0x%llx\n", (unsigned long long)cb_binary_image_base(binary));
    printf("entry     %s\n", cb_binary_entry(binary).style != CB_ADDRESS_NONE ? fw_address(cb_binary_entry(binary), address) : "(none)");

    sections = cb_binary_sections(binary, &count);
    printf("\nsections (%zu)\n", count);
    for (i = 0; i < count; ++i)
        printf("  %-10s %-14s size %8llu  file %8llu at 0x%06llx%s\n", sections[i].name, fw_address(sections[i].address, address),
               (unsigned long long)sections[i].size, (unsigned long long)sections[i].file_size, (unsigned long long)sections[i].file_offset,
               sections[i].code ? "  code" : "");

    imports = cb_binary_imports(binary, &count);
    for (i = 0; i < count; ++i) modules += i == 0 || strcmp(imports[i].module, imports[i - 1].module) != 0;
    printf("\nimports (%zu from %zu modules)\n", count, modules);
    for (i = 0; i < count; ++i) {
        if (imports[i].name != NULL) printf("  %-14s %s\n", imports[i].module, imports[i].name);
        else printf("  %-14s #%u\n", imports[i].module, imports[i].ordinal);
    }

    exports = cb_binary_exports(binary, &count);
    printf("\nexports (%zu)\n", count);
    for (i = 0; i < count; ++i)
        printf("  %4llu  %-14s %s\n", (unsigned long long)exports[i].ordinal, exports[i].forward ? exports[i].forward : fw_address(exports[i].address, address),
               exports[i].name ? exports[i].name : "(by ordinal)");

    resources = cb_binary_resources(binary, &count);
    printf("\nresources (%zu)\n", count);
    for (i = 0; i < count; ++i) {
        char id[16];
        snprintf(id, sizeof id, "#%u", resources[i].id);
        printf("  %-14s %-10s %6llu bytes", resources[i].type, resources[i].name ? resources[i].name : id, (unsigned long long)resources[i].size);
        if (resources[i].has_offset) printf(" at 0x%06llx", (unsigned long long)resources[i].file_offset);
        printf("\n");
    }

    symbols = cb_binary_symbols(binary, &count);
    for (i = 0; i < count; ++i) ++kinds[symbols[i].kind & 3];
    printf("\nsymbols (%zu: %zu exports, %zu imports, %zu entry)\n", count, kinds[CB_SYMBOL_EXPORT], kinds[CB_SYMBOL_IMPORT], kinds[CB_SYMBOL_ENTRY]);
    for (i = 0; i < count; ++i)
        if (symbols[i].kind == CB_SYMBOL_IMPORT && symbols[i].address.style != CB_ADDRESS_NONE) {
            printf("  the first import with a slot: %s!%s at %s\n", symbols[i].module, symbols[i].name, fw_address(symbols[i].address, address));
            break;
        }

    if (args.flags[0]) {
        cb_work work = CB_WORK_INIT;
        work.progress = told;
        work.user = &args.timing;
        t = fw_seconds();
        fw_check(cb_binary_analyze(binary, &work, &found), "cb_binary_analyze");
        fw_timed("cb_binary_analyze", t);
    }
    count = cb_binary_function_count(binary);
    if (args.flags[0]) printf("\nfunctions (%zu: %zu named by the file, %zu found by analysis)\n", count, count - found, found);
    else printf("\nfunctions (%zu)\n", count);
    for (i = 0; i < count; ++i) {
        const cb_function* f = cb_binary_function(binary, i);
        printf("  %-14s %s\n", fw_address(cb_function_address(f), address), cb_function_name(f));
    }

    cb_binary_close(binary);
    fw_stop();
    return 0;
}
