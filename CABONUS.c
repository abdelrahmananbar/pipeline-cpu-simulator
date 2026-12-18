#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define MAX_STRINGS 2048
#define MAX_LENGTH 33

char memory[MAX_STRINGS][MAX_LENGTH];
int32_t memoryNew[2048] = {0};
int counter_of_instructions = 0;
int pc_compile = 0;

int pc = 0;

char myString[100];
char instruct[5][10];
char opcodeCompile[5];
int global_clock_cycle = 1;
char RSC[6];
char RtC[6];
char RdC[6];
char compileCode[33];
char Imm[19];
char ShaMtCompile[14];
char AddressCompile[29];
int currinstructionDecimalSigned;
int z=-1;
int flag=0;
int destReg=-1;
int counter=0;
typedef struct {
    uint8_t opcode;        // 4 bits
    uint8_t rs;            // 5 bits
    uint8_t rt;            // 5 bits
    uint8_t rd;            // 5 bits
    uint16_t shamt;        // 13 bits
    int32_t immediate;     // 18 bits (signed!)
    uint32_t address;      // 28 bits
    uint32_t register1;
    uint32_t register2;
    uint32_t register3;
    uint32_t ALU;
    uint32_t PC_INST;
    uint32_t MemoryOP;
} Instruction;
Instruction DecodedIns[1024];
int16_t pipeline_ID1[1024];
int16_t pipeline_ID2[1024];
int16_t pipeline_EX1[1024];
int16_t pipeline_EX2[1024];
int16_t pipeline_MEM[1024];
int16_t pipeline_WB[1024];

int pipeline_ID1_size = 0;
int pipeline_ID2_size = 0;
int pipeline_EX1_size = 0;
int pipeline_EX2_size = 0;
int pipeline_MEM_size = 0;
int pipeline_WB_size = 0;

void appendToDecode(int alpha) {
    pipeline_ID1[pipeline_ID1_size] = alpha;
    pipeline_ID1_size++;
}
void appendToDecode2(int alpha) {
    pipeline_ID2[pipeline_ID2_size] = alpha;
    pipeline_ID2_size++;
}
void appendToExecute(int alpha) {
    pipeline_EX1[pipeline_EX1_size] = alpha;
    pipeline_EX1_size++;
}
void appendToExecute2(int alpha) {
    pipeline_EX2[pipeline_EX2_size] = alpha;
    pipeline_EX2_size++;
}
void appendToMem(int alpha) {
    pipeline_MEM[pipeline_MEM_size] = alpha;
    pipeline_MEM_size++;
}
void appendToWB(int alpha) {
    pipeline_WB[pipeline_WB_size] = alpha;
    pipeline_WB_size++;
}
// void appendfromRightDecode(pcID2){
//     for(int i=0;i<31;i++){
        
//     }
// }
int shiftToDecode() {
    if (pipeline_ID1_size == 0) return -1;
    int ahmed = pipeline_ID1[0];
    for (int i = 0; i < pipeline_ID1_size - 1; i++) {
        pipeline_ID1[i] = pipeline_ID1[i + 1];
    }
    pipeline_ID1_size--;
    return ahmed;
}
int shiftToDecode2() {
    if (pipeline_ID2_size == 0) return -1;
    int ahmed = pipeline_ID2[0];
    for (int i = 0; i < pipeline_ID2_size - 1; i++) {
        pipeline_ID2[i] = pipeline_ID2[i + 1];
    }
    pipeline_ID2_size--;
    return ahmed;
}
int shiftToExecute() {
    if (pipeline_EX1_size == 0) return -1;
    int ahmed = pipeline_EX1[0];
    for (int i = 0; i < pipeline_EX1_size - 1; i++) {
        pipeline_EX1[i] = pipeline_EX1[i + 1];
    }
    pipeline_EX1_size--;
    return ahmed;
}
int shiftToExecute2() {
    if (pipeline_EX2_size == 0) return -1;
    int ahmed = pipeline_EX2[0];
    for (int i = 0; i < pipeline_EX2_size - 1; i++) {
        pipeline_EX2[i] = pipeline_EX2[i + 1];
    }
    pipeline_EX2_size--;
    return ahmed;
}
int shiftToMEM() {
    if (pipeline_MEM_size == 0) return -1;
    int ahmed = pipeline_MEM[0];
    for (int i = 0; i < pipeline_MEM_size - 1; i++) {
        pipeline_MEM[i] = pipeline_MEM[i + 1];
    }
    pipeline_MEM_size--;
    return ahmed;
}
int shiftToWB() {
    if (pipeline_WB_size == 0) return -1;
    int ahmed = pipeline_WB[0];
    for (int i = 0; i < pipeline_WB_size - 1; i++) {
        pipeline_WB[i] = pipeline_WB[i + 1];
    }
    pipeline_WB_size--;
    return ahmed;
}
int32_t REG[32] = {0};

// Helper function to get instruction mnemonic from opcode
const char* getMnemonic(uint8_t opcode) {
    switch (opcode) {
        case 0b0000: return "ADD";
        case 0b0001: return "SUB";
        case 0b0010: return "MULI";
        case 0b0011: return "ADDI";
        case 0b0100: return "BNE";
        case 0b0101: return "ANDI";
        case 0b0110: return "ORI";
        case 0b0111: return "J";
        case 0b1000: return "SLL";
        case 0b1001: return "SRL";
        case 0b1010: return "LW";
        case 0b1011: return "SW";
        default: return "UNKNOWN";
    }
}

void helper() {
    int total = 0;
    for (int i = 0; i < 32; i++) {
        total = total << 1;
        if (compileCode[i] == '1') {
            total += 1;
        }
    }
    memoryNew[pc_compile] = total;
}

void fetch() {
    if (pc < 0 || pc >= pc_compile) {
        printf("IF: Idle\n");
        return;
    }
    // Decode opcode for printing
    int32_t instruction = memoryNew[pc];
    uint8_t opcode = (instruction >> 28) & 0b1111;
    const char* mnemonic = getMnemonic(opcode);
    printf("IF: Fetched instruction %s at PC %d\n", mnemonic, pc);
    appendToDecode(pc);
    pc++;
}

void decode(int pc) {
    if (pc < 0) {
        printf("ID1: Idle\n");
        printf("ID2: Idle\n");
    
    }
    int32_t instruction = memoryNew[pc];
    uint8_t opcode = (instruction >> 28) & 0b1111;
    uint8_t rs = (instruction >> 23) & 0b11111;
    uint8_t rt = (instruction >> 18) & 0b11111;
    uint8_t rd = (instruction >> 13) & 0b11111;
    uint16_t shamt = instruction & 0b1111111111111;
    int32_t imm = (instruction & 0x3FFFF) | ((instruction & 0x20000) ? 0xFFFC0000 : 0);
    uint32_t address = instruction & 0xFFFFFFF;
    uint32_t register1 = REG[rs];
    uint32_t register2 = REG[rt];
    uint32_t register3 = REG[rd];
    uint32_t peq = pc;
    Instruction lambda=DecodedIns[pc-1];
    printf("Regs %d",destReg);
    if(destReg!=0){
    if (((destReg == rd) || (destReg == rt)) && (lambda.opcode != 4 && lambda.opcode != 7 &&lambda.opcode != 10 && lambda.opcode!=11)){
       if(destReg==rd){
         
         uint32_t Calclus=lambda.ALU;
         
          register3= Calclus;
       }
       else{
        Instruction lambda=DecodedIns[pc-1];
         uint32_t Calclus=lambda.ALU;
          register2 = Calclus;
       }
    }
    printf(" lamda ALU %d \n",lambda.ALU);
     printf(" rs %d \n",rs);
    if((destReg==rs)&&(opcode==11)){
        printf("lamda %d",lambda.ALU);
        register1=lambda.ALU;
    }
}
    destReg=rs;
    Instruction inst = {opcode, rs, rt, rd, shamt, imm, address, register1, register2, register3, 0, peq, 0};
    DecodedIns[pc] = inst;

    // Print ID1 with instruction and parameters
    const char* mnemonic = getMnemonic(opcode);
    printf("ID2: PC %d, Instruction: %s\n", pc, mnemonic);
    // printf("ID2: PC %d, Opcode: %d, ", pc, opcode);
    if (opcode <= 0b0001 || opcode == 0b1000 || opcode == 0b1001) {
        printf("rs=R%d=%d, rt=R%d=%d, rd=R%d=%d, shamt=%d\n",
               rs, register1, rt, register2, rd, register3, shamt);
    } else if (opcode <= 0b0110 || opcode == 0b1010 || opcode == 0b1011) {
        printf("rs=R%d=%d, rt=R%d=%d, imm=%d\n",
               rs, register1, rt, register2, imm);
    } else if (opcode == 0b0111) {
        printf("address=%d\n", address);
    }
  
}

void execute(int pc) {
    if (pc < 0) {
        printf("EX1: Idle\n");
        printf("EX2: Idle\n");
        return;
    }
    Instruction *inst = &DecodedIns[pc];
    // Print EX1 with instruction
    const char* mnemonic = getMnemonic(inst->opcode);
    printf("EX1: PC %d, Instruction: %s\n", pc, mnemonic);
    // Print EX2 with inputs and outputs
    // printf("EX2: PC %d, Inputs: ", pc);
    if (inst->opcode <= 0b0001 || inst->opcode == 0b1000 || inst->opcode == 0b1001) {
        printf("R%d=%d, R%d=%d, shamt=%d, ", inst->rt, inst->register2, inst->rd, inst->register3, inst->shamt);
    } else if (inst->opcode <= 0b0110 || inst->opcode == 0b1010 || inst->opcode == 0b1011) {
        printf("R%d=%d, imm=%d, ", inst->rt, inst->register2, inst->immediate);
    } else if (inst->opcode == 0b0111) {
        printf("address=%d, ", inst->address);
    }
    switch (inst->opcode) {
        case 0b0000: // ADD
            inst->ALU = inst->register2 + inst->register3;
            break;
        case 0b0001: // SUB
            inst->ALU = inst->register2 - inst->register3;
            break;
        case 0b0010: // MULI
            inst->ALU = inst->register2 * inst->immediate;
            break;
        case 0b0011: // ADDI
            inst->ALU = inst->register2 + inst->immediate;
            break;
        case 0b0100: // BNE
            if (inst->register1 != inst->register2) {
                inst->ALU = inst->PC_INST + 1 + inst->immediate;
            } else {
                inst->ALU = inst->PC_INST + 1;
            }
            break;
        case 0b0101: // ANDI
            inst->ALU = inst->register2 & inst->immediate;
            break;
        case 0b0110: // ORI
            inst->ALU = inst->register2 | inst->immediate;
            break;
        case 0b0111: // JUMP
            inst->ALU = inst->address;
            break;
        case 0b1000: // SLL
            inst->ALU = inst->register2 << inst->shamt;
            break;
        case 0b1001: // SRL
            inst->ALU = inst->register2 >> inst->shamt;
            break;
        case 0b1010: // LW
            inst->ALU = inst->register2 + inst->immediate;
            break;
        case 0b1011: // SW
            inst->ALU = inst->register2 + inst->immediate;
            break;
        default:
            printf("Unknown opcode %d at PC %d\n", inst->opcode, pc);
            break;
    }
    printf("Output: ALU=%d\n", inst->ALU);
}

void WBFeature(int pc) {
    if (pc < 0) {
        printf("WB: Idle\n");
        return;
    }
    Instruction *inst = &DecodedIns[pc];
    const char* mnemonic = getMnemonic(inst->opcode);
    printf("WB: PC %d, Instruction: %s, ", pc, mnemonic);
    switch (inst->opcode) {
        case 0b0000: // ADD
        case 0b0001: // SUB
        case 0b0010: // MULI
        case 0b0011: // ADDI
        case 0b0101: // ANDI
        case 0b0110: // ORI
        case 0b1000: // SLL
        case 0b1001: // SRL:
            if (inst->rs != 0) {
                REG[inst->rs] = inst->ALU;
                printf("R%d updated to %d\n", inst->rs, inst->ALU);
            } else {
                printf("R0 targeted, value remains 0\n");
            }
            break;
        case 0b1010: // LW
            if (inst->rs != 0) {
                REG[inst->rs] = inst->MemoryOP;
                printf("R%d updated to %d\n", inst->rs, inst->MemoryOP);
            } else {
                printf("R0 targeted, value remains 0\n");
            }
            break;
        default:
            printf("No register write\n");
            break;
    }
}

void READeature(int pc) {
    if (pc < 0) {
        printf("MEM: Idle\n");
        return;
    }
    Instruction *inst = &DecodedIns[pc];
    const char* mnemonic = getMnemonic(inst->opcode);
    printf("MEM: PC %d, Instruction: %s, ", pc, mnemonic);
    if (inst->opcode == 0b1010) { // LW
        if (inst->ALU >= 1024 && inst->ALU < 2048) {
            inst->MemoryOP = memoryNew[inst->ALU];
            printf("LW from MEM[%d]=%d\n", inst->ALU, inst->MemoryOP);
        } else {
            printf("Invalid LW address %d\n", inst->ALU);
        }
    } else if (inst->opcode == 0b1011) { // SW
        if (inst->ALU >= 1024 && inst->ALU < 2048) {
            memoryNew[inst->ALU] = inst->register1;
            printf("SW R%d=%d to MEM[%d]\n", inst->rs, inst->register1, inst->ALU);
        } else {
            printf("Invalid SW address %d\n", inst->ALU);
        }
    } else {
        printf("No memory operation\n");
    }
}

void updateRegCompile(char *OPO, int zoko) {
    int regNum = atoi(OPO + 1);
    int temper[5] = {0};
    if (regNum >= 16) {
        temper[0] = 1;
        regNum -= 16;
    }
    if (regNum >= 8) {
        temper[1] = 1;
        regNum -= 8;
    }
    if (regNum >= 4) {
        temper[2] = 1;
        regNum -= 4;
    }
    if (regNum >= 2) {
        temper[3] = 1;
        regNum -= 2;
    }
    if (regNum >= 1) {
        temper[4] = 1;
        regNum -= 1;
    }

    char newRegisterInterpert[6];
    for (int i = 0; i < 5; i++) {
        newRegisterInterpert[i] = temper[i] + '0';
    }
    newRegisterInterpert[5] = '\0';

    if (zoko == 0) strcpy(RSC, newRegisterInterpert);
    else if (zoko == 1) strcpy(RtC, newRegisterInterpert);
    else strcpy(RdC, newRegisterInterpert);
}

void updateShifty(char* OPO) {
    int num = atoi(OPO);
    char binary[14];
    for (int i = 12; i >= 0; i--) {
        binary[i] = (num % 2) + '0';
        num /= 2;
    }
    binary[13] = '\0';
    strcpy(ShaMtCompile, binary);
}

void updateImmediate(char* OPO) {
    int num = atoi(OPO);
    char binary[19];

    if (num >= 0) {
        for (int i = 17; i >= 0; i--) {
            binary[i] = (num % 2) + '0';
            num /= 2;
        }
    } else {
        num = -num;
        for (int i = 17; i >= 0; i--) {
            binary[i] = (num % 2) + '0';
            num /= 2;
        }
        for (int i = 0; i < 18; i++) {
            binary[i] = (binary[i] == '0') ? '1' : '0';
        }
        for (int i = 17; i >= 0; i--) {
            if (binary[i] == '0') {
                binary[i] = '1';
                break;
            } else {
                binary[i] = '0';
            }
        }
    }

    binary[18] = '\0';
    strcpy(Imm, binary);
}

void updateADdress(char* OPO) {
    int num = atoi(OPO);
    char binary[29];
    for (int i = 27; i >= 0; i--) {
        binary[i] = (num % 2) + '0';
        num /= 2;
    }
    binary[28] = '\0';
    strcpy(AddressCompile, binary);
}

void interpert_helper_otherfields() {
    compileCode[0] = '\0';
    if (strcmp(opcodeCompile, "0000") == 0 || strcmp(opcodeCompile, "0001") == 0) {
        updateRegCompile(instruct[1], 0);
        updateRegCompile(instruct[2], 1);
        updateRegCompile(instruct[3], 2);
        snprintf(compileCode, sizeof(compileCode), "%s%s%s%s0000000000000", opcodeCompile, RSC, RtC, RdC);
        strcpy(memory[pc_compile], compileCode);
        helper();
        pc_compile++;
    } else if (
        strcmp(opcodeCompile, "0010") == 0 || strcmp(opcodeCompile, "0011") == 0 ||
        strcmp(opcodeCompile, "0100") == 0 || strcmp(opcodeCompile, "0101") == 0 ||
        strcmp(opcodeCompile, "0110") == 0 || strcmp(opcodeCompile, "1010") == 0 ||
        strcmp(opcodeCompile, "1011") == 0) {
        updateRegCompile(instruct[1], 0);
        updateRegCompile(instruct[2], 1);
        updateImmediate(instruct[3]);
        snprintf(compileCode, sizeof(compileCode), "%s%s%s%s", opcodeCompile, RSC, RtC, Imm);
        strcpy(memory[pc_compile], compileCode);
        helper();
        pc_compile++;
    } else if (strcmp(opcodeCompile, "1000") == 0 || strcmp(opcodeCompile, "1001") == 0) {
        updateRegCompile(instruct[1], 0);
        updateRegCompile(instruct[2], 1);
        updateShifty(instruct[3]);
        snprintf(compileCode, sizeof(compileCode), "%s%s%s00000%s", opcodeCompile, RSC, RtC, ShaMtCompile);
        strcpy(memory[pc_compile], compileCode);
        helper();
        pc_compile++;
    } else if (strcmp(opcodeCompile, "0111") == 0) {
        updateADdress(instruct[1]);
        snprintf(compileCode, sizeof(compileCode), "%s%s", opcodeCompile, AddressCompile);
        strcpy(memory[pc_compile], compileCode);
        helper();
        pc_compile++;
    } else {
        snprintf(compileCode, sizeof(compileCode), "INVALID INSTRUCTION");
        strcpy(memory[pc_compile], compileCode);
        pc_compile++;
    }
}

void interpret_helper_opcode() {
    if (strcmp(instruct[0], "ADD") == 0)
        strcpy(opcodeCompile, "0000");
    else if (strcmp(instruct[0], "SUB") == 0)
        strcpy(opcodeCompile, "0001");
    else if (strcmp(instruct[0], "MULI") == 0)
        strcpy(opcodeCompile, "0010");
    else if (strcmp(instruct[0], "ADDI") == 0)
        strcpy(opcodeCompile, "0011");
    else if (strcmp(instruct[0], "BNE") == 0)
        strcpy(opcodeCompile, "0100");
    else if (strcmp(instruct[0], "ANDI") == 0)
        strcpy(opcodeCompile, "0101");
    else if (strcmp(instruct[0], "ORI") == 0)
        strcpy(opcodeCompile, "0110");
    else if (strcmp(instruct[0], "J") == 0)
        strcpy(opcodeCompile, "0111");
    else if (strcmp(instruct[0], "SLL") == 0)
        strcpy(opcodeCompile, "1000");
    else if (strcmp(instruct[0], "SRL") == 0)
        strcpy(opcodeCompile, "1001");
    else if (strcmp(instruct[0], "LW") == 0)
        strcpy(opcodeCompile, "1010");
    else if (strcmp(instruct[0], "SW") == 0)
        strcpy(opcodeCompile, "1011");
    else
        strcpy(opcodeCompile, "0000");

    interpert_helper_otherfields();
}

void interpret_instruction(char *instruction) {
    char buffer[100];
    strncpy(buffer, instruction, sizeof(buffer));
    buffer[sizeof(buffer) - 1] = '\0';

    int k = 0;
    char *token = strtok(buffer, " ,\n");
    while (token != NULL && k < 5) {
        strcpy(instruct[k++], token);
        token = strtok(NULL, " ,\n");
    }

    interpret_helper_opcode();
}

void compiler(const char* filename) {
    FILE *fptr = fopen(filename, "r");
    if (fptr == NULL) {
        perror("Error opening file");
        return;
    }

    while (fgets(myString, sizeof(myString), fptr)) {
        if (strlen(myString) > 1) {
            interpret_instruction(myString);
        }
    }

    fclose(fptr);
}

void flush_pipeline() {
    pipeline_ID1_size = 0;
    pipeline_ID2_size = 0;
    pipeline_EX1_size = 0;
}

void simulate_pipeline() {
    int pipelineFlushed = 0;
    while (pc < pc_compile || pipeline_ID1_size > 0 || pipeline_ID2_size > 0 ||
           pipeline_EX1_size > 0 || pipeline_EX2_size > 0 || pipeline_MEM_size > 0 ||
           pipeline_WB_size > 0) {
        printf("\n========== Clock Cycle %d ==========\n", global_clock_cycle);

        // WB
        if (pipeline_WB_size > 0) {
            int pcWB = shiftToWB();
            WBFeature(pcWB);
        } else {
            printf("WB: Idle\n");
        }

        // MEM
        if (pipeline_MEM_size > 0) {
            int pcMEM = shiftToMEM();
            READeature(pcMEM);
            appendToWB(pcMEM);
        } else {
            printf("MEM: Idle\n");
        }

        // EX2
        if (pipeline_EX2_size > 0) {
            int pcEX2 = shiftToExecute2();
            
             Instruction *inst = &DecodedIns[pcEX2];
            if (inst->opcode == 0b0100 && inst->register1 != inst->register2) { // BNE taken
                pc = inst->ALU;
                flush_pipeline();
                pipelineFlushed = 1;
                printf("BRANCH TAKEN: Flushed IF, ID1, ID2, EX1, PC updated to %d\n", pc);
            } else if (inst->opcode == 0b0111) { // JUMP
                pc = inst->ALU;
                flush_pipeline();
                pipelineFlushed = 1;
                printf("JUMP: Flushed IF, ID1, ID2, EX1, PC updated to %d\n", pc);
            }
            appendToMem(pcEX2);
            printf("EX2: PC %d\n", pcEX2);
        } else {
            printf("EX2: Idle\n");
        }

        // EX1
        if (pipeline_EX1_size > 0) {
            int pcEX1 = shiftToExecute();
            execute(pcEX1);
            appendToExecute2(pcEX1);
            printf("EX1: PC %d\n", pcEX1);
        } else {
            printf("EX1: Idle\n");
        }
        // ID2
        if (pipeline_ID2_size > 0) {
            int pcID2 = shiftToDecode2();
            decode(pcID2);
           
            appendToExecute(pcID2);
            
        } else {
            printf("ID2: Idle\n");
        }


        // ID1
        if (pipeline_ID1_size > 0) {
            int pcID1 = shiftToDecode();
            appendToDecode2(pcID1);
            printf("ID1: PC %d\n", pcID1);
        } else {
            printf("ID1: Idle\n");
        }

        
        // IF: Only fetch on odd cycles if MEM is not used and not flushed
        if (global_clock_cycle % 2 == 1 && !pipelineFlushed) {
            fetch();
        } else {
            printf("IF: Idle\n");
        }

        pipelineFlushed = 0;
        global_clock_cycle++;
    }

    // Final output
    printf("\n===== FINAL REGISTERS =====\n");
    for (int i = 0; i < 32; i++) {
        printf("R%d = %d\n", i, REG[i]);
    }
    printf("PC = %d\n", pc);
    printf("\n===== FINAL MEMORY =====\n");
    for (int i = 0; i < 2048; i++) {
        if (memoryNew[i] != 0) {
            printf("MEM[%d] = %d\n", i, memoryNew[i]);
        }
    }
}

int main() {
    compiler("abooz.txt");
    simulate_pipeline();
    return 0;
}