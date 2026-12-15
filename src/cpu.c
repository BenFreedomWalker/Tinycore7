#include "cpu.h"

#define FLAG_ARITH (TCW_EFLAGS_CF | TCW_EFLAGS_ZF | TCW_EFLAGS_SF | TCW_EFLAGS_OF)

struct operand {
    unsigned is_register;
    unsigned reg;
    uint32_t address;
};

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
    for (i = 0; i < 4; ++i)
        if (fetch8(m, ip, &b[i]) != TCW_CPU_OK) return TCW_CPU_E_MEMORY;
    *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
         ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return TCW_CPU_OK;
}

static int decode_rm(struct tcw_cpu *c, const struct tcw_memory *m,
                     uint32_t *ip, uint8_t modrm, struct operand *out)
{
    unsigned mod = modrm >> 6;
    unsigned rm = modrm & 7u;
    uint32_t base = 0, index = 0, disp = 0;
    uint8_t sib;
    int rc;
    if (mod == 3) {
        out->is_register = 1;
        out->reg = rm;
        out->address = 0;
        return TCW_CPU_OK;
    }
    out->is_register = 0;
    if (rm == 4) {
        rc = fetch8(m, ip, &sib);
        if (rc != TCW_CPU_OK) return rc;
        {
            unsigned scale = sib >> 6;
            unsigned idx = (sib >> 3) & 7u;
            unsigned b = sib & 7u;
            if (idx != 4) index = c->registers[idx] << scale;
            if (mod == 0 && b == 5) {
                rc = fetch32(m, ip, &base);
                if (rc != TCW_CPU_OK) return rc;
            } else base = c->registers[b];
        }
    } else if (mod == 0 && rm == 5) {
        rc = fetch32(m, ip, &base);
        if (rc != TCW_CPU_OK) return rc;
    } else {
        base = c->registers[rm];
    }
    if (mod == 1) {
        uint8_t d;
        rc = fetch8(m, ip, &d);
        if (rc != TCW_CPU_OK) return rc;
        disp = (uint32_t)(int32_t)(int8_t)d;
    } else if (mod == 2) {
        rc = fetch32(m, ip, &disp);
        if (rc != TCW_CPU_OK) return rc;
    }
    out->address = base + index + disp;
    return TCW_CPU_OK;
}

static int read_operand(const struct tcw_cpu *c, const struct tcw_memory *m,
                        const struct operand *o, uint32_t *v)
{
    if (o->is_register) { *v = c->registers[o->reg]; return TCW_CPU_OK; }
    return tcw_memory_read(m, o->address, v, 4) == TCW_MEMORY_OK ?
           TCW_CPU_OK : TCW_CPU_E_MEMORY;
}

static int write_operand(struct tcw_cpu *c, struct tcw_memory *m,
                         const struct operand *o, uint32_t v)
{
    if (o->is_register) { c->registers[o->reg] = v; return TCW_CPU_OK; }
    return tcw_memory_write(m, o->address, &v, 4) == TCW_MEMORY_OK ?
           TCW_CPU_OK : TCW_CPU_E_MEMORY;
}

static int read_byte_operand(const struct tcw_cpu *c,
                             const struct tcw_memory *m,
                             const struct operand *o, uint8_t *v)
{
    if (o->is_register) {
        unsigned reg = o->reg;
        unsigned shift = 0;
        if (reg >= 4) { reg -= 4; shift = 8; }
        *v = (uint8_t)(c->registers[reg] >> shift);
        return TCW_CPU_OK;
    }
    return tcw_memory_read(m, o->address, v, 1) == TCW_MEMORY_OK ?
           TCW_CPU_OK : TCW_CPU_E_MEMORY;
}

static int write_byte_operand(struct tcw_cpu *c, struct tcw_memory *m,
                              const struct operand *o, uint8_t v)
{
    if (o->is_register) {
        unsigned reg = o->reg;
        unsigned shift = 0;
        if (reg >= 4) { reg -= 4; shift = 8; }
        c->registers[reg] =
            (c->registers[reg] & ~(0xFFu << shift)) |
            ((uint32_t)v << shift);
        return TCW_CPU_OK;
    }
    return tcw_memory_write(m, o->address, &v, 1) == TCW_MEMORY_OK ?
           TCW_CPU_OK : TCW_CPU_E_MEMORY;
}

static int read_byte_operand(const struct tcw_cpu *c,
                             const struct tcw_memory *m,
                             const struct operand *o, uint8_t *v)
{
    if (o->is_register) {
        unsigned reg = o->reg;
        unsigned shift = 0;
        if (reg >= 4) { reg -= 4; shift = 8; }
        *v = (uint8_t)(c->registers[reg] >> shift);
        return TCW_CPU_OK;
    }
    return tcw_memory_read(m, o->address, v, 1) == TCW_MEMORY_OK ?
           TCW_CPU_OK : TCW_CPU_E_MEMORY;
}

static int write_byte_operand(struct tcw_cpu *c, struct tcw_memory *m,
                              const struct operand *o, uint8_t v)
{
    if (o->is_register) {
        unsigned reg = o->reg;
        unsigned shift = 0;
        if (reg >= 4) { reg -= 4; shift = 8; }
        c->registers[reg] =
            (c->registers[reg] & ~(0xFFu << shift)) |
            ((uint32_t)v << shift);
        return TCW_CPU_OK;
    }
    return tcw_memory_write(m, o->address, &v, 1) == TCW_MEMORY_OK ?
           TCW_CPU_OK : TCW_CPU_E_MEMORY;
}

static void set_sz(struct tcw_cpu *c, uint32_t value)
{
    uint8_t low = (uint8_t)value;
    low ^= (uint8_t)(low >> 4);
    low &= 0x0Fu;
    c->eflags &= ~(TCW_EFLAGS_ZF | TCW_EFLAGS_SF | TCW_EFLAGS_PF);
    if (!value) c->eflags |= TCW_EFLAGS_ZF;
    if (value & 0x80000000u) c->eflags |= TCW_EFLAGS_SF;
    if ((0x9669u >> low) & 1u) c->eflags |= TCW_EFLAGS_PF;
}

static int condition_true(const struct tcw_cpu *c, unsigned condition)
{
    unsigned cf = !!(c->eflags & TCW_EFLAGS_CF);
    unsigned pf = !!(c->eflags & TCW_EFLAGS_PF);
    unsigned zf = !!(c->eflags & TCW_EFLAGS_ZF);
    unsigned sf = !!(c->eflags & TCW_EFLAGS_SF);
    unsigned of = !!(c->eflags & TCW_EFLAGS_OF);
    switch (condition & 15u) {
    case 0: return of;
    case 1: return !of;
    case 2: return cf;
    case 3: return !cf;
    case 4: return zf;
    case 5: return !zf;
    case 6: return cf || zf;
    case 7: return !cf && !zf;
    case 8: return sf;
    case 9: return !sf;
    case 10: return pf;
    case 11: return !pf;
    case 12: return sf != of;
    case 13: return sf == of;
    case 14: return zf || (sf != of);
    default: return !zf && (sf == of);
    }
}

static uint32_t add32(struct tcw_cpu *c, uint32_t a, uint32_t b)
{
    uint64_t wide = (uint64_t)a + b;
    uint32_t r = (uint32_t)wide;
    c->eflags &= ~FLAG_ARITH;
    if (wide >> 32) c->eflags |= TCW_EFLAGS_CF;
    if ((~(a ^ b) & (a ^ r)) & 0x80000000u) c->eflags |= TCW_EFLAGS_OF;
    set_sz(c, r);
    return r;
}

static uint32_t sub32(struct tcw_cpu *c, uint32_t a, uint32_t b)
{
    uint32_t r = a - b;
    c->eflags &= ~FLAG_ARITH;
    if (a < b) c->eflags |= TCW_EFLAGS_CF;
    if (((a ^ b) & (a ^ r)) & 0x80000000u) c->eflags |= TCW_EFLAGS_OF;
    set_sz(c, r);
    return r;
}

static void compare8(struct tcw_cpu *c, uint8_t a, uint8_t b)
{
    uint8_t result = (uint8_t)(a - b);
    c->eflags &= ~FLAG_ARITH;
    if (a < b) c->eflags |= TCW_EFLAGS_CF;
    if ((((a ^ b) & (a ^ result)) & 0x80u) != 0)
        c->eflags |= TCW_EFLAGS_OF;
    c->eflags &= ~(TCW_EFLAGS_ZF | TCW_EFLAGS_SF | TCW_EFLAGS_PF);
    if (!result) c->eflags |= TCW_EFLAGS_ZF;
    if (result & 0x80u) c->eflags |= TCW_EFLAGS_SF;
    {
        uint8_t parity = result;
        parity ^= (uint8_t)(parity >> 4);
        parity &= 0x0Fu;
        if ((0x9669u >> parity) & 1u) c->eflags |= TCW_EFLAGS_PF;
    }
}

static int push32(struct tcw_cpu *c, struct tcw_memory *m, uint32_t v)
{
    uint32_t sp = c->registers[TCW_ESP] - 4u;
    if (tcw_memory_write(m, sp, &v, 4) != TCW_MEMORY_OK)
        return TCW_CPU_E_MEMORY;
    c->registers[TCW_ESP] = sp;
    return TCW_CPU_OK;
}

static int pop32(struct tcw_cpu *c, const struct tcw_memory *m, uint32_t *v)
{
    uint32_t sp = c->registers[TCW_ESP];
    if (tcw_memory_read(m, sp, v, 4) != TCW_MEMORY_OK)
        return TCW_CPU_E_MEMORY;
    c->registers[TCW_ESP] = sp + 4u;
    return TCW_CPU_OK;
}

void tcw_cpu_init(struct tcw_cpu *cpu, uint32_t entry)
{
    if (!cpu) return;
    *cpu = (struct tcw_cpu){0};
    cpu->eip = entry;
    cpu->eflags = 0x2u;
}

int tcw_cpu_step(struct tcw_cpu *cpu, struct tcw_memory *memory)
{
    struct tcw_memory *writable = memory;
    struct operand rmop;
    uint32_t ip, imm, a, b, result;
    uint8_t op, modrm, rel, repeat_prefix = 0;
    unsigned reg;
    int rc;
    if (!cpu || !memory) return TCW_CPU_E_ARGUMENT;
    if (cpu->halted) return TCW_CPU_HALTED;
    ip = cpu->eip;
    rc = fetch8(memory, &ip, &op);
    if (rc != TCW_CPU_OK) return rc;
    if (op == 0xF2 || op == 0xF3) {
        repeat_prefix = op;
        rc = fetch8(memory, &ip, &op);
        if (rc != TCW_CPU_OK) return rc;
    }

    if (op == 0xF8 || op == 0xF9 || op == 0xF5) {
        if (op == 0xF8) cpu->eflags &= ~TCW_EFLAGS_CF;
        else if (op == 0xF9) cpu->eflags |= TCW_EFLAGS_CF;
        else cpu->eflags ^= TCW_EFLAGS_CF;
    } else if (op == 0xFC || op == 0xFD) {
        if (op == 0xFC) cpu->eflags &= ~TCW_EFLAGS_DF;
        else cpu->eflags |= TCW_EFLAGS_DF;
    } else if (op == 0xA4 || op == 0xA5 || op == 0xA6 || op == 0xA7 ||
               op == 0xAA || op == 0xAB || op == 0xAC || op == 0xAD ||
               op == 0xAE || op == 0xAF) {
        uint32_t count = repeat_prefix ? cpu->registers[TCW_ECX] : 1u;
        unsigned width = (op == 0xA4 || op == 0xA6 || op == 0xAA ||
                          op == 0xAC || op == 0xAE) ? 1u : 4u;
        unsigned comparing = (op == 0xA6 || op == 0xA7 || op == 0xAE || op == 0xAF);
        int32_t delta = (cpu->eflags & TCW_EFLAGS_DF) ? -(int32_t)width : (int32_t)width;
        if (count) {
            uint32_t value = 0;
            if (op == 0xA4 || op == 0xA5) {
                rc = tcw_memory_read(memory, cpu->registers[TCW_ESI], &value, width);
                if (rc != TCW_MEMORY_OK) return TCW_CPU_E_MEMORY;
                rc = tcw_memory_write(writable, cpu->registers[TCW_EDI], &value, width);
                if (rc != TCW_MEMORY_OK) return TCW_CPU_E_MEMORY;
                cpu->registers[TCW_ESI] += (uint32_t)delta;
                cpu->registers[TCW_EDI] += (uint32_t)delta;
            } else if (op == 0xAA || op == 0xAB) {
                value = cpu->registers[TCW_EAX];
                rc = tcw_memory_write(writable, cpu->registers[TCW_EDI], &value, width);
                if (rc != TCW_MEMORY_OK) return TCW_CPU_E_MEMORY;
                cpu->registers[TCW_EDI] += (uint32_t)delta;
            } else if (op == 0xAC || op == 0xAD) {
                rc = tcw_memory_read(memory, cpu->registers[TCW_ESI], &value, width);
                if (rc != TCW_MEMORY_OK) return TCW_CPU_E_MEMORY;
                if (width == 1)
                    cpu->registers[TCW_EAX] = (cpu->registers[TCW_EAX] & 0xFFFFFF00u) | (value & 0xFFu);
                else
                    cpu->registers[TCW_EAX] = value;
                cpu->registers[TCW_ESI] += (uint32_t)delta;
            } else {
                uint32_t lhs = 0, rhs = 0;
                if (op == 0xA6 || op == 0xA7) {
                    rc = tcw_memory_read(memory, cpu->registers[TCW_ESI], &lhs, width);
                    if (rc != TCW_MEMORY_OK) return TCW_CPU_E_MEMORY;
                    rc = tcw_memory_read(memory, cpu->registers[TCW_EDI], &rhs, width);
                    if (rc != TCW_MEMORY_OK) return TCW_CPU_E_MEMORY;
                    cpu->registers[TCW_ESI] += (uint32_t)delta;
                } else {
                    lhs = cpu->registers[TCW_EAX];
                    rhs = 0;
                    rc = tcw_memory_read(memory, cpu->registers[TCW_EDI], &rhs, width);
                    if (rc != TCW_MEMORY_OK) return TCW_CPU_E_MEMORY;
                    if (width == 1) lhs &= 0xFFu;
                }
                if (width == 1) { lhs &= 0xFFu; rhs &= 0xFFu; }
                if (width == 1) compare8(cpu, (uint8_t)lhs, (uint8_t)rhs);
                else (void)sub32(cpu, lhs, rhs);
                cpu->registers[TCW_EDI] += (uint32_t)delta;
            }
            if (repeat_prefix) {
                --cpu->registers[TCW_ECX];
                if (cpu->registers[TCW_ECX]) {
                    if (!comparing ||
                        (repeat_prefix == 0xF3 && (cpu->eflags & TCW_EFLAGS_ZF)) ||
                        (repeat_prefix == 0xF2 && !(cpu->eflags & TCW_EFLAGS_ZF)))
                        ip = cpu->eip;
                }
            }
        }
    } else if (op >= 0xB8 && op <= 0xBF) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        cpu->registers[op - 0xB8] = imm;
    } else if (op >= 0x50 && op <= 0x57) {
        rc = push32(cpu, writable, cpu->registers[op - 0x50]);
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x68 || op == 0x6A) {
        if (op == 0x68) {
            rc = fetch32(memory, &ip, &imm);
            if (rc != TCW_CPU_OK) return rc;
        } else {
            rc = fetch8(memory, &ip, &rel);
            if (rc != TCW_CPU_OK) return rc;
            imm = (uint32_t)(int32_t)(int8_t)rel;
        }
        rc = push32(cpu, writable, imm);
        if (rc != TCW_CPU_OK) return rc;
    } else if (op >= 0x58 && op <= 0x5F) {
        rc = pop32(cpu, memory, &cpu->registers[op - 0x58]);
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x60) {
        uint32_t original_esp = cpu->registers[TCW_ESP];
        static const unsigned order[8] = {
            TCW_EAX, TCW_ECX, TCW_EDX, TCW_EBX,
            TCW_ESP, TCW_EBP, TCW_ESI, TCW_EDI
        };
        unsigned n;
        for (n = 0; n < 8; ++n) {
            uint32_t value = order[n] == TCW_ESP
                           ? original_esp : cpu->registers[order[n]];
            rc = push32(cpu, writable, value);
            if (rc != TCW_CPU_OK) return rc;
        }
    } else if (op == 0x61) {
        static const unsigned order[8] = {
            TCW_EDI, TCW_ESI, TCW_EBP, TCW_ESP,
            TCW_EBX, TCW_EDX, TCW_ECX, TCW_EAX
        };
        unsigned n;
        for (n = 0; n < 8; ++n) {
            uint32_t value;
            rc = pop32(cpu, memory, &value);
            if (rc != TCW_CPU_OK) return rc;
            if (order[n] != TCW_ESP) cpu->registers[order[n]] = value;
        }
    } else if (op == 0x98) {
        cpu->registers[TCW_EAX] =
            (uint32_t)(int32_t)(int16_t)(cpu->registers[TCW_EAX] & 0xFFFFu);
    } else if (op == 0x99) {
        cpu->registers[TCW_EDX] =
            (cpu->registers[TCW_EAX] & 0x80000000u) ? 0xFFFFFFFFu : 0u;
    } else if (op == 0x9C) {
        rc = push32(cpu, writable, cpu->eflags | 0x2u);
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x9D) {
        uint32_t flags;
        rc = pop32(cpu, memory, &flags);
        if (rc != TCW_CPU_OK) return rc;
        cpu->eflags = (flags & (TCW_EFLAGS_CF | TCW_EFLAGS_PF |
                                TCW_EFLAGS_ZF | TCW_EFLAGS_SF |
                                TCW_EFLAGS_DF | TCW_EFLAGS_OF)) | 0x2u;
    } else if (op >= 0x90 && op <= 0x97) {
        unsigned exchange_reg = op - 0x90;
        uint32_t temporary = cpu->registers[TCW_EAX];
        cpu->registers[TCW_EAX] = cpu->registers[exchange_reg];
        cpu->registers[exchange_reg] = temporary;
    } else if (op == 0xF4) {
        cpu->eip = ip;
        cpu->halted = 1;
        return TCW_CPU_HALTED;
    } else if (op == 0xCD) {
        rc = fetch8(memory, &ip, &rel);
        if (rc != TCW_CPU_OK) return rc;
        if (rel != 0x80) return TCW_CPU_E_OPCODE;
        cpu->eip = ip;
        return TCW_CPU_SYSCALL;
    } else if (op == 0x68) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        rc = push32(cpu, writable, imm);
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x6A) {
        rc = fetch8(memory, &ip, &rel);
        if (rc != TCW_CPU_OK) return rc;
        rc = push32(cpu, writable, (uint32_t)(int32_t)(int8_t)rel);
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0xC3 || op == 0xC2) {
        uint16_t cleanup = 0;
        if (op == 0xC2) {
            uint8_t lo, hi;
            rc = fetch8(memory, &ip, &lo);
            if (rc != TCW_CPU_OK) return rc;
            rc = fetch8(memory, &ip, &hi);
            if (rc != TCW_CPU_OK) return rc;
            cleanup = (uint16_t)(lo | ((uint16_t)hi << 8));
        }
        rc = pop32(cpu, memory, &ip);
        if (rc != TCW_CPU_OK) return rc;
        cpu->registers[TCW_ESP] += cleanup;
    } else if (op == 0xC9) {
        uint32_t old_ebp;
        cpu->registers[TCW_ESP] = cpu->registers[TCW_EBP];
        rc = pop32(cpu, memory, &old_ebp);
        if (rc != TCW_CPU_OK) return rc;
        cpu->registers[TCW_EBP] = old_ebp;
    } else if (op == 0xE8 || op == 0xE9) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        if (op == 0xE8) {
            rc = push32(cpu, writable, ip);
            if (rc != TCW_CPU_OK) return rc;
        }
        ip += (int32_t)imm;
    } else if (op == 0x0F) {
        uint8_t second;
        rc = fetch8(memory, &ip, &second);
        if (rc != TCW_CPU_OK) return rc;
        if (second >= 0xC8 && second <= 0xCF) {
            uint32_t value = cpu->registers[second - 0xC8];
            cpu->registers[second - 0xC8] =
                ((value & 0x000000FFu) << 24) |
                ((value & 0x0000FF00u) << 8) |
                ((value & 0x00FF0000u) >> 8) |
                ((value & 0xFF000000u) >> 24);
        } else if (second == 0x1F) {
            rc = fetch8(memory, &ip, &modrm);
            if (rc != TCW_CPU_OK) return rc;
            if (((modrm >> 3) & 7u) != 0) return TCW_CPU_E_OPCODE;
            rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
            if (rc != TCW_CPU_OK) return rc;
        } else if (second >= 0x90 && second <= 0x9F) {
            uint8_t byte_value;
            rc = fetch8(memory, &ip, &modrm);
            if (rc != TCW_CPU_OK) return rc;
            rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
            if (rc != TCW_CPU_OK) return rc;
            byte_value = (uint8_t)condition_true(cpu, second - 0x90);
            if (rmop.is_register) {
                unsigned byte_reg = rmop.reg;
                unsigned shift = 0;
                if (byte_reg >= 4) {
                    byte_reg -= 4;
                    shift = 8;
                }
                cpu->registers[byte_reg] =
                    (cpu->registers[byte_reg] & ~(0xFFu << shift)) |
                    ((uint32_t)byte_value << shift);
            } else if (tcw_memory_write(writable, rmop.address,
                                       &byte_value, 1) != TCW_MEMORY_OK) {
                return TCW_CPU_E_MEMORY;
            }
        } else if (second >= 0x80 && second <= 0x8F) {
            rc = fetch32(memory, &ip, &imm);
            if (rc != TCW_CPU_OK) return rc;
            if (condition_true(cpu, second - 0x80)) ip += (int32_t)imm;
        } else if (second == 0xB6 || second == 0xB7 ||
                   second == 0xBE || second == 0xBF) {
            uint8_t width;
            uint32_t value;
            rc = fetch8(memory, &ip, &modrm);
            if (rc != TCW_CPU_OK) return rc;
            reg = (modrm >> 3) & 7u;
            rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
            if (rc != TCW_CPU_OK) return rc;
            width = (second == 0xB6 || second == 0xBE) ? 1u : 2u;
            if (rmop.is_register) {
                value = cpu->registers[rmop.reg];
                if (width == 1) {
                    if (rmop.reg < 4) value &= 0xFFu;
                    else value = (value >> 8) & 0xFFu;
                } else value &= 0xFFFFu;
            } else if (width == 1) {
                uint8_t byte_value;
                if (tcw_memory_read(memory, rmop.address, &byte_value, 1) != TCW_MEMORY_OK)
                    return TCW_CPU_E_MEMORY;
                value = byte_value;
            } else {
                uint8_t word_bytes[2];
                if (tcw_memory_read(memory, rmop.address, word_bytes, 2) != TCW_MEMORY_OK)
                    return TCW_CPU_E_MEMORY;
                value = (uint32_t)word_bytes[0] |
                        ((uint32_t)word_bytes[1] << 8);
            }
            if (second == 0xBE) value = (uint32_t)(int32_t)(int8_t)value;
            else if (second == 0xBF) value = (uint32_t)(int32_t)(int16_t)value;
            cpu->registers[reg] = value;
        } else if (second == 0xAF) {
            int64_t product;
            rc = fetch8(memory, &ip, &modrm);
            if (rc != TCW_CPU_OK) return rc;
            reg = (modrm >> 3) & 7u;
            rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
            if (rc != TCW_CPU_OK) return rc;
            rc = read_operand(cpu, memory, &rmop, &a);
            if (rc != TCW_CPU_OK) return rc;
            product = (int64_t)(int32_t)cpu->registers[reg] *
                      (int64_t)(int32_t)a;
            result = (uint32_t)product;
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            if (product != (int64_t)(int32_t)result)
                cpu->eflags |= TCW_EFLAGS_CF | TCW_EFLAGS_OF;
            cpu->registers[reg] = result;
        } else return TCW_CPU_E_OPCODE;
    } else if (op >= 0x70 && op <= 0x7F) {
        rc = fetch8(memory, &ip, &rel);
        if (rc != TCW_CPU_OK) return rc;
        if (condition_true(cpu, op - 0x70))
            ip += (int32_t)(int8_t)rel;
    } else if (op >= 0xE0 && op <= 0xE3) {
        rc = fetch8(memory, &ip, &rel);
        if (rc != TCW_CPU_OK) return rc;
        if (op != 0xE3) --cpu->registers[TCW_ECX];
        if ((op == 0xE3 && cpu->registers[TCW_ECX] == 0) ||
            (op == 0xE2 && cpu->registers[TCW_ECX] != 0) ||
            (op == 0xE1 && cpu->registers[TCW_ECX] != 0 &&
             (cpu->eflags & TCW_EFLAGS_ZF)) ||
            (op == 0xE0 && cpu->registers[TCW_ECX] != 0 &&
             !(cpu->eflags & TCW_EFLAGS_ZF)))
            ip += (int32_t)(int8_t)rel;
    } else if (op == 0xEB) {
        rc = fetch8(memory, &ip, &rel);
        if (rc != TCW_CPU_OK) return rc;
        ip += (int32_t)(int8_t)rel;
    } else if (op == 0x05 || op == 0x2D || op == 0x35 || op == 0x3D) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        a = cpu->registers[TCW_EAX];
        if (op == 0x05) cpu->registers[TCW_EAX] = add32(cpu, a, imm);
        else if (op == 0x2D) cpu->registers[TCW_EAX] = sub32(cpu, a, imm);
        else if (op == 0x35) {
            result = a ^ imm;
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
            cpu->registers[TCW_EAX] = result;
        } else (void)sub32(cpu, a, imm);
    } else if (op >= 0x40 && op <= 0x47) {
        reg = op - 0x40; a = cpu->registers[reg];
        { uint32_t cf = cpu->eflags & TCW_EFLAGS_CF;
          cpu->registers[reg] = add32(cpu, a, 1);
          cpu->eflags = (cpu->eflags & ~TCW_EFLAGS_CF) | cf; }
    } else if (op >= 0x48 && op <= 0x4F) {
        reg = op - 0x48; a = cpu->registers[reg];
        { uint32_t cf = cpu->eflags & TCW_EFLAGS_CF;
          cpu->registers[reg] = sub32(cpu, a, 1);
          cpu->eflags = (cpu->eflags & ~TCW_EFLAGS_CF) | cf; }
    } else if (op == 0x8D) {
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        reg = (modrm >> 3) & 7u;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        if (rmop.is_register) return TCW_CPU_E_OPCODE;
        cpu->registers[reg] = rmop.address;
    } else if (op == 0x86 || op == 0x87) {
        struct operand regop;
        uint32_t old_value;
        uint8_t old_byte;
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        regop.is_register = 1;
        regop.reg = (modrm >> 3) & 7u;
        regop.address = 0;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        if (op == 0x86) {
            rc = read_byte_operand(cpu, memory, &rmop, &old_byte);
            if (rc != TCW_CPU_OK) return rc;
            {
                uint8_t reg_byte;
                rc = read_byte_operand(cpu, memory, &regop, &reg_byte);
                if (rc != TCW_CPU_OK) return rc;
                rc = write_byte_operand(cpu, writable, &rmop, reg_byte);
                if (rc != TCW_CPU_OK) return rc;
            }
            rc = write_byte_operand(cpu, writable, &regop, old_byte);
        } else {
            rc = read_operand(cpu, memory, &rmop, &old_value);
            if (rc != TCW_CPU_OK) return rc;
            rc = write_operand(cpu, writable, &rmop, cpu->registers[regop.reg]);
            if (rc != TCW_CPU_OK) return rc;
            cpu->registers[regop.reg] = old_value;
        }
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x88 || op == 0x8A) {
        uint8_t byte_value;
        struct operand regop;
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        regop.is_register = 1;
        regop.reg = (modrm >> 3) & 7u;
        regop.address = 0;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        if (op == 0x88) {
            rc = read_byte_operand(cpu, memory, &regop, &byte_value);
            if (rc != TCW_CPU_OK) return rc;
            rc = write_byte_operand(cpu, writable, &rmop, byte_value);
        } else {
            rc = read_byte_operand(cpu, memory, &rmop, &byte_value);
            if (rc != TCW_CPU_OK) return rc;
            rc = write_byte_operand(cpu, writable, &regop, byte_value);
        }
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x89 || op == 0x8B || op == 0x01 || op == 0x03 ||
               op == 0x29 || op == 0x2B || op == 0x31 || op == 0x33 ||
               op == 0x39 || op == 0x3B || op == 0x85) {
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        reg = (modrm >> 3) & 7u;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        a = 0;
        if (op != 0x89) {
            rc = read_operand(cpu, memory, &rmop, &a);
            if (rc != TCW_CPU_OK) return rc;
        }
        b = cpu->registers[reg];
        switch (op) {
        case 0x89: rc = write_operand(cpu, writable, &rmop, b); break;
        case 0x8B: cpu->registers[reg] = a; break;
        case 0x01: rc = write_operand(cpu, writable, &rmop, add32(cpu, a, b)); break;
        case 0x03: cpu->registers[reg] = add32(cpu, b, a); break;
        case 0x29: rc = write_operand(cpu, writable, &rmop, sub32(cpu, a, b)); break;
        case 0x2B: cpu->registers[reg] = sub32(cpu, b, a); break;
        case 0x31:
            result = a ^ b; cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result); rc = write_operand(cpu, writable, &rmop, result); break;
        case 0x33:
            result = b ^ a; cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result); cpu->registers[reg] = result; break;
        case 0x39: (void)sub32(cpu, a, b); break;
        case 0x3B: (void)sub32(cpu, b, a); break;
        case 0x85:
            result = a & b; cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result); break;
        }
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x09 || op == 0x0B || op == 0x21 || op == 0x23) {
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        reg = (modrm >> 3) & 7u;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        rc = read_operand(cpu, memory, &rmop, &a);
        if (rc != TCW_CPU_OK) return rc;
        b = cpu->registers[reg];
        if (op == 0x09 || op == 0x21) {
            result = op == 0x09 ? (a | b) : (a & b);
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
            rc = write_operand(cpu, writable, &rmop, result);
        } else {
            result = op == 0x0B ? (b | a) : (b & a);
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
            cpu->registers[reg] = result;
        }
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0x81 || op == 0x83) {
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        reg = (modrm >> 3) & 7u;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        if (op == 0x81) {
            rc = fetch32(memory, &ip, &imm);
        } else {
            rc = fetch8(memory, &ip, &rel);
            imm = (uint32_t)(int32_t)(int8_t)rel;
        }
        if (rc != TCW_CPU_OK) return rc;
        rc = read_operand(cpu, memory, &rmop, &a);
        if (rc != TCW_CPU_OK) return rc;
        switch (reg) {
        case 0: result = add32(cpu, a, imm); break;
        case 1:
            result = a | imm;
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
            break;
        case 4:
            result = a & imm;
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
            break;
        case 5: result = sub32(cpu, a, imm); break;
        case 6:
            result = a ^ imm;
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
            break;
        case 7: (void)sub32(cpu, a, imm); result = a; break;
        default: return TCW_CPU_E_OPCODE;
        }
        if (reg != 7) {
            rc = write_operand(cpu, writable, &rmop, result);
            if (rc != TCW_CPU_OK) return rc;
        }
    } else if (op == 0xC1 || op == 0xD1 || op == 0xD3) {
        unsigned count, kind;
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        kind = (modrm >> 3) & 7u;
        if (kind != 4 && kind != 5 && kind != 6 && kind != 7)
            return TCW_CPU_E_OPCODE;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        if (op == 0xC1) {
            rc = fetch8(memory, &ip, &rel);
            if (rc != TCW_CPU_OK) return rc;
            count = rel & 31u;
        } else if (op == 0xD1) count = 1;
        else count = cpu->registers[TCW_ECX] & 31u;
        rc = read_operand(cpu, memory, &rmop, &a);
        if (rc != TCW_CPU_OK) return rc;
        if (count) {
            uint32_t carry;
            uint32_t old_msb = a >> 31;
            if (kind == 4 || kind == 6) {
                carry = (a >> (32u - count)) & 1u;
                result = a << count;
            } else if (kind == 5) {
                carry = (a >> (count - 1u)) & 1u;
                result = a >> count;
            } else {
                carry = (a >> (count - 1u)) & 1u;
                result = a >> count;
                if (old_msb) result |= 0xFFFFFFFFu << (32u - count);
            }
            cpu->eflags &= ~TCW_EFLAGS_CF;
            if (carry) cpu->eflags |= TCW_EFLAGS_CF;
            set_sz(cpu, result);
            if (count == 1) {
                cpu->eflags &= ~TCW_EFLAGS_OF;
                if ((kind == 4 || kind == 6) ? (((result >> 31) ^ carry) != 0) :
                    (kind == 5 ? old_msb != 0 : 0))
                    cpu->eflags |= TCW_EFLAGS_OF;
            }
            rc = write_operand(cpu, writable, &rmop, result);
            if (rc != TCW_CPU_OK) return rc;
        }
    } else if (op == 0x69 || op == 0x6B) {
        int64_t product;
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        reg = (modrm >> 3) & 7u;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        if (op == 0x69) {
            rc = fetch32(memory, &ip, &imm);
            if (rc != TCW_CPU_OK) return rc;
        } else {
            rc = fetch8(memory, &ip, &rel);
            if (rc != TCW_CPU_OK) return rc;
            imm = (uint32_t)(int32_t)(int8_t)rel;
        }
        rc = read_operand(cpu, memory, &rmop, &a);
        if (rc != TCW_CPU_OK) return rc;
        product = (int64_t)(int32_t)a * (int64_t)(int32_t)imm;
        result = (uint32_t)product;
        cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
        if (product != (int64_t)(int32_t)result)
            cpu->eflags |= TCW_EFLAGS_CF | TCW_EFLAGS_OF;
        cpu->registers[reg] = result;
    } else if (op == 0x8F) {
        uint32_t value;
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        if (((modrm >> 3) & 7u) != 0) return TCW_CPU_E_OPCODE;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        rc = pop32(cpu, memory, &value);
        if (rc != TCW_CPU_OK) return rc;
        rc = write_operand(cpu, writable, &rmop, value);
        if (rc != TCW_CPU_OK) return rc;
    } else if (op == 0xFF) {
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        reg = (modrm >> 3) & 7u;
        if (reg != 2u && reg != 4u && reg != 6u)
            return TCW_CPU_E_OPCODE;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        rc = read_operand(cpu, memory, &rmop, &a);
        if (rc != TCW_CPU_OK) return rc;
        if (reg == 2u) {
            rc = push32(cpu, writable, ip);
            if (rc != TCW_CPU_OK) return rc;
            ip = a;
        } else if (reg == 4u) {
            ip = a;
        } else {
            rc = push32(cpu, writable, a);
            if (rc != TCW_CPU_OK) return rc;
        }
    } else if (op == 0xF7) {
        uint64_t unsigned_product;
        int64_t signed_product;
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        reg = (modrm >> 3) & 7u;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        rc = read_operand(cpu, memory, &rmop, &a);
        if (rc != TCW_CPU_OK) return rc;
        if (reg == 0) {
            rc = fetch32(memory, &ip, &imm);
            if (rc != TCW_CPU_OK) return rc;
            result = a & imm;
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            set_sz(cpu, result);
        } else if (reg == 4) {
            unsigned_product = (uint64_t)cpu->registers[TCW_EAX] * a;
            cpu->registers[TCW_EAX] = (uint32_t)unsigned_product;
            cpu->registers[TCW_EDX] = (uint32_t)(unsigned_product >> 32);
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            if (cpu->registers[TCW_EDX])
                cpu->eflags |= TCW_EFLAGS_CF | TCW_EFLAGS_OF;
        } else if (reg == 5) {
            signed_product = (int64_t)(int32_t)cpu->registers[TCW_EAX] *
                             (int64_t)(int32_t)a;
            cpu->registers[TCW_EAX] = (uint32_t)signed_product;
            cpu->registers[TCW_EDX] = (uint32_t)((uint64_t)signed_product >> 32);
            cpu->eflags &= ~(TCW_EFLAGS_CF | TCW_EFLAGS_OF);
            if (signed_product != (int64_t)(int32_t)cpu->registers[TCW_EAX])
                cpu->eflags |= TCW_EFLAGS_CF | TCW_EFLAGS_OF;
        } else if (reg == 6) {
            uint64_t dividend = ((uint64_t)cpu->registers[TCW_EDX] << 32) |
                                cpu->registers[TCW_EAX];
            uint64_t quotient;
            if (!a) return TCW_CPU_E_DIVIDE;
            quotient = dividend / a;
            if (quotient > UINT32_MAX) return TCW_CPU_E_DIVIDE;
            cpu->registers[TCW_EAX] = (uint32_t)quotient;
            cpu->registers[TCW_EDX] = (uint32_t)(dividend % a);
        } else if (reg == 7) {
            int64_t dividend = (int64_t)(((uint64_t)cpu->registers[TCW_EDX] << 32) |
                                         cpu->registers[TCW_EAX]);
            int64_t divisor = (int32_t)a;
            int64_t quotient, remainder;
            if (!divisor || (dividend == INT64_MIN && divisor == -1))
                return TCW_CPU_E_DIVIDE;
            quotient = dividend / divisor;
            remainder = dividend % divisor;
            if (quotient < INT32_MIN || quotient > INT32_MAX)
                return TCW_CPU_E_DIVIDE;
            cpu->registers[TCW_EAX] = (uint32_t)(int32_t)quotient;
            cpu->registers[TCW_EDX] = (uint32_t)(int32_t)remainder;
        } else return TCW_CPU_E_OPCODE;
    } else if (op == 0xA1 || op == 0xA3) {
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        rmop.is_register = 0;
        rmop.address = imm;
        rmop.reg = 0;
        if (op == 0xA1) {
            rc = read_operand(cpu, memory, &rmop, &a);
            if (rc != TCW_CPU_OK) return rc;
            cpu->registers[TCW_EAX] = a;
        } else {
            rc = write_operand(cpu, writable, &rmop,
                               cpu->registers[TCW_EAX]);
            if (rc != TCW_CPU_OK) return rc;
        }
    } else if (op == 0xC6) {
        uint8_t byte_value;
        unsigned byte_reg, shift;
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        if (((modrm >> 3) & 7u) != 0) return TCW_CPU_E_OPCODE;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        rc = fetch8(memory, &ip, &byte_value);
        if (rc != TCW_CPU_OK) return rc;
        if (rmop.is_register) {
            byte_reg = rmop.reg;
            shift = 0;
            if (byte_reg >= 4) {
                byte_reg -= 4;
                shift = 8;
            }
            cpu->registers[byte_reg] =
                (cpu->registers[byte_reg] & ~(0xFFu << shift)) |
                ((uint32_t)byte_value << shift);
        } else if (tcw_memory_write(writable, rmop.address,
                                    &byte_value, 1) != TCW_MEMORY_OK) {
            return TCW_CPU_E_MEMORY;
        }
    } else if (op == 0xC7) {
        rc = fetch8(memory, &ip, &modrm);
        if (rc != TCW_CPU_OK) return rc;
        if (((modrm >> 3) & 7u) != 0) return TCW_CPU_E_OPCODE;
        rc = decode_rm(cpu, memory, &ip, modrm, &rmop);
        if (rc != TCW_CPU_OK) return rc;
        rc = fetch32(memory, &ip, &imm);
        if (rc != TCW_CPU_OK) return rc;
        rc = write_operand(cpu, writable, &rmop, imm);
        if (rc != TCW_CPU_OK) return rc;
    } else {
        return TCW_CPU_E_OPCODE;
    }
    cpu->eip = ip;
    return TCW_CPU_OK;
}

int tcw_cpu_run(struct tcw_cpu *cpu, struct tcw_memory *memory,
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
    case TCW_CPU_SYSCALL: return "Linux system call trap";
    case TCW_CPU_E_ARGUMENT: return "invalid argument";
    case TCW_CPU_E_MEMORY: return "guest memory access or instruction fetch failed";
    case TCW_CPU_E_OPCODE: return "unsupported opcode or instruction form";
    case TCW_CPU_E_DIVIDE: return "guest divide error";
    default: return "unknown CPU error";
    }
}
