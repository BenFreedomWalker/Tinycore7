#include "cpu.h"

#include <stddef.h>

#define FLAG_ARITH (TCW_EFLAGS_CF | TCW_EFLAGS_ZF | TCW_EFLAGS_SF | TCW_EFLAGS_OF)

static int fetch8(const struct tcw_memory *m, uint32_t *ip, uint8_t *v)
{
    if (tcw_memory_fetch(m, *ip, v, 1) != TCW_MEMORY_OK)
        return TCW_CPU_E_MEMORY;
    *ip += 1u;
    return TCW_CPU_OK;
}

static int fetch32(const struct tcw_memory *m, uint32_t *ip, uint32_t *v)
{
    uint8_t b[4];
    unsigned i;
    for (i = 0; i < 4; ++i) {
        if (fetch8(m, ip, &b[i]) != TCW_CPU_OK)
            return TCW_CPU_E_MEMORY;
    }
    *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
         ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return TCW_CPU_OK;
}

static void set_sz(struct tcw_cpu *c, uint32_t value)
{
    c->eflags &= ~(TCW_EFLAGS_ZF | TCW_EFLAGS_SF);
    if (value == 0) c->eflags |= TCW_EFLAGS_ZF;
    if (value & 0x80000000u) c->eflags |= TCW_EFLAGS_SF;
}

static void add32(struct tcw_cpu *c, uint32_t a, uint32_t b)
{
    uint64_t wide = (uint64_t)a + (uint64_t)b;
    uint32_t r = (uint32_t)wide;
    c->eflags &= ~FLAG_ARITH;
    if (wide >> 32) c->eflags |= TCW_EFLAGS_CF;
    if ((~(a ^ b) & (a ^ r)) & 0x80000000u) c->eflags |= TCW_EFLAGS_OF;
    set_sz(c, r);
}

static void sub32(struct tcw_cpu *c, uint32_t a, uint32_t b)
{
    uint32_t r = a - b;
    c->eflags &= ~FLAG_ARITH;
    if (a < b) c->eflags |= TCW_EFLAGS_CF;
    if (((a ^ b) & (a ^ r)) & 0x80000000u) c->eflags |= TCW_EFLAGS_OF;
    set_sz(c, r);
}

void tcw_cpu_init(struct tcw_cpu *cpu, uint32_t entry)
{
    if (!cpu) return;
    *cpu = (struct tcw_cpu){0};
    cpu->eip = entry;
    cpu->eflags = 0x2u;
}

int tcw_cpu_step(struct tcw_cpu *cpu, const struct tcw_memory *memory)
{
    uint32_t ip, imm, old, result;
    uint8_t op, rel;
    int rc;
    if (!cpu || !memory) return TCW_CPU_E_ARGUMENT;
    if (cpu->halted) return TCW_CPU_HALTED;

    ip = cpu->eip;
    rc = fetch8(memory, &ip, &op);
    if (rc != TCW_CPU_OK) return rc;

    if (op >= 0xB8 && op <= 0xBF) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        cpu->registers[op - 0xB8] = imm;
    } else if (op == 0x90) {
        /* NOP */
    } else if (op == 0xF4) {
        cpu->eip = ip;
        cpu->halted = 1;
        return TCW_CPU_HALTED;
    } else if (op == 0x05 || op == 0x2D || op == 0x35 || op == 0x3D) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        old = cpu->registers[TCW_EAX];
        if (op == 0x05) {
            add32(cpu, old, imm);
            cpu->registers[TCW_EAX] = old + imm;
        } else if (op == 0x2D) {
            sub32(cpu, old, imm);
            cpu->registers[TCW_EAX] = old - imm;
        } else if (op == 0x35) {
            result = old ^ imm;
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
            cpu->registers[TCW_EAX] = result;
        } else {
            sub32(cpu, old, imm);
        }
    } else if (op >= 0x40 && op <= 0x47) {
        unsigned r = op - 0x40;
        old = cpu->registers[r];
        result = old + 1u;
        {
            uint32_t carry = cpu->eflags & TCW_EFLAGS_CF;
            add32(cpu, old, 1u);
            cpu->eflags = (cpu->eflags & ~TCW_EFLAGS_CF) | carry;
        }
        cpu->registers[r] = result;
    } else if (op >= 0x48 && op <= 0x4F) {
        unsigned r = op - 0x48;
        old = cpu->registers[r];
        result = old - 1u;
        {
            uint32_t carry = cpu->eflags & TCW_EFLAGS_CF;
            sub32(cpu, old, 1u);
            cpu->eflags = (cpu->eflags & ~TCW_EFLAGS_CF) | carry;
        }
        cpu->registers[r] = result;
    } else if (op == 0xEB || op == 0x74 || op == 0x75) {
        rc = fetch8(memory, &ip, &rel);
        if (rc != TCW_CPU_OK) return rc;
        if (op == 0xEB ||
            (op == 0x74 && (cpu->eflags & TCW_EFLAGS_ZF)) ||
            (op == 0x75 && !(cpu->eflags & TCW_EFLAGS_ZF))) {
            ip = (uint32_t)(ip + (int32_t)(int8_t)rel);
        }
    } else if (op == 0xE9) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        ip = (uint32_t)(ip + (int32_t)imm);
    } else {
        return TCW_CPU_E_OPCODE;
    }

    cpu->eip = ip;
    return TCW_CPU_OK;
}

int tcw_cpu_run(struct tcw_cpu *cpu, const struct tcw_memory *memory,
                uint64_t max_steps)
{
    uint64_t i;
    int rc;
    if (!cpu || !memory) return TCW_CPU_E_ARGUMENT;
    for (i = 0; i < max_steps; ++i) {
        rc = tcw_cpu_step(cpu, memory);
        if (rc != TCW_CPU_OK) return rc;
    }
    return cpu->halted ? TCW_CPU_HALTED : TCW_CPU_STEP_LIMIT;
}

const char *tcw_cpu_error(int error)
{
    switch (error) {
    case TCW_CPU_OK: return "success";
    case TCW_CPU_HALTED: return "guest halted";
    case TCW_CPU_STEP_LIMIT: return "instruction limit reached";
    case TCW_CPU_E_ARGUMENT: return "invalid argument";
    case TCW_CPU_E_MEMORY: return "guest instruction fetch failed";
    case TCW_CPU_E_OPCODE: return "unsupported opcode";
    default: return "unknown CPU error";
    }
}
