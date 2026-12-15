#ifndef TCW_CPU_H
#define TCW_CPU_H

#include "memory.h"
#include <stdint.h>

enum tcw_cpu_register {
    TCW_EAX, TCW_ECX, TCW_EDX, TCW_EBX,
    TCW_ESP, TCW_EBP, TCW_ESI, TCW_EDI,
    TCW_CPU_REGISTER_COUNT
};

enum {
    TCW_CPU_OK = 0,
    TCW_CPU_HALTED = 1,
    TCW_CPU_STEP_LIMIT = 2,
    TCW_CPU_SYSCALL = 3,
    TCW_CPU_E_ARGUMENT = -1,
    TCW_CPU_E_MEMORY = -2,
    TCW_CPU_E_OPCODE = -3,
    TCW_CPU_E_DIVIDE = -4
};

#define TCW_EFLAGS_CF 0x00000001u
#define TCW_EFLAGS_PF 0x00000004u
#define TCW_EFLAGS_ZF 0x00000040u
#define TCW_EFLAGS_SF 0x00000080u
#define TCW_EFLAGS_OF 0x00000800u
#define TCW_EFLAGS_DF 0x00000400u

struct tcw_cpu {
    uint32_t registers[TCW_CPU_REGISTER_COUNT];
    uint32_t eip;
    uint32_t eflags;
    int halted;
};

/* Initializes a 32-bit guest CPU. EFLAGS bit 1 is always set. */
void tcw_cpu_init(struct tcw_cpu *cpu, uint32_t entry);

/* Supports a 32-bit integer subset: register/memory MOV (byte and dword),
 * byte-immediate MOV, moffs MOV, MOVZX/MOVSX, XCHG, BSWAP, multi-byte NOP,
 * PUSH/POP, PUSHA/POPA, PUSHFD/POPFD, immediate PUSH, CWDE/CDQ, LEA,
 * stack operations, direct/indirect calls and jumps, LOOP/JECXZ, repeated
 * MOVS/STOS/LODS/CMPS/SCAS, DF and carry-flag control, arithmetic and logical
 * operations, immediate groups 69/6B/81/83, F7 TEST/MUL/IMUL/DIV/IDIV,
 * signed IMUL, 32-bit shifts, short/near Jcc, and SETcc. int 0x80 advances
 * EIP and returns SYSCALL. */
int tcw_cpu_step(struct tcw_cpu *cpu, struct tcw_memory *memory);

/* Runs at most max_steps instructions; returns HALTED, STEP_LIMIT, or an error. */
int tcw_cpu_run(struct tcw_cpu *cpu, struct tcw_memory *memory,
                uint64_t max_steps);

const char *tcw_cpu_error(int error);

#endif
