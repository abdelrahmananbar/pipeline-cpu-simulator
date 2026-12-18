/* Tests for the assembler and the pipeline. Run with `make test`. */
#include "cpu.h"

#include <stdio.h>
#include <string.h>

static int failures = 0, checks = 0;

#define CHECK(cond) do { checks++; if (!(cond)) { failures++; printf("  failed: %s (line %d)\n", #cond, __LINE__); } } while (0)

static CPU cpu;
static char events[16384];

static void on_event(void *ctx, int cycle, const char *message) {
    (void) ctx;
    size_t n = strlen(events);
    snprintf(events + n, sizeof events - n, "[%d] %s\n", cycle, message);
}

/* Assembles and runs a program to the end. Returns false if it didn't assemble. */
static bool run(const char *source) {
    static uint32_t words[DATA_START];
    char error[256];
    int n = cpu_assemble(source, words, DATA_START, error, sizeof error);
    if (n < 0) {
        printf("  could not assemble: %s\n", error);
        return false;
    }
    events[0] = '\0';
    Callbacks cb = {on_event, NULL};
    cpu_init(&cpu, cb);
    cpu_load(&cpu, words, n);
    cpu_run(&cpu, MAX_CYCLES);
    return true;
}

static bool assembles(const char *source, char *error, size_t size) {
    static uint32_t words[DATA_START];
    return cpu_assemble(source, words, DATA_START, error, size) >= 0;
}

static void test_encoding_round_trips(void) {
    Fields r = {.op = OP_SUB, .r1 = 31, .r2 = 7, .r3 = 19};
    Fields d = cpu_decode(cpu_encode(r));
    CHECK(d.op == OP_SUB && d.r1 == 31 && d.r2 == 7 && d.r3 == 19);

    Fields i = {.op = OP_ADDI, .r1 = 3, .r2 = 4, .imm = -131072};
    d = cpu_decode(cpu_encode(i));
    CHECK(d.op == OP_ADDI && d.r1 == 3 && d.r2 == 4 && d.imm == -131072);
    i.imm = 131071;
    CHECK(cpu_decode(cpu_encode(i)).imm == 131071);

    Fields s = {.op = OP_SLL, .r1 = 1, .r2 = 2, .shamt = 8191};
    d = cpu_decode(cpu_encode(s));
    CHECK(d.shamt == 8191 && d.r3 == 0);

    Fields j = {.op = OP_J, .address = 1023};
    CHECK(cpu_decode(cpu_encode(j)).address == 1023);

    /* the field layout from the spec: opcode in bits 31-28, R1 in 27-23, R2 in 22-18 */
    CHECK(cpu_encode(i) == (3u << 28 | 3u << 23 | 4u << 18 | 131071u));

    char text[TEXT_SIZE];
    cpu_disassemble(cpu_encode((Fields) {.op = OP_BNE, .r1 = 1, .r2 = 2, .imm = -3}), text, sizeof text);
    CHECK(strcmp(text, "BNE R1 R2 -3") == 0);
}

static void test_assembler_reports_errors_with_line_numbers(void) {
    char e[256];
    CHECK(!assembles("ADDI R1 R0 1\nJUMP 3\n", e, sizeof e) && strstr(e, "Line 2") && strstr(e, "JUMP"));
    CHECK(!assembles("ADD R1 R2 R32\n", e, sizeof e) && strstr(e, "R32"));
    CHECK(!assembles("ADDI R1 R0 200000\n", e, sizeof e) && strstr(e, "18 bits"));
    CHECK(!assembles("ADD R1 R2\n", e, sizeof e) && strstr(e, "R1 R2 R3"));
    CHECK(!assembles("BNE R1 R2 nowhere\n", e, sizeof e) && strstr(e, "nowhere"));
    CHECK(!assembles("a: ADDI R1 R0 1\na: ADDI R1 R0 1\n", e, sizeof e) && strstr(e, "twice"));
    CHECK(!assembles("; nothing here\n\n", e, sizeof e) && strstr(e, "no instructions"));
    CHECK(!assembles("SLL R1 R2 9000\n", e, sizeof e) && strstr(e, "shift"));
    CHECK(!assembles("J 1024\n", e, sizeof e));
    CHECK(assembles("addi r1, r0, 0x10 ; lower case, commas and hex are fine\n", e, sizeof e));
}

static void test_labels_become_offsets(void) {
    static uint32_t w[8];
    char e[128];
    int n = cpu_assemble("top: ADDI R1 R1 1\n BNE R1 R2 top\n J top\n", w, 8, e, sizeof e);
    CHECK(n == 3);
    CHECK(cpu_decode(w[1]).imm == -2);   /* from address 2 (after the BNE) back to 0 */
    CHECK(cpu_decode(w[2]).address == 0);
}

static void test_cycle_count_matches_the_formula(void) {
    /* with no branches, n instructions take 7 + 2(n - 1) cycles */
    for (int n = 1; n <= 12; n++) {
        char source[512] = "";
        for (int i = 0; i < n; i++) strcat(source, "ADDI R1 R0 1\n");
        run(source);
        CHECK(cpu.cycle == 7 + 2 * (n - 1));
        CHECK(cpu.retired == n);
    }
}

static void test_stage_timing(void) {
    run("ADDI R1 R0 7\nADDI R2 R0 9\n");
    const Row *a = &cpu.rows[0], *b = &cpu.rows[1];
    int part;
    CHECK(cpu_stage_of(a, 1, &part) == STAGE_IF);
    CHECK(cpu_stage_of(a, 2, &part) == STAGE_ID && part == 1);
    CHECK(cpu_stage_of(a, 3, &part) == STAGE_ID && part == 2);
    CHECK(cpu_stage_of(a, 4, &part) == STAGE_EX && part == 1);
    CHECK(cpu_stage_of(a, 5, &part) == STAGE_EX && part == 2);
    CHECK(cpu_stage_of(a, 6, NULL) == STAGE_MEM);
    CHECK(cpu_stage_of(a, 7, NULL) == STAGE_WB);
    CHECK(b->fetched == 3);
    /* IF only ever happens on odd cycles and MEM on even ones, so they never share memory */
    CHECK(cpu_stage_of(b, 8, NULL) == STAGE_MEM);
    CHECK(cpu.reg[1] == 7 && cpu.reg[2] == 9);
}

static void test_every_alu_instruction_with_forwarding(void) {
    run("ADDI R1 R0 12\nADDI R2 R0 5\nADD R3 R1 R2\nSUB R4 R3 R2\nMULI R5 R4 3\n"
        "ANDI R6 R5 20\nORI R7 R6 9\nSLL R8 R7 4\nSRL R9 R8 2\n");
    CHECK(cpu.reg[3] == 17 && cpu.reg[4] == 12 && cpu.reg[5] == 36);
    CHECK(cpu.reg[6] == 4 && cpu.reg[7] == 13 && cpu.reg[8] == 208 && cpu.reg[9] == 52);
    CHECK(cpu.forwards == 7);
    CHECK(!cpu.stopped);
}

static void test_srl_is_a_logical_shift(void) {
    run("ADDI R1 R0 -8\nSRL R2 R1 28\nSLL R3 R1 40\n");
    CHECK(cpu.reg[1] == -8);
    CHECK(cpu.reg[2] == 15);
    CHECK(cpu.reg[3] == 0);
}

static void test_r0_stays_zero(void) {
    run("ADDI R0 R0 5\nADDI R1 R0 1\n");
    CHECK(cpu.reg[0] == 0 && cpu.reg[1] == 1);
    CHECK(strstr(events, "R0 is always 0") != NULL);
}

static void test_loads_and_stores(void) {
    run("ADDI R1 R0 1024\nADDI R2 R0 10\nSW R2 R1 0\nADDI R3 R0 20\nSW R3 R1 1\n"
        "LW R4 R1 0\nLW R5 R1 1\nADD R6 R4 R5\nSW R6 R1 2\n");
    CHECK(cpu.memory[1024] == 10 && cpu.memory[1025] == 20 && cpu.memory[1026] == 30);
    CHECK(cpu.reg[6] == 30);
    CHECK(strstr(events, "R5 = 20 forwarded from LW R5 R1 1") != NULL);
}

static void test_store_value_is_forwarded(void) {
    run("ADDI R1 R0 1024\nADDI R2 R0 42\nSW R2 R1 5\n");
    CHECK(cpu.memory[1029] == 42);
}

static void test_loop_with_taken_branches(void) {
    run("ADDI R1 R0 0\nADDI R2 R0 1\nADDI R3 R0 6\nloop: ADD R1 R1 R2\nADDI R2 R2 1\nBNE R2 R3 loop\n"
        "ADDI R4 R0 1024\nSW R1 R4 0\n");
    CHECK(cpu.reg[1] == 15);
    CHECK(cpu.memory[1024] == 15);
    CHECK(cpu.flushes == 4);       /* the branch is taken four times */
    CHECK(cpu.retired == 3 + 5 * 3 + 2);
}

static void test_jump_flushes_the_next_instruction(void) {
    run("ADDI R1 R0 1\nJ skip\nADDI R1 R0 99\nskip: ADDI R2 R1 1\n");
    CHECK(cpu.reg[1] == 1 && cpu.reg[2] == 2);
    CHECK(cpu.flushes == 1);
    CHECK(cpu.rows[2].flushed > 0 && strcmp(cpu.rows[2].text, "ADDI R1 R0 99") == 0);
}

static void test_branch_not_taken_flushes_nothing(void) {
    run("ADDI R1 R0 3\nBNE R1 R1 5\nADDI R2 R0 4\n");
    CHECK(cpu.flushes == 0);
    CHECK(cpu.reg[2] == 4);
    CHECK(cpu.cycle == 7 + 2 * 2);
}

static void test_bad_memory_access_stops(void) {
    run("ADDI R1 R0 10\nLW R2 R1 0\n");
    CHECK(cpu.stopped);
    CHECK(strstr(cpu.stop_reason, "outside data memory") != NULL);
}

static void test_branch_out_of_the_program_stops(void) {
    run("ADDI R1 R0 1\nBNE R1 R0 5000\n");
    CHECK(cpu.stopped);
    CHECK(strstr(cpu.stop_reason, "outside instruction memory") != NULL);
}

static void test_infinite_loop_is_cut_off(void) {
    run("loop: J loop\n");
    CHECK(cpu.stopped);
    CHECK(cpu.cycle == MAX_CYCLES);
    CHECK(strstr(cpu.stop_reason, "loops forever") != NULL);
    CHECK(!cpu_step(&cpu));
}

int main(void) {
    struct { const char *name; void (*fn)(void); } tests[] = {
        {"encoding round trips", test_encoding_round_trips},
        {"assembler reports errors with line numbers", test_assembler_reports_errors_with_line_numbers},
        {"labels become offsets", test_labels_become_offsets},
        {"cycle count matches 7 + 2(n - 1)", test_cycle_count_matches_the_formula},
        {"stage timing", test_stage_timing},
        {"every ALU instruction, with forwarding", test_every_alu_instruction_with_forwarding},
        {"SRL is a logical shift", test_srl_is_a_logical_shift},
        {"R0 stays zero", test_r0_stays_zero},
        {"loads and stores", test_loads_and_stores},
        {"the value a store writes is forwarded", test_store_value_is_forwarded},
        {"loop with taken branches", test_loop_with_taken_branches},
        {"jump flushes the next instruction", test_jump_flushes_the_next_instruction},
        {"branch not taken flushes nothing", test_branch_not_taken_flushes_nothing},
        {"bad memory access stops", test_bad_memory_access_stops},
        {"branch out of the program stops", test_branch_out_of_the_program_stops},
        {"infinite loop is cut off", test_infinite_loop_is_cut_off},
    };
    int n = (int) (sizeof tests / sizeof tests[0]);
    for (int i = 0; i < n; i++) {
        int before = failures;
        tests[i].fn();
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", tests[i].name);
    }
    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
