/*
 * A cycle-accurate simulator of a small 32-bit Von Neumann processor:
 * one 2048-word memory for instructions (words 0-1023) and data (1024-2047),
 * 31 general registers plus a hard-wired zero, 12 instructions and a
 * five-stage pipeline in which decode and execute each take two cycles.
 *
 * Memory is shared, so instruction fetch and data access can't happen in the
 * same cycle: a new instruction is fetched on odd cycles only, and the memory
 * stage only ever falls on even cycles. Data hazards are resolved by
 * forwarding, and branches and jumps are resolved at the end of execute.
 */
#ifndef CPU_H
#define CPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MEMORY_WORDS 2048
#define DATA_START 1024
#define REGISTER_COUNT 32
#define MAX_CYCLES 5000
#define MAX_ROWS 2600            /* instructions fetched in one run, including flushed ones */
#define TEXT_SIZE 48

typedef enum {
    OP_ADD, OP_SUB, OP_MULI, OP_ADDI, OP_BNE, OP_ANDI,
    OP_ORI, OP_J, OP_SLL, OP_SRL, OP_LW, OP_SW, OP_COUNT
} Opcode;

typedef enum { FORMAT_R, FORMAT_I, FORMAT_J } Format;

/* The fields of one instruction word. */
typedef struct {
    Opcode op;
    int r1, r2, r3;      /* 5 bits each */
    int shamt;           /* 13 bits, R format */
    int32_t imm;         /* 18 bits, signed, I format */
    uint32_t address;    /* 28 bits, J format */
} Fields;

typedef enum { STAGE_IF, STAGE_ID, STAGE_EX, STAGE_MEM, STAGE_WB, STAGE_COUNT } Stage;

/* One fetched instruction, as a row of the pipeline diagram. */
typedef struct {
    int pc;
    uint32_t word;
    char text[TEXT_SIZE];
    int fetched;          /* cycle of IF; ID is the next two cycles, EX the two after, then MEM, then WB */
    int flushed;          /* cycle it was discarded by a taken branch, or -1 */
    bool retired;

    /* values while in flight */
    Fields f;
    int32_t a, b, c;      /* values read for r1, r2, r3 */
    int32_t result;       /* ALU output, or the address for LW and SW */
    int32_t loaded;       /* value read by LW */
} Row;

typedef struct {
    void (*event)(void *ctx, int cycle, const char *message);
    void *ctx;
} Callbacks;

typedef struct {
    int32_t reg[REGISTER_COUNT];
    int pc;                       /* next address to fetch */
    int32_t memory[MEMORY_WORDS];
    int program_size;
    Callbacks cb;

    int cycle;                    /* cycles run so far; the next one is cycle + 1 */
    bool stopped;                 /* set by an error, such as a jump out of the program */
    char stop_reason[160];

    Row rows[MAX_ROWS];
    int row_count;

    /* what changed in the last cycle, for highlighting */
    int last_reg_write;           /* register number, or -1 */
    int last_mem_write;           /* address, or -1 */

    int retired, flushes, forwards;
} CPU;

/* Assembles a program into memory words. Lines may hold one instruction, a
   label ("loop:"), a comment (starting with ; or #), or nothing. BNE and J
   accept a label in place of a number. Returns the number of words, or -1
   with a message naming the line in `error`. */
int cpu_assemble(const char *source, uint32_t *words, int max_words, char *error, size_t error_size);

uint32_t cpu_encode(Fields f);
Fields cpu_decode(uint32_t word);
Format cpu_format(Opcode op);
const char *cpu_mnemonic(Opcode op);
/* "ADDI R1 R0 7" */
void cpu_disassemble(uint32_t word, char *buf, size_t size);

void cpu_init(CPU *cpu, Callbacks cb);
/* Loads assembled words at address 0. Registers, data memory and the pipeline are cleared. */
void cpu_load(CPU *cpu, const uint32_t *words, int count);

/* Runs one clock cycle. Returns false, doing nothing, once the program has finished. */
bool cpu_step(CPU *cpu);
void cpu_run(CPU *cpu, int max_cycles);
bool cpu_finished(const CPU *cpu);

/* The stage a row is in during `cycle` (1-based), or -1. `part` is set to 1 or 2 for ID and EX. */
int cpu_stage_of(const Row *row, int cycle, int *part);
const char *cpu_stage_name(Stage s);
/* The row in `stage` during the last cycle run, or NULL. */
const Row *cpu_row_in(const CPU *cpu, Stage stage, int *part);

#endif
