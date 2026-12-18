#include "cpu.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ------------------------------------------------------------------ instruction set */

static const char *MNEMONICS[OP_COUNT] = {
    "ADD", "SUB", "MULI", "ADDI", "BNE", "ANDI", "ORI", "J", "SLL", "SRL", "LW", "SW",
};

const char *cpu_mnemonic(Opcode op) {
    return op >= 0 && op < OP_COUNT ? MNEMONICS[op] : "???";
}

Format cpu_format(Opcode op) {
    switch (op) {
        case OP_ADD: case OP_SUB: case OP_SLL: case OP_SRL: return FORMAT_R;
        case OP_J: return FORMAT_J;
        default: return FORMAT_I;
    }
}

static bool writes_register(Opcode op) {
    return op != OP_BNE && op != OP_J && op != OP_SW && op < OP_COUNT;
}

uint32_t cpu_encode(Fields f) {
    uint32_t w = (uint32_t) f.op << 28;
    switch (cpu_format(f.op)) {
        case FORMAT_R:
            w |= (uint32_t) f.r1 << 23 | (uint32_t) f.r2 << 18 | (uint32_t) f.r3 << 13 | ((uint32_t) f.shamt & 0x1FFF);
            break;
        case FORMAT_I:
            w |= (uint32_t) f.r1 << 23 | (uint32_t) f.r2 << 18 | ((uint32_t) f.imm & 0x3FFFF);
            break;
        case FORMAT_J:
            w |= f.address & 0x0FFFFFFF;
            break;
    }
    return w;
}

Fields cpu_decode(uint32_t w) {
    Fields f;
    f.op = (Opcode) (w >> 28);
    f.r1 = (int) ((w >> 23) & 0x1F);
    f.r2 = (int) ((w >> 18) & 0x1F);
    f.r3 = (int) ((w >> 13) & 0x1F);
    f.shamt = (int) (w & 0x1FFF);
    int32_t imm = (int32_t) (w & 0x3FFFF);
    if (imm & 0x20000) imm -= 0x40000; /* sign-extend 18 bits */
    f.imm = imm;
    f.address = w & 0x0FFFFFFF;
    return f;
}

void cpu_disassemble(uint32_t word, char *buf, size_t size) {
    Fields f = cpu_decode(word);
    if (f.op >= OP_COUNT) {
        snprintf(buf, size, "(not an instruction)");
        return;
    }
    switch (f.op) {
        case OP_ADD: case OP_SUB:
            snprintf(buf, size, "%s R%d R%d R%d", cpu_mnemonic(f.op), f.r1, f.r2, f.r3);
            break;
        case OP_SLL: case OP_SRL:
            snprintf(buf, size, "%s R%d R%d %d", cpu_mnemonic(f.op), f.r1, f.r2, f.shamt);
            break;
        case OP_J:
            snprintf(buf, size, "J %u", (unsigned) f.address);
            break;
        default:
            snprintf(buf, size, "%s R%d R%d %d", cpu_mnemonic(f.op), f.r1, f.r2, (int) f.imm);
            break;
    }
}

/* ------------------------------------------------------------------ assembler */

#define MAX_LABELS 256

typedef struct {
    char name[32];
    int address;
} Label;

static void fail(char *error, size_t size, int line, const char *format, ...) {
    char message[200];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);
    snprintf(error, size, "Line %d: %s", line, message);
}

/* Splits a line into words, dropping comments and commas. Returns the count. */
static int split(char *line, char **words, int max) {
    char *comment = strpbrk(line, ";#");
    if (comment) *comment = '\0';
    int n = 0;
    char *save = NULL;
    for (char *t = strtok_r(line, " \t\r\n,", &save); t && n < max; t = strtok_r(NULL, " \t\r\n,", &save)) words[n++] = t;
    return n;
}

/* Takes a leading "name:" off the words; returns the label name or NULL. */
static char *take_label(char **words, int *n) {
    if (*n == 0) return NULL;
    char *w = words[0];
    size_t len = strlen(w);
    if (len > 1 && w[len - 1] == ':') {
        w[len - 1] = '\0';
        memmove(words, words + 1, (size_t) (*n - 1) * sizeof *words);
        (*n)--;
        return w;
    }
    /* "loop :" written with a space */
    if (*n >= 2 && strcmp(words[1], ":") == 0) {
        memmove(words, words + 2, (size_t) (*n - 2) * sizeof *words);
        *n -= 2;
        return w;
    }
    return NULL;
}

static bool valid_label(const char *s) {
    if (!isalpha((unsigned char) *s) && *s != '_') return false;
    for (const char *c = s; *c; c++) {
        if (!isalnum((unsigned char) *c) && *c != '_') return false;
    }
    return strlen(s) < 32;
}

static int parse_register(const char *s) {
    if ((s[0] != 'R' && s[0] != 'r') || !isdigit((unsigned char) s[1])) return -1;
    char *end;
    long n = strtol(s + 1, &end, 10);
    if (*end || n < 0 || n > 31) return -1;
    return (int) n;
}

static bool parse_number(const char *s, long *out) {
    char *end;
    long n = strtol(s, &end, 0);
    if (end == s || *end) return false;
    *out = n;
    return true;
}

static int find_label(const Label *labels, int count, const char *name) {
    for (int i = 0; i < count; i++) {
        if (strcmp(labels[i].name, name) == 0) return labels[i].address;
    }
    return -1;
}

int cpu_assemble(const char *source, uint32_t *words, int max_words, char *error, size_t error_size) {
    Label labels[MAX_LABELS];
    int label_count = 0;
    char *text = strdup(source);

    /* pass 1: find label addresses */
    int address = 0, line_no = 0;
    char *copy = strdup(source);
    for (char *line = copy; line; ) {
        char *next = strchr(line, '\n');
        if (next) *next++ = '\0';
        line_no++;
        char *w[8];
        int n = split(line, w, 8);
        char *label = take_label(w, &n);
        if (label) {
            if (!valid_label(label)) {
                fail(error, error_size, line_no, "\"%s\" is not a valid label name.", label);
                free(copy); free(text);
                return -1;
            }
            if (find_label(labels, label_count, label) >= 0) {
                fail(error, error_size, line_no, "the label \"%s\" is defined twice.", label);
                free(copy); free(text);
                return -1;
            }
            if (label_count < MAX_LABELS) {
                snprintf(labels[label_count].name, sizeof labels[0].name, "%s", label);
                labels[label_count++].address = address;
            }
        }
        if (n > 0) address++;
        line = next;
    }
    free(copy);

    /* pass 2: encode */
    int count = 0;
    line_no = 0;
    for (char *line = text; line; ) {
        char *next = strchr(line, '\n');
        if (next) *next++ = '\0';
        line_no++;
        char original[128];
        snprintf(original, sizeof original, "%s", line);
        char *w[8];
        int n = split(line, w, 8);
        take_label(w, &n);
        if (n == 0) { line = next; continue; }

        if (count >= max_words) {
            fail(error, error_size, line_no, "the program is longer than %d instructions.", max_words);
            free(text);
            return -1;
        }
        int op = -1;
        for (int i = 0; i < OP_COUNT; i++) {
            if (strcasecmp(w[0], MNEMONICS[i]) == 0) op = i;
        }
        if (op < 0) {
            fail(error, error_size, line_no, "\"%s\" is not an instruction.", w[0]);
            free(text);
            return -1;
        }
        Fields f = {.op = (Opcode) op};
        Format format = cpu_format(f.op);
        int expected = format == FORMAT_J ? 2 : 4;
        if (n != expected) {
            const char *shape = format == FORMAT_J ? "J address"
                : (op == OP_ADD || op == OP_SUB) ? "R1 R2 R3"
                : (op == OP_SLL || op == OP_SRL) ? "R1 R2 shift"
                : "R1 R2 immediate";
            fail(error, error_size, line_no, "%s takes %s.", MNEMONICS[op], format == FORMAT_J ? "an address" : shape);
            free(text);
            return -1;
        }
        if (format != FORMAT_J) {
            f.r1 = parse_register(w[1]);
            f.r2 = parse_register(w[2]);
            if (f.r1 < 0 || f.r2 < 0) {
                fail(error, error_size, line_no, "\"%s\" is not a register (use R0 to R31).", f.r1 < 0 ? w[1] : w[2]);
                free(text);
                return -1;
            }
        }
        long value = 0;
        if (op == OP_ADD || op == OP_SUB) {
            f.r3 = parse_register(w[3]);
            if (f.r3 < 0) {
                fail(error, error_size, line_no, "\"%s\" is not a register (use R0 to R31).", w[3]);
                free(text);
                return -1;
            }
        } else if (op == OP_SLL || op == OP_SRL) {
            if (!parse_number(w[3], &value) || value < 0 || value > 0x1FFF) {
                fail(error, error_size, line_no, "the shift amount must be a number from 0 to 8191.");
                free(text);
                return -1;
            }
            f.shamt = (int) value;
        } else if (op == OP_J) {
            int target = find_label(labels, label_count, w[1]);
            if (target >= 0) value = target;
            else if (!parse_number(w[1], &value) || value < 0 || value >= DATA_START) {
                fail(error, error_size, line_no, "\"%s\" is not a label or an instruction address (0 to %d).", w[1], DATA_START - 1);
                free(text);
                return -1;
            }
            f.address = (uint32_t) value;
        } else {
            int target = op == OP_BNE ? find_label(labels, label_count, w[3]) : -1;
            if (target >= 0) value = target - (count + 1); /* BNE is relative to the next instruction */
            else if (!parse_number(w[3], &value)) {
                fail(error, error_size, line_no, "\"%s\" is not a number%s.", w[3], op == OP_BNE ? " or a label" : "");
                free(text);
                return -1;
            }
            if (value < -131072 || value > 131071) {
                fail(error, error_size, line_no, "the immediate must fit in 18 bits (-131072 to 131071).");
                free(text);
                return -1;
            }
            f.imm = (int32_t) value;
        }
        words[count++] = cpu_encode(f);
        line = next;
    }
    free(text);
    if (count == 0) {
        snprintf(error, error_size, "The program has no instructions.");
        return -1;
    }
    return count;
}

/* ------------------------------------------------------------------ simulator */

static void event(CPU *cpu, const char *format, ...) {
    if (!cpu->cb.event) return;
    char message[256];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);
    cpu->cb.event(cpu->cb.ctx, cpu->cycle, message);
}

void cpu_init(CPU *cpu, Callbacks cb) {
    memset(cpu, 0, sizeof *cpu);
    cpu->cb = cb;
    cpu->last_reg_write = cpu->last_mem_write = -1;
}

void cpu_load(CPU *cpu, const uint32_t *words, int count) {
    Callbacks cb = cpu->cb;
    cpu_init(cpu, cb);
    if (count > DATA_START) count = DATA_START;
    for (int i = 0; i < count; i++) cpu->memory[i] = (int32_t) words[i];
    cpu->program_size = count;
}

const char *cpu_stage_name(Stage s) {
    static const char *names[STAGE_COUNT] = {"IF", "ID", "EX", "MEM", "WB"};
    return s < STAGE_COUNT ? names[s] : "?";
}

int cpu_stage_of(const Row *row, int cycle, int *part) {
    if (part) *part = 0;
    int age = cycle - row->fetched;
    if (age < 0 || age > 6) return -1;
    if (row->flushed >= 0 && cycle > row->flushed) return -1;
    switch (age) {
        case 0: return STAGE_IF;
        case 1: case 2: if (part) *part = age; return STAGE_ID;
        case 3: case 4: if (part) *part = age - 2; return STAGE_EX;
        case 5: return STAGE_MEM;
        default: return STAGE_WB;
    }
}

const Row *cpu_row_in(const CPU *cpu, Stage stage, int *part) {
    for (int i = cpu->row_count - 1; i >= 0; i--) {
        const Row *r = &cpu->rows[i];
        if (cpu->cycle - r->fetched > 6) break;
        if (cpu_stage_of(r, cpu->cycle, part) == (int) stage) return r;
    }
    if (part) *part = 0;
    return NULL;
}

static bool in_flight(const Row *r) {
    return r->flushed < 0 && !r->retired;
}

/* Whether anything is left to fetch or still in the pipeline. */
static bool work_left(const CPU *cpu) {
    if (cpu->stopped) return false;
    if (cpu->pc < cpu->program_size && cpu->row_count < MAX_ROWS) return true;
    for (int i = cpu->row_count - 1; i >= 0 && cpu->cycle - cpu->rows[i].fetched <= 6; i--) {
        if (in_flight(&cpu->rows[i])) return true;
    }
    return false;
}

bool cpu_finished(const CPU *cpu) {
    return cpu->cycle >= MAX_CYCLES || !work_left(cpu);
}

static void stop(CPU *cpu, const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(cpu->stop_reason, sizeof cpu->stop_reason, format, args);
    va_end(args);
    cpu->stopped = true;
    event(cpu, "Stopped: %s", cpu->stop_reason);
}

/* The value of register `r` for `row` as it enters EX: forwarded from an older
   instruction that hadn't written it back when `row` read the register file. */
static int32_t operand(CPU *cpu, Row *row, int index, int r, int32_t read) {
    if (r == 0) return 0;
    int read_cycle = row->fetched + 2;
    for (int i = index - 1; i >= 0; i--) {
        Row *p = &cpu->rows[i];
        if (row->fetched - p->fetched > 6) break;
        if (p->flushed >= 0 || !writes_register(p->f.op) || p->f.r1 != r) continue;
        if (p->fetched + 6 <= read_cycle) break; /* written back before the read: the read was fresh */
        int32_t value = p->f.op == OP_LW ? p->loaded : p->result;
        cpu->forwards++;
        event(cpu, "EX: R%d = %d forwarded from %s at address %d (the register file still had %d).", r, value, p->text, p->pc, read);
        return value;
    }
    return read;
}

static int32_t shift_left(int32_t v, int n) { return n >= 32 ? 0 : (int32_t) ((uint32_t) v << n); }
static int32_t shift_right(int32_t v, int n) { return n >= 32 ? 0 : (int32_t) ((uint32_t) v >> n); }

static void execute(CPU *cpu, Row *r, int index) {
    Fields *f = &r->f;
    switch (f->op) {
        case OP_ADD: case OP_SUB:
            r->b = operand(cpu, r, index, f->r2, r->b);
            r->c = operand(cpu, r, index, f->r3, r->c);
            break;
        case OP_BNE: case OP_SW:
            r->a = operand(cpu, r, index, f->r1, r->a);
            r->b = operand(cpu, r, index, f->r2, r->b);
            break;
        case OP_J:
            break;
        default:
            r->b = operand(cpu, r, index, f->r2, r->b);
            break;
    }
    uint32_t b = (uint32_t) r->b, c = (uint32_t) r->c, imm = (uint32_t) f->imm;
    switch (f->op) {
        case OP_ADD: r->result = (int32_t) (b + c); event(cpu, "EX: %d + %d = %d", r->b, r->c, r->result); break;
        case OP_SUB: r->result = (int32_t) (b - c); event(cpu, "EX: %d - %d = %d", r->b, r->c, r->result); break;
        case OP_MULI: r->result = (int32_t) (b * imm); event(cpu, "EX: %d x %d = %d", r->b, f->imm, r->result); break;
        case OP_ADDI: r->result = (int32_t) (b + imm); event(cpu, "EX: %d + %d = %d", r->b, f->imm, r->result); break;
        case OP_ANDI: r->result = (int32_t) (b & imm); event(cpu, "EX: %d AND %d = %d", r->b, f->imm, r->result); break;
        case OP_ORI: r->result = (int32_t) (b | imm); event(cpu, "EX: %d OR %d = %d", r->b, f->imm, r->result); break;
        case OP_SLL: r->result = shift_left(r->b, f->shamt); event(cpu, "EX: %d << %d = %d", r->b, f->shamt, r->result); break;
        case OP_SRL: r->result = shift_right(r->b, f->shamt); event(cpu, "EX: %d >>> %d = %d", r->b, f->shamt, r->result); break;
        case OP_LW: case OP_SW:
            r->result = (int32_t) (b + imm);
            event(cpu, "EX: address %d + %d = %d", r->b, f->imm, r->result);
            break;
        case OP_BNE:
            r->result = r->pc + 1 + f->imm;
            event(cpu, "EX: %d %s %d, so the branch is %s", r->a, r->a != r->b ? "!=" : "==", r->b, r->a != r->b ? "taken" : "not taken");
            break;
        case OP_J:
            r->result = (int32_t) (((uint32_t) (r->pc + 1) & 0xF0000000u) | f->address);
            break;
        default:
            event(cpu, "EX: %08X at address %d is not an instruction; it does nothing.", (unsigned) r->word, r->pc);
            break;
    }
}

/* Discards every instruction fetched after `index`. */
static void flush_after(CPU *cpu, int index) {
    for (int i = index + 1; i < cpu->row_count; i++) {
        Row *y = &cpu->rows[i];
        if (in_flight(y)) {
            y->flushed = cpu->cycle;
            cpu->flushes++;
            event(cpu, "Flushed %s (address %d).", y->text, y->pc);
        }
    }
}

bool cpu_step(CPU *cpu) {
    if (cpu_finished(cpu)) return false;
    cpu->cycle++;
    cpu->last_reg_write = cpu->last_mem_write = -1;
    int c = cpu->cycle;
    bool redirected = false;

    /* oldest first, so WB writes before ID reads in the same cycle */
    int start = cpu->row_count > 0 ? cpu->row_count - 1 : 0;
    while (start > 0 && c - cpu->rows[start - 1].fetched <= 6) start--;
    for (int i = start; i < cpu->row_count && !cpu->stopped; i++) {
        Row *r = &cpu->rows[i];
        if (!in_flight(r)) continue;
        switch (c - r->fetched) {
            case 1: /* ID, first cycle: split the word into fields */
                r->f = cpu_decode(r->word);
                break;
            case 2: /* ID, second cycle: read the register file */
                r->a = cpu->reg[r->f.r1];
                r->b = cpu->reg[r->f.r2];
                r->c = cpu->reg[r->f.r3];
                break;
            case 3: /* EX, first cycle: operands (with forwarding) and the ALU */
                execute(cpu, r, i);
                break;
            case 4: /* EX, second cycle: branches and jumps change the PC */
                if ((r->f.op == OP_BNE && r->a != r->b) || r->f.op == OP_J) {
                    int target = r->result;
                    event(cpu, "EX: %s sends the PC to %d.", r->f.op == OP_J ? "the jump" : "the taken branch", target);
                    flush_after(cpu, i);
                    if (target < 0 || target >= DATA_START) {
                        stop(cpu, "%s at address %d jumps to %d, outside instruction memory (0-%d).", r->text, r->pc, target, DATA_START - 1);
                    }
                    cpu->pc = target;
                    redirected = true;
                }
                break;
            case 5: /* MEM */
                if (r->f.op == OP_LW || r->f.op == OP_SW) {
                    int addr = r->result;
                    if (addr < DATA_START || addr >= MEMORY_WORDS) {
                        stop(cpu, "%s at address %d uses memory word %d, outside data memory (%d-%d).", r->text, r->pc, addr, DATA_START, MEMORY_WORDS - 1);
                        break;
                    }
                    if (r->f.op == OP_LW) {
                        r->loaded = cpu->memory[addr];
                        event(cpu, "MEM: read %d from word %d.", r->loaded, addr);
                    } else {
                        cpu->memory[addr] = r->a;
                        cpu->last_mem_write = addr;
                        event(cpu, "MEM: wrote %d to word %d.", r->a, addr);
                    }
                }
                break;
            case 6: /* WB */
                if (writes_register(r->f.op)) {
                    int32_t value = r->f.op == OP_LW ? r->loaded : r->result;
                    if (r->f.r1 == 0) {
                        event(cpu, "WB: R0 is always 0, so the result %d is dropped.", value);
                    } else {
                        cpu->reg[r->f.r1] = value;
                        cpu->last_reg_write = r->f.r1;
                        event(cpu, "WB: R%d = %d", r->f.r1, value);
                    }
                }
                r->retired = true;
                cpu->retired++;
                break;
            default:
                break;
        }
    }

    /* IF: memory is shared with MEM, which only runs on even cycles, so fetch on odd ones */
    if (c % 2 == 1 && !cpu->stopped && !redirected && cpu->pc < cpu->program_size) {
        if (cpu->row_count >= MAX_ROWS) {
            stop(cpu, "fetched %d instructions; the program probably loops forever.", MAX_ROWS);
        } else {
            Row *r = &cpu->rows[cpu->row_count++];
            memset(r, 0, sizeof *r);
            r->pc = cpu->pc;
            r->word = (uint32_t) cpu->memory[cpu->pc];
            cpu_disassemble(r->word, r->text, sizeof r->text);
            r->fetched = c;
            r->flushed = -1;
            cpu->pc++;
        }
    } else if (c % 2 == 1 && redirected) {
        event(cpu, "IF waits a cycle for the new PC.");
    }
    if (cpu->cycle >= MAX_CYCLES && work_left(cpu)) {
        stop(cpu, "ran for %d cycles; the program probably loops forever.", MAX_CYCLES);
    }
    return true;
}

void cpu_run(CPU *cpu, int max_cycles) {
    while (cpu->cycle < max_cycles && cpu_step(cpu)) { }
}
