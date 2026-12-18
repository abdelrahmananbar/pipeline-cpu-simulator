/*
 * Runs a program without a window and prints what every pipeline stage does
 * each cycle, a pipeline diagram, the final registers and data memory.
 *
 *   cpu-sim-cli [--quiet] program.asm
 */
#include "cpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char notes[4096];
} Session;

static void on_event(void *ctx, int cycle, const char *message) {
    (void) cycle;
    Session *s = ctx;
    size_t len = strlen(s->notes);
    snprintf(s->notes + len, sizeof s->notes - len, "         %s\n", message);
}

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = malloc((size_t) size + 1);
    size_t n = fread(text, 1, (size_t) size, f);
    text[n] = '\0';
    fclose(f);
    return text;
}

/* Prints a line without its trailing spaces. */
static void put_line(char *line) {
    size_t n = strlen(line);
    while (n > 0 && line[n - 1] == ' ') line[--n] = '\0';
    puts(line);
}

static void print_diagram(const CPU *cpu) {
    static char line[32 + 4 * (MAX_CYCLES + 1)];
    int n = snprintf(line, sizeof line, "%-26s", "");
    for (int c = 1; c <= cpu->cycle && n < (int) sizeof line - 8; c++) n += snprintf(line + n, sizeof line - (size_t) n, "%-4d", c);
    printf("\nPipeline diagram\n");
    put_line(line);
    for (int i = 0; i < cpu->row_count; i++) {
        const Row *r = &cpu->rows[i];
        char label[40];
        snprintf(label, sizeof label, "%3d  %s", r->pc, r->text);
        n = snprintf(line, sizeof line, "%-26s", label);
        for (int c = 1; c <= cpu->cycle && n < (int) sizeof line - 8; c++) {
            int part;
            int s = cpu_stage_of(r, c, &part);
            char cell[8];
            if (s < 0) snprintf(cell, sizeof cell, "    ");
            else if (r->flushed == c) snprintf(cell, sizeof cell, "x   ");
            else if (part) snprintf(cell, sizeof cell, "%s%d ", cpu_stage_name((Stage) s), part);
            else snprintf(cell, sizeof cell, "%-4s", cpu_stage_name((Stage) s));
            n += snprintf(line + n, sizeof line - (size_t) n, "%s", cell);
        }
        put_line(line);
    }
    printf("(x marks an instruction flushed by a taken branch or jump)\n");
}

int main(int argc, char **argv) {
    bool quiet = false;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--quiet") == 0) quiet = true;
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0 || argv[i][0] == '-') {
            fprintf(stderr, "usage: cpu-sim-cli [--quiet] program.asm\n");
            return argv[i][1] == 'h' || strcmp(argv[i], "--help") == 0 ? 0 : 2;
        } else path = argv[i];
    }
    if (!path) {
        fprintf(stderr, "usage: cpu-sim-cli [--quiet] program.asm\n");
        return 2;
    }
    char *source = read_file(path);
    if (!source) {
        fprintf(stderr, "Can't open %s.\n", path);
        return 1;
    }
    static uint32_t words[DATA_START];
    char error[256];
    int count = cpu_assemble(source, words, DATA_START, error, sizeof error);
    free(source);
    if (count < 0) {
        fprintf(stderr, "%s: %s\n", path, error);
        return 1;
    }

    static Session session;
    static CPU cpu;
    Callbacks cb = {on_event, &session};
    cpu_init(&cpu, cb);
    cpu_load(&cpu, words, count);

    printf("Program (%d instructions)\n", count);
    for (int i = 0; i < count; i++) {
        char text[TEXT_SIZE];
        cpu_disassemble(words[i], text, sizeof text);
        printf("  %4d  %08X  %s\n", i, words[i], text);
    }

    while (true) {
        session.notes[0] = '\0';
        if (!cpu_step(&cpu)) break;
        if (quiet) continue;
        printf("\nCycle %d\n", cpu.cycle);
        for (int s = 0; s < STAGE_COUNT; s++) {
            int part;
            const Row *r = cpu_row_in(&cpu, (Stage) s, &part);
            if (!r) {
                printf("  %-4s   -\n", cpu_stage_name((Stage) s));
                continue;
            }
            char where[16] = "", line[96];
            if (part) snprintf(where, sizeof where, "(%d of 2)", part);
            snprintf(line, sizeof line, "  %-4s   %-4d %-22s %s%s", cpu_stage_name((Stage) s), r->pc, r->text, where,
                     r->flushed == cpu.cycle ? "  flushed" : "");
            put_line(line);
        }
        if (session.notes[0]) printf("%s", session.notes);
    }

    print_diagram(&cpu);

    printf("\nRegisters\n");
    for (int i = 0; i < REGISTER_COUNT; i++) {
        printf("  R%-2d %11d%s", i, cpu.reg[i], i % 4 == 3 ? "\n" : "");
    }
    printf("  PC  %11d\n", cpu.pc);

    printf("\nData memory (words that are not 0)\n");
    bool any = false;
    for (int a = DATA_START; a < MEMORY_WORDS; a++) {
        if (cpu.memory[a]) {
            printf("  MEM[%d] = %d\n", a, cpu.memory[a]);
            any = true;
        }
    }
    if (!any) printf("  (all 0)\n");

    printf("\n%d cycles, %d instructions completed", cpu.cycle, cpu.retired);
    if (cpu.retired) printf(", %.2f cycles per instruction", (double) cpu.cycle / cpu.retired);
    printf(", %d flushed, %d values forwarded\n", cpu.flushes, cpu.forwards);
    if (cpu.stopped) {
        printf("Stopped early: %s\n", cpu.stop_reason);
        return 3;
    }
    return 0;
}
