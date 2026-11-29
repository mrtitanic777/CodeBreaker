/* Emulate -- one emulator for every processor: a CPU made from its SLEIGH description (the one the disassembler reads and the decompiler
 * lifts), a program loaded into its memory, stepped and run, its registers and memory read back, its writes watched. Plain C, on
 * emulate.h (and disasm.h to print each instruction as it runs).
 *
 *     Emulate                                 the tour: a Z80 program and a 6502 program, built in
 *     Emulate --trace                         the same, with every instruction as it runs
 *     Emulate z80 3E053D20FD76 0 0x5         any bytes for a processor: at an address, run to a stop address (or 10000 steps)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cb/cb.h"
#include "cb/disasm.h"
#include "cb/emulate.h"
#include "framework.h"

/* "3E 05 3d" -> bytes; the count, or 0 when the text is not hex. */
static size_t parse_hex(const char* text, unsigned char* out, size_t room) {
    size_t n = 0;
    int high = -1;
    for (; *text != '\0'; ++text) {
        const char c = *text;
        int d;
        if (c == ' ' || c == ',') continue;
        d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        if (high < 0) high = d;
        else {
            if (n == room) return 0;
            out[n++] = (unsigned char)(high * 16 + d);
            high = -1;
        }
    }
    return high < 0 ? n : 0;
}

/* What the trace prints each instruction with: the bytes it was loaded from, to disassemble them. */
typedef struct traced {
    const char* arch;
    const unsigned char* code;
    size_t size;
    uint64_t base;
} traced;

static void on_instruction(void* user, cb_cpu* cpu, uint64_t pc) {
    const traced* t = (const traced*)user;
    cb_instructions* list = NULL;
    const cb_instruction* ins;
    size_t n = 0;
    (void)cpu;
    if (pc < t->base || pc >= t->base + t->size) return;
    if (cb_disasm(t->arch, t->code + (pc - t->base), (size_t)(t->size - (pc - t->base)), pc, 1, &list) != CB_OK) return;
    ins = cb_instructions_data(list, &n);
    if (n == 1) printf("    %04llx  %-6s %s\n", (unsigned long long)pc, ins[0].mnemonic, ins[0].operands);
    cb_instructions_free(list);
}

static void on_write(void* user, const char* space, uint64_t address, uint32_t size, uint64_t value) {
    (void)user;
    printf("    write %s:%04llx = %0*llx\n", space, (unsigned long long)address, (int)(size * 2), (unsigned long long)value);
}

static const char* const stop_names[] = {"ran every step", "at the stop address", "not an instruction", "p-code failed"};

/* Every register, eight to a line. */
static void print_registers(const cb_cpu* cpu) {
    size_t n, i;
    const cb_register* regs = cb_cpu_registers(cpu, &n);
    for (i = 0; i < n; ++i) {
        uint64_t v = 0;
        fw_check(cb_cpu_reg_get(cpu, regs[i].name, &v), "cb_cpu_reg_get");
        printf("%s%s=%0*llx", i % 8 == 0 ? "  " : " ", regs[i].name, (int)(regs[i].size * 2), (unsigned long long)v);
        if (i % 8 == 7 || i + 1 == n) printf("\n");
    }
}

/* Loads `code` at `base`, steps the first few instructions one by one, runs the rest to `stop`, and prints what it did. */
static cb_cpu* run_program(const char* arch, const unsigned char* code, size_t size, uint64_t base, uint64_t stop, int trace) {
    cb_cpu* cpu = NULL;
    cb_cpu_run_result r;
    traced t;
    double started = fw_seconds();
    int i;
    t.arch = arch;
    t.code = code;
    t.size = size;
    t.base = base;
    fw_check(cb_cpu_create(arch, &cpu), "cb_cpu_create");
    fw_timed("cb_cpu_create", started);
    fw_check(cb_cpu_load(cpu, base, code, size), "cb_cpu_load");
    fw_check(cb_cpu_set_pc(cpu, base), "cb_cpu_set_pc");
    fw_check(cb_cpu_watch_writes(cpu, on_write, NULL), "cb_cpu_watch_writes");
    if (trace) fw_check(cb_cpu_trace(cpu, on_instruction, &t), "cb_cpu_trace");
    printf("  %s, %zu bytes at %04llx\n", cb_cpu_arch(cpu), size, (unsigned long long)base);
    for (i = 0; i < 3; ++i) {   /* the first three by cb_cpu_step */
        cb_cpu_stop why = CB_CPU_RAN;
        fw_check(cb_cpu_step(cpu, &why), "cb_cpu_step");
        printf("  step %d: pc=%04llx (%s)\n", i + 1, (unsigned long long)cb_cpu_pc(cpu), why == CB_CPU_RAN ? "ran" : stop_names[why]);
        if (why != CB_CPU_RAN) return cpu;
    }
    started = fw_seconds();
    fw_check(cb_cpu_run(cpu, 10000, &stop, &r), "cb_cpu_run");
    fw_timed("cb_cpu_run", started);
    printf("  run: %llu more steps, %s, pc=%04llx, %llu in all\n", (unsigned long long)r.steps, stop_names[r.stop], (unsigned long long)cb_cpu_pc(cpu),
           (unsigned long long)cb_cpu_steps(cpu));
    print_registers(cpu);
    return cpu;
}

static void tour(int trace) {
    /* Z80: the sum of 1..10 into (0x8000).  LD HL,8000 / LD B,10 / XOR A / loop: ADD A,B / DJNZ loop / LD (HL),A / HALT */
    static const unsigned char z80[] = {0x21, 0x00, 0x80, 0x06, 0x0A, 0xAF, 0x80, 0x10, 0xFD, 0x77, 0x76};
    /* 6502: X = 5 .. 1 stored at $0200+X.  LDX #5 / loop: TXA / STA $0200,X / DEX / BNE loop / BRK */
    static const unsigned char m6502[] = {0xA2, 0x05, 0x8A, 0x9D, 0x00, 0x02, 0xCA, 0xD0, 0xF9, 0x00};
    unsigned char mem[6];
    uint64_t a = 0;
    cb_cpu* cpu;

    printf("Z80: the sum of 1 to 10\n");
    cpu = run_program("z80", z80, sizeof z80, 0x0000, 0x000A, trace);
    fw_check(cb_cpu_reg_get(cpu, "A", &a), "cb_cpu_reg_get");
    fw_check(cb_cpu_read(cpu, 0x8000, mem, 1), "cb_cpu_read");
    printf("  A = %llu, (8000) = %u\n\n", (unsigned long long)a, mem[0]);
    cb_cpu_free(cpu);

    printf("6502: a count down into memory\n");
    cpu = run_program("6502", m6502, sizeof m6502, 0x8000, 0x8009, trace);
    fw_check(cb_cpu_read(cpu, 0x0200, mem, sizeof mem), "cb_cpu_read");
    printf("  $0200..$0205 = %02x %02x %02x %02x %02x %02x\n", mem[0], mem[1], mem[2], mem[3], mem[4], mem[5]);
    fw_check(cb_cpu_reg_set(cpu, "X", 0x42), "cb_cpu_reg_set");
    fw_check(cb_cpu_reg_get(cpu, "X", &a), "cb_cpu_reg_get");
    printf("  X set to %02llx\n", (unsigned long long)a);
    cb_cpu_free(cpu);
}

int main(int argc, char** argv) {
    static const char* const switches[] = {"--trace", NULL};
    fw_args args;
    fw_parse(argc, argv, "Emulate [--trace] [<arch> <hex bytes> [address] [stop address]]", 0, switches, &args);
    fw_start(&args);
    if (args.count >= 2) {
        unsigned char code[256];
        const size_t n = parse_hex(args.values[1], code, sizeof code);
        const uint64_t base = args.count > 2 ? strtoull(args.values[2], NULL, 0) : 0;
        const uint64_t stop = args.count > 3 ? strtoull(args.values[3], NULL, 0) : (uint64_t)-1;
        if (n == 0) {
            fprintf(stderr, "Emulate: %s is not bytes in hex\n", args.values[1]);
            return 2;
        }
        cb_cpu_free(run_program(args.values[0], code, n, base, stop, args.flags[0]));
    } else tour(args.flags[0]);
    fw_stop();
    return 0;
}
