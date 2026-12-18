# Pipeline CPU Simulator

A cycle-accurate simulator, in C, of a small 32-bit processor with a seven-cycle pipeline. It assembles a program, then shows what every stage is doing on every clock cycle: which values are forwarded, which instructions a taken branch flushes, and what ends up in the registers and data memory. A GTK 3 dashboard draws the pipeline as it runs and lets you step through one cycle at a time.

It started as the Computer Architecture project (CSEN 601) at the German University in Cairo, Spring 2025.

![The dashboard in cycle 24 of the loop example: the branch has been taken once and its flushed instruction is struck out](docs/pipeline.png)

## Build and run

You need Linux (WSL works) with a C compiler and GTK 3:

```sh
sudo apt install build-essential pkg-config libgtk-3-dev
make
build/cpu-sim
```

The dashboard opens with `programs/loop.asm`. Pick another example from the toolbar, open a file, or edit the program on the left and press **Assemble and load**. **Step** runs one cycle; **Run** plays the rest. The GUI also takes `build/cpu-sim program.asm --run N` to start N cycles in, and `--screenshot out.png`.

`make cli` builds only the command-line runner, which needs nothing but a C compiler:

```sh
build/cpu-sim-cli programs/jump.asm
```

It prints the assembled program, every stage in every cycle with what happened, a pipeline diagram, the registers, the data memory and the totals:

```
Program (4 instructions)
     0  30800001  ADDI R1 R0 1
     1  70000003  J 3
     2  30800063  ADDI R1 R0 99
     3  31040001  ADDI R2 R1 1
...
Cycle 7
  IF     -
  ID     2    ADDI R1 R0 99          (2 of 2)  flushed
  EX     1    J 3                    (2 of 2)
  MEM    -
  WB     0    ADDI R1 R0 1
         WB: R1 = 1
         EX: the jump sends the PC to 3.
         Flushed ADDI R1 R0 99 (address 2).
         IF waits a cycle for the new PC.
...
Pipeline diagram
                          1   2   3   4   5   6   7   8   9   10  11  12  13  14  15
  0  ADDI R1 R0 1         IF  ID1 ID2 EX1 EX2 MEM WB
  1  J 3                          IF  ID1 ID2 EX1 EX2 MEM WB
  2  ADDI R1 R0 99                        IF  ID1 x
  3  ADDI R2 R1 1                                         IF  ID1 ID2 EX1 EX2 MEM WB

15 cycles, 3 instructions completed, 5.00 cycles per instruction, 1 flushed, 0 values forwarded
```

`--quiet` leaves out the cycle-by-cycle part. The exit code is 1 if the program doesn't assemble and 3 if the simulation had to stop (a bad memory address, a jump out of the program, or more than 5000 cycles).

## The processor

### Memory and registers

One memory of 2048 32-bit words holds both instructions (addresses 0 to 1023) and data (1024 to 2047). There are 32 registers; R0 is always 0, and writes to it are dropped.

### Instructions

| Format | Bits |
|---|---|
| R | opcode (4), R1 (5), R2 (5), R3 (5), shift amount (13) |
| I | opcode (4), R1 (5), R2 (5), immediate (18, signed) |
| J | opcode (4), address (28) |

| Opcode | Instruction | Effect |
|---|---|---|
| 0 | `ADD R1 R2 R3` | R1 = R2 + R3 |
| 1 | `SUB R1 R2 R3` | R1 = R2 - R3 |
| 2 | `MULI R1 R2 IMM` | R1 = R2 * IMM |
| 3 | `ADDI R1 R2 IMM` | R1 = R2 + IMM |
| 4 | `BNE R1 R2 IMM` | if R1 != R2, PC = PC + 1 + IMM |
| 5 | `ANDI R1 R2 IMM` | R1 = R2 & IMM |
| 6 | `ORI R1 R2 IMM` | R1 = R2 \| IMM |
| 7 | `J ADDRESS` | PC = PC[31:28] joined with ADDRESS |
| 8 | `SLL R1 R2 SHAMT` | R1 = R2 << SHAMT |
| 9 | `SRL R1 R2 SHAMT` | R1 = R2 >> SHAMT (logical) |
| 10 | `LW R1 R2 IMM` | R1 = MEM[R2 + IMM] |
| 11 | `SW R1 R2 IMM` | MEM[R2 + IMM] = R1 |

The assembler accepts one instruction per line, commas or spaces between operands, comments after `;` or `#`, and labels (`loop:`). `BNE` and `J` can name a label instead of a number; the assembler works out the offset or address. Mistakes are reported with their line number.

### Pipeline

| Stage | Cycles | Work |
|---|---|---|
| IF | 1 | Read the instruction at PC. |
| ID | 2 | Split the word into fields, then read the register file. |
| EX | 2 | Compute the result; a taken branch or a jump changes the PC in the second cycle. |
| MEM | 1 | `LW` and `SW` use data memory. |
| WB | 1 | Write the result to the register file. |

IF and MEM share the one memory, so an instruction is fetched only on odd cycles and MEM happens on even ones. That leaves at most four instructions in flight, and a program of *n* instructions with no taken branches takes 7 + 2(*n* − 1) cycles.

A taken branch or a jump is resolved in the second EX cycle. The instructions fetched after it are flushed (struck out in the dashboard, `x` in the CLI diagram), and fetching starts again at the target on the next odd cycle.

![The jump example in cycle 9: the instruction fetched behind the jump is flushed and fetching resumes at the target](docs/jump.png)

### Forwarding

Data hazards are handled by forwarding, which was the project's bonus task. When an instruction reaches EX, each operand comes from the youngest older instruction that writes that register and hasn't reached write back by the time this one read the register file. That covers ALU results and loaded values, and the register that `SW` stores. The log names every forward: `EX: R5 = 20 forwarded from LW R5 R1 1 at address 6 (the register file still had 0).`

![The memory example after its last cycle: the log shows the loaded value of R5 forwarded to the ADD behind it](docs/finished.png)

## Changes from the course version

The original submission is kept in the [first commit](https://github.com/abdelrahmananbar/pipeline-cpu-simulator/tree/d4693f7). This version is a rewrite:

- The original read its program from a hard-coded `abooz.txt`. The new assembler takes any file, supports labels and comments, and reports errors by line.
- Forwarding in the original only came from the instruction at the previous address, only into the second and third register fields (and into the first for `SW`), and never from a load. After a taken branch the previous address isn't the previous instruction. Forwarding now follows pipeline order, covers every operand and includes loads.
- Decoding the instruction at address 0 read the entry before the start of the decoded-instruction array.
- Debug output (`Regs`, `lamda ALU`) is gone. Bad memory addresses, jumps out of the program and programs that never stop are reported instead of reading past the end of memory or running forever.
- The simulator (`src/cpu.c`) is plain C with no printing or GTK in it. It reports what happens through a callback, and the dashboard, the command-line runner and the tests all use it.
- The GTK dashboard is new.

## Tests

```sh
make test
```

The tests cover encoding and decoding every format, assembler errors and labels, the 7 + 2(n − 1) cycle count for 1 to 12 instructions, stage timing, every ALU instruction with forwarding, logical right shifts, R0, loads and stores, forwarding into a store, a loop with taken branches, a jump, a branch that isn't taken, bad memory addresses, a branch out of the program, and an infinite loop being cut off. GitHub Actions builds everything with warnings as errors, runs the tests under AddressSanitizer and UndefinedBehaviorSanitizer, and runs every example program.

## Layout

```
src/cpu.h, src/cpu.c   assembler and pipeline simulator
src/cli.c              command-line runner
src/gui.c, gui.css     GTK 3 dashboard
tests/test_cpu.c       simulator tests
programs/              example programs
```
