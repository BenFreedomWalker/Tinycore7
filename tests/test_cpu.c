#include "cpu.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static void put(struct tcw_memory *m, uint32_t at, const uint8_t *p, size_t n)
{
    assert(tcw_memory_write(m, at, p, n) == TCW_MEMORY_OK);
}

int main(void)
{
    struct tcw_memory m;
    struct tcw_cpu c;
    uint32_t value;
    const uint8_t program[] = {
        0xB8, 0x05, 0x00, 0x00, 0x00,       /* mov eax,5 */
        0x05, 0x03, 0x00, 0x00, 0x00,       /* add eax,3 */
        0x3D, 0x08, 0x00, 0x00, 0x00,       /* cmp eax,8 */
        0x75, 0x02,                         /* jnz skip (not taken) */
        0xBB, 0x2A, 0x00, 0x00, 0x00,       /* mov ebx,42 */
        0xF4                                /* hlt */
    };
    const uint8_t memory_program[] = {
        0xB8, 0x00, 0x20, 0x00, 0x00,       /* mov eax,0x2000 */
        0xBB, 0x78, 0x56, 0x34, 0x12,       /* mov ebx,0x12345678 */
        0x89, 0x18,                         /* mov [eax],ebx */
        0x8B, 0x10,                         /* mov edx,[eax] */
        0x50,                               /* push eax */
        0x5E,                               /* pop esi */
        0xF4
    };
    const uint8_t syscall_program[] = { 0xCD, 0x80, 0xF4 };
    const uint8_t flags_program[] = {
        0xB8, 0xFF, 0xFF, 0xFF, 0x7F, /* mov eax,0x7fffffff */
        0x05, 0x01, 0x00, 0x00, 0x00, /* add eax,1: signed overflow */
        0xB8, 0xFF, 0xFF, 0xFF, 0xFF, /* mov eax,0xffffffff */
        0x05, 0x01, 0x00, 0x00, 0x00, /* add eax,1: carry and zero */
        0xBB, 0x00, 0x00, 0x00, 0x00, /* mov ebx,0 */
        0x43,                         /* inc ebx: preserve carry */
        0x4B,                         /* dec ebx: preserve carry */
        0xF4
    };
    const uint8_t logical_program[] = {
        0xB8, 0xF0, 0x00, 0x00, 0x00, /* mov eax,0xf0 */
        0x81, 0xC8, 0x0F, 0x00, 0x00, 0x00, /* or eax,0x0f */
        0x83, 0xE0, 0x7F,             /* and eax,127 */
        0x83, 0xE8, 0x01,             /* sub eax,1 */
        0x83, 0xF8, 0x7E,             /* cmp eax,126 */
        0x75, 0x05,                   /* jnz over mov */
        0xBB, 0x2A, 0x00, 0x00, 0x00, /* mov ebx,42 */
        0xF4
    };
    const uint8_t shift_program[] = {
        0xB8, 0x01, 0x00, 0x00, 0x80, /* mov eax,0x80000001 */
        0xC1, 0xE0, 0x01,             /* shl eax,1 */
        0xC1, 0xE8, 0x01,             /* shr eax,1 */
        0xB8, 0x00, 0x00, 0x00, 0x80, /* mov eax,0x80000000 */
        0xC1, 0xF8, 0x01,             /* sar eax,1 */
        0xF4
    };
    const uint8_t imul_program[] = {
        0xB8, 0xF9, 0xFF, 0xFF, 0xFF, /* mov eax,-7 */
        0xBB, 0x06, 0x00, 0x00, 0x00, /* mov ebx,6 */
        0x0F, 0xAF, 0xC3,             /* imul eax,ebx: -42 */
        0x6B, 0xC8, 0x03,             /* imul ecx,eax,3: -126 */
        0x69, 0xD1, 0x00, 0x01, 0x00, 0x00, /* imul edx,ecx,256 */
        0xBE, 0x00, 0x00, 0x00, 0x40, /* mov esi,0x40000000 */
        0x6B, 0xF6, 0x04,             /* imul esi,esi,4: overflow */
        0xF4
    };
    const uint8_t mul_program[] = {
        0xB8, 0x34, 0x12, 0x00, 0x00, /* mov eax,0x1234 */
        0xF7, 0xC0, 0xFF, 0x00, 0x00, 0x00, /* test eax,255 */
        0xBB, 0x02, 0x00, 0x00, 0x00, /* mov ebx,2 */
        0xB8, 0xFF, 0xFF, 0xFF, 0xFF, /* mov eax,-1 */
        0xF7, 0xE3,                   /* mul ebx: EDX:EAX = 1:fffffffe */
        0xB8, 0xF9, 0xFF, 0xFF, 0xFF, /* mov eax,-7 */
        0xBB, 0x06, 0x00, 0x00, 0x00, /* mov ebx,6 */
        0xF7, 0xEB,                   /* imul ebx: -42 */
        0xB8, 0x00, 0x00, 0x00, 0x40, /* mov eax,0x40000000 */
        0xBB, 0x04, 0x00, 0x00, 0x00, /* mov ebx,4 */
        0xF7, 0xEB,                   /* imul ebx: overflow */
        0xF4
    };
    const uint8_t frame_program[] = {
        0xBD, 0xE0, 0x2F, 0x00, 0x00, /* mov ebp,0x2fe0 */
        0xC7, 0x45, 0x00, 0x78, 0x56, 0x34, 0x12, /* mov [ebp],0x12345678 */
        0xC9,                         /* leave */
        0xF4
    };
    const uint8_t ret_imm_program[] = {
        0xBC, 0xF0, 0x2F, 0x00, 0x00, /* mov esp,0x2ff0 */
        0xC7, 0x04, 0x24, 0x00, 0x1F, 0x00, 0x00, /* mov [esp],0x1f00 */
        0xC2, 0x08, 0x00              /* ret 8 */
    };
    const uint8_t push_rm_program[] = {
        0xB8, 0x00, 0x20, 0x00, 0x00, /* mov eax,0x2000 */
        0xBB, 0xEF, 0xCD, 0xAB, 0x89, /* mov ebx,0x89abcdef */
        0x89, 0x18,                   /* mov [eax],ebx */
        0xBC, 0xF0, 0x2F, 0x00, 0x00, /* mov esp,0x2ff0 */
        0xFF, 0x30,                   /* push dword [eax] */
        0x59,                         /* pop ecx */
        0xF4
    };
    const uint8_t indirect_call_program[] = {
        0xB8, 0x8D, 0x1E, 0x00, 0x00, /* mov eax,0x1e8d */
        0xFF, 0xD0,                   /* call eax */
        0xBB, 0x2A, 0x00, 0x00, 0x00, /* mov ebx,42 */
        0xF4,
        0xB9, 0x07, 0x00, 0x00, 0x00, /* target: mov ecx,7 */
        0xC3                          /* ret */
    };
    const uint8_t lea_program[] = {
        0xB8, 0x00, 0x20, 0x00, 0x00, /* mov eax,0x2000 */
        0xBB, 0x10, 0x00, 0x00, 0x00, /* mov ebx,16 */
        0x8D, 0x04, 0x98,             /* lea eax,[eax+ebx*4] */
        0x8D, 0x0D, 0x00, 0x30, 0x00, 0x00, /* lea ecx,[0x3000] */
        0xF4
    };
    const uint8_t div_program[] = {
        0xBA, 0x00, 0x00, 0x00, 0x00, /* mov edx,0 */
        0xB8, 0x64, 0x00, 0x00, 0x00, /* mov eax,100 */
        0xBB, 0x07, 0x00, 0x00, 0x00, /* mov ebx,7 */
        0xF7, 0xF3,                   /* div ebx: 14 remainder 2 */
        0xBA, 0xFF, 0xFF, 0xFF, 0xFF, /* mov edx,-1 */
        0xB8, 0x9C, 0xFF, 0xFF, 0xFF, /* mov eax,-100 */
        0xF7, 0xFB,                   /* idiv ebx: -14 remainder -2 */
        0xF4
    };
    const uint8_t parity_program[] = {
        0xB8, 0x01, 0x00, 0x00, 0x00, /* mov eax,1 */
        0x35, 0x00, 0x00, 0x00, 0x00, /* xor eax,0: odd parity */
        0x7B, 0x05,                   /* jnp over mov */
        0xBB, 0x11, 0x00, 0x00, 0x00,
        0xB8, 0x03, 0x00, 0x00, 0x00, /* mov eax,3: even parity */
        0x35, 0x00, 0x00, 0x00, 0x00,
        0x7A, 0x05,                   /* jp over mov */
        0xBB, 0x22, 0x00, 0x00, 0x00,
        0xF4
    };
    assert(tcw_memory_init(&m, 32) == TCW_MEMORY_OK);
    assert(tcw_memory_map(&m, 0x1000, 0x1000,
                          TCW_MEM_READ | TCW_MEM_WRITE | TCW_MEM_EXEC) == TCW_MEMORY_OK);
    assert(tcw_memory_map(&m, 0x2000, 0x1000,
                          TCW_MEM_READ | TCW_MEM_WRITE) == TCW_MEMORY_OK);
    put(&m, 0x1000, program, sizeof(program));
    tcw_cpu_init(&c, 0x1000);
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == 8);
    assert(c.registers[TCW_EBX] == 42);
    assert(c.eflags & TCW_EFLAGS_ZF);
    assert(c.eip == 0x1017);

    put(&m, 0x1100, memory_program, sizeof(memory_program));
    tcw_cpu_init(&c, 0x1100);
    c.registers[TCW_ESP] = 0x2FF0;
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EDX] == 0x12345678u);
    assert(c.registers[TCW_ESI] == 0x2000u);
    assert(tcw_memory_read(&m, 0x2000, &value, 4) == TCW_MEMORY_OK);
    assert(value == 0x12345678u);
    assert(c.registers[TCW_ESP] == 0x2FF0);

    put(&m, 0x1600, logical_program, sizeof(logical_program));
    tcw_cpu_init(&c, 0x1600);
    assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == 126);
    assert(c.registers[TCW_EBX] == 42);
    assert(c.eflags & TCW_EFLAGS_ZF);

    put(&m, 0x1700, shift_program, sizeof(shift_program));
    tcw_cpu_init(&c, 0x1700);
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == 0xC0000000u);

    put(&m, 0x1900, imul_program, sizeof(imul_program));
    tcw_cpu_init(&c, 0x1900);
    assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == (uint32_t)-42);
    assert(c.registers[TCW_ECX] == (uint32_t)-126);
    assert(c.registers[TCW_EDX] == (uint32_t)-32256);
    assert(c.registers[TCW_ESI] == 0);
    assert(c.eflags & TCW_EFLAGS_CF);
    assert(c.eflags & TCW_EFLAGS_OF);

    put(&m, 0x1A00, mul_program, sizeof(mul_program));
    tcw_cpu_init(&c, 0x1A00);
    assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == 0);
    assert(c.registers[TCW_EDX] == 1);
    assert(c.eflags & TCW_EFLAGS_CF);
    assert(c.eflags & TCW_EFLAGS_OF);

    put(&m, 0x1E80, indirect_call_program, sizeof(indirect_call_program));
    tcw_cpu_init(&c, 0x1E80);
    c.registers[TCW_ESP] = 0x2FF0;
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_ECX] == 7u);
    assert(c.registers[TCW_EBX] == 42u);
    assert(c.registers[TCW_ESP] == 0x2FF0u);

    put(&m, 0x1E80, push_rm_program, sizeof(push_rm_program));
    tcw_cpu_init(&c, 0x1E80);
    c.registers[TCW_ESP] = 0x2FF0;
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_ECX] == 0x89ABCDEFu);
    assert(c.registers[TCW_ESP] == 0x2FF0u);

    {
        const uint8_t pop_rm_program[] = {
            0xB8, 0x00, 0x20, 0x00, 0x00, /* mov eax,0x2000 */
            0x68, 0xEF, 0xCD, 0xAB, 0x89, /* push 0x89abcdef */
            0x8F, 0x00,                   /* pop dword [eax] */
            0x68, 0x78, 0x56, 0x34, 0x12, /* push 0x12345678 */
            0x8F, 0xC1,                   /* pop ecx */
            0xF4
        };
        put(&m, 0x1F40, pop_rm_program, sizeof(pop_rm_program));
        tcw_cpu_init(&c, 0x1F40);
        c.registers[TCW_ESP] = 0x2FF0;
        assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
        assert(tcw_memory_read(&m, 0x2000, &value, 4) == TCW_MEMORY_OK);
        assert(value == 0x89ABCDEFu);
        assert(c.registers[TCW_ECX] == 0x12345678u);
        assert(c.registers[TCW_ESP] == 0x2FF0u);
    }

    {
        const uint8_t push_esp_program[] = {
            0x54 /* push esp */
        };
        value = 0;
        put(&m, 0x1F44, push_esp_program, sizeof(push_esp_program));
        tcw_cpu_init(&c, 0x1F44);
        c.registers[TCW_ESP] = 0x2FF0u;
        assert(tcw_cpu_step(&c, &m) == TCW_CPU_OK);
        assert(c.registers[TCW_ESP] == 0x2FECu);
        assert(tcw_memory_read(&m, 0x2FEC, &value, 4) == TCW_MEMORY_OK);
        assert(value == 0x2FF0u);
    }
    {
        const uint8_t pop_esp_register_program[] = {
            0x5C /* pop esp */
        };
        value = 0x2100u;
        assert(tcw_memory_write(&m, 0x2FEC, &value, 4) == TCW_MEMORY_OK);
        put(&m, 0x1F48, pop_esp_register_program,
            sizeof(pop_esp_register_program));
        tcw_cpu_init(&c, 0x1F48);
        c.registers[TCW_ESP] = 0x2FECu;
        assert(tcw_cpu_step(&c, &m) == TCW_CPU_OK);
        assert(c.registers[TCW_ESP] == 0x2100u);
        assert(c.eip == 0x1F49u);
    }
    {
        const uint8_t pop_esp_memory_program[] = {
            0x68, 0xEF, 0xCD, 0xAB, 0x89, /* push 0x89abcdef */
            0x8F, 0x04, 0x24,             /* pop dword [esp] */
            0xF4
        };
        value = 0x11223344u;
        assert(tcw_memory_write(&m, 0x2FF0, &value, 4) == TCW_MEMORY_OK);
        put(&m, 0x1F50, pop_esp_memory_program,
            sizeof(pop_esp_memory_program));
        tcw_cpu_init(&c, 0x1F50);
        c.registers[TCW_ESP] = 0x2FF0;
        assert(tcw_cpu_run(&c, &m, 8) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ESP] == 0x2FF0u);
        assert(tcw_memory_read(&m, 0x2FF0, &value, 4) == TCW_MEMORY_OK);
        assert(value == 0x89ABCDEFu);
    }

    {
        const uint8_t moffs_program[] = {
            0xA1, 0x00, 0x20, 0x00, 0x00, /* mov eax,[0x2000] */
            0xA3, 0x04, 0x20, 0x00, 0x00, /* mov [0x2004],eax */
            0xF4
        };
        value = 0x13579BDFu;
        assert(tcw_memory_write(&m, 0x2000, &value, 4) == TCW_MEMORY_OK);
        put(&m, 0x1F60, moffs_program, sizeof(moffs_program));
        tcw_cpu_init(&c, 0x1F60);
        assert(tcw_cpu_run(&c, &m, 8) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 0x13579BDFu);
        assert(tcw_memory_read(&m, 0x2004, &value, 4) == TCW_MEMORY_OK);
        assert(value == 0x13579BDFu);
    }

    put(&m, 0x1F00, frame_program, sizeof(frame_program));
    tcw_cpu_init(&c, 0x1F00);
    c.registers[TCW_ESP] = 0x2FF0;
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EBP] == 0x12345678u);
    assert(c.registers[TCW_ESP] == 0x2FE4u);

    put(&m, 0x1F80, ret_imm_program, sizeof(ret_imm_program));
    tcw_cpu_init(&c, 0x1F80);
    assert(tcw_cpu_step(&c, &m) == TCW_CPU_OK);
    assert(tcw_cpu_step(&c, &m) == TCW_CPU_OK);
    assert(tcw_cpu_step(&c, &m) == TCW_CPU_OK);
    assert(c.eip == 0x1F00u);
    assert(c.registers[TCW_ESP] == 0x2FFCu);

    {
        const uint8_t extend_program[] = {
            0xB8, 0x00, 0x20, 0x00, 0x00, /* mov eax,0x2000 */
            0x0F, 0xB6, 0x18,             /* movzx ebx,byte [eax] */
            0x0F, 0xBE, 0x48, 0x01,       /* movsx ecx,byte [eax+1] */
            0x0F, 0xB7, 0x50, 0x02,       /* movzx edx,word [eax+2] */
            0x0F, 0xBF, 0x70, 0x04,       /* movsx esi,word [eax+4] */
            0xB8, 0x00, 0x80, 0x00, 0x00, /* mov eax,0x8000: AH=0x80 */
            0x0F, 0xB6, 0xFC,             /* movzx edi,ah */
            0xF4
        };
        const uint8_t bytes[] = {0x80, 0xFE, 0x34, 0x12, 0x00, 0x80};
        assert(tcw_memory_write(&m, 0x2000, bytes, sizeof(bytes)) == TCW_MEMORY_OK);
        put(&m, 0x1FA0, extend_program, sizeof(extend_program));
        tcw_cpu_init(&c, 0x1FA0);
        assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EBX] == 0x80u);
        assert(c.registers[TCW_ECX] == (uint32_t)-2);
        assert(c.registers[TCW_EDX] == 0x1234u);
        assert(c.registers[TCW_ESI] == 0xFFFF8000u);
        assert(c.registers[TCW_EDI] == 0x80u);
    }

    {
        const uint8_t mov_byte_register_memory[] = {
            0xB8, 0x11, 0x22, 0x33, 0x44, /* mov eax,0x44332211 */
            0x88, 0xE3,                   /* mov bl,ah */
            0x8A, 0x2D, 0x00, 0x20, 0x00, 0x00, /* mov ch,[0x2000] */
            0x88, 0x2D, 0x01, 0x20, 0x00, 0x00, /* mov [0x2001],ch */
            0xF4
        };
        uint8_t bytes[2] = {0x9A, 0};
        assert(tcw_memory_write(&m, 0x2000, bytes, sizeof(bytes)) == TCW_MEMORY_OK);
        put(&m, 0x1FA8, mov_byte_register_memory,
            sizeof(mov_byte_register_memory));
        tcw_cpu_init(&c, 0x1FA8);
        assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 0x44332211u);
        assert((c.registers[TCW_EBX] & 0xFFu) == 0x22u);
        assert((c.registers[TCW_ECX] >> 8 & 0xFFu) == 0x9Au);
        assert(tcw_memory_read(&m, 0x2001, &bytes[1], 1) == TCW_MEMORY_OK);
        assert(bytes[1] == 0x9Au);
    }

    {
        const uint8_t mov_byte_immediate[] = {
            0xB8, 0x11, 0x22, 0x33, 0x44, /* mov eax,0x44332211 */
            0xC6, 0xC4, 0xAA,             /* mov ah,0xaa */
            0xB9, 0x00, 0x20, 0x00, 0x00, /* mov ecx,0x2000 */
            0xC6, 0x01, 0x7F,             /* mov byte [ecx],0x7f */
            0xF4
        };
        uint8_t byte_value = 0;
        put(&m, 0x1FB0, mov_byte_immediate, sizeof(mov_byte_immediate));
        tcw_cpu_init(&c, 0x1FB0);
        assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 0x4433AA11u);
        assert(tcw_memory_read(&m, 0x2000, &byte_value, 1) == TCW_MEMORY_OK);
        assert(byte_value == 0x7Fu);
    }

    {
        const uint8_t mov_dword_immediate[] = {
            0xC7, 0xC3, 0x78, 0x56, 0x34, 0x12, /* mov ebx,0x12345678 */
            0xB9, 0x00, 0x20, 0x00, 0x00,       /* mov ecx,0x2000 */
            0xC7, 0x01, 0xEF, 0xCD, 0xAB, 0x90, /* mov [ecx],0x90abcdef */
            0xF4
        };
        uint32_t memory_value = 0;
        put(&m, 0x1FC8, mov_dword_immediate, sizeof(mov_dword_immediate));
        tcw_cpu_init(&c, 0x1FC8);
        assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EBX] == 0x12345678u);
        assert(tcw_memory_read(&m, 0x2000, &memory_value, 4) == TCW_MEMORY_OK);
        assert(memory_value == 0x90ABCDEFu);
    }

    {
        const uint8_t rep_movsb_program[] = {
            0xBE, 0x00, 0x20, 0x00, 0x00, /* mov esi,0x2000 */
            0xBF, 0x10, 0x20, 0x00, 0x00, /* mov edi,0x2010 */
            0xB9, 0x03, 0x00, 0x00, 0x00, /* mov ecx,3 */
            0xF3, 0xA4,                   /* rep movsb */
            0xF4
        };
        const uint8_t source[] = {0x12, 0x34, 0x56};
        uint8_t copied[3] = {0};
        assert(tcw_memory_write(&m, 0x2000, source, sizeof(source)) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, rep_movsb_program, sizeof(rep_movsb_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ECX] == 0);
        assert(c.registers[TCW_ESI] == 0x2003u);
        assert(c.registers[TCW_EDI] == 0x2013u);
        assert(tcw_memory_read(&m, 0x2010, copied, sizeof(copied)) == TCW_MEMORY_OK);
        assert(copied[0] == 0x12 && copied[1] == 0x34 && copied[2] == 0x56);
    }

    {
        const uint8_t rep_movsd_program[] = {
            0xBE, 0x00, 0x20, 0x00, 0x00, /* mov esi,0x2000 */
            0xBF, 0x20, 0x20, 0x00, 0x00, /* mov edi,0x2020 */
            0xB9, 0x02, 0x00, 0x00, 0x00, /* mov ecx,2 */
            0xF3, 0xA5,                   /* rep movsd */
            0xF4
        };
        const uint32_t source[] = {0x12345678u, 0x90ABCDEFu};
        uint32_t copied[2] = {0, 0};
        assert(tcw_memory_write(&m, 0x2000, source, sizeof(source)) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, rep_movsd_program, sizeof(rep_movsd_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ESI] == 0x2008u);
        assert(c.registers[TCW_EDI] == 0x2028u);
        assert(tcw_memory_read(&m, 0x2020, copied, sizeof(copied)) == TCW_MEMORY_OK);
        assert(copied[0] == source[0] && copied[1] == source[1]);
    }

    {
        const uint8_t rep_stosd_program[] = {
            0xB8, 0xDD, 0xCC, 0xBB, 0xAA, /* mov eax,0xaabbccdd */
            0xBF, 0x20, 0x20, 0x00, 0x00, /* mov edi,0x2020 */
            0xB9, 0x02, 0x00, 0x00, 0x00, /* mov ecx,2 */
            0xF3, 0xAB,                   /* rep stosd */
            0xF4
        };
        uint32_t first = 0, second = 0;
        put(&m, 0x1FE0, rep_stosd_program, sizeof(rep_stosd_program));
        tcw_cpu_init(&c, 0x1FF0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EDI] == 0x2028u);
        assert(tcw_memory_read(&m, 0x2020, &first, 4) == TCW_MEMORY_OK);
        assert(tcw_memory_read(&m, 0x2024, &second, 4) == TCW_MEMORY_OK);
        assert(first == 0xAABBCCDDu && second == 0xAABBCCDDu);
    }

    {
        const uint8_t direction_program[] = {
            0xBE, 0x02, 0x20, 0x00, 0x00, /* mov esi,0x2002 */
            0xBF, 0x32, 0x20, 0x00, 0x00, /* mov edi,0x2032 */
            0xFD,                         /* std */
            0xA4,                         /* movsb */
            0xFC,                         /* cld */
            0xF4
        };
        uint8_t copied = 0;
        const uint8_t source[] = {0x61, 0x62, 0x63};
        assert(tcw_memory_write(&m, 0x2000, source, sizeof(source)) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, direction_program, sizeof(direction_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ESI] == 0x2001u);
        assert(c.registers[TCW_EDI] == 0x2031u);
        assert(!(c.eflags & TCW_EFLAGS_DF));
        assert(tcw_memory_read(&m, 0x2032, &copied, 1) == TCW_MEMORY_OK);
        assert(copied == 0x63u);
    }

    {
        const uint8_t repne_scasb_program[] = {
            0xB8, 0x42, 0x00, 0x00, 0x00, /* AL=0x42 */
            0xBF, 0x00, 0x20, 0x00, 0x00, /* mov edi,0x2000 */
            0xB9, 0x03, 0x00, 0x00, 0x00, /* mov ecx,3 */
            0xF2, 0xAE,                   /* repne scasb */
            0xF4
        };
        const uint8_t bytes[] = {0x11, 0x42, 0x33};
        assert(tcw_memory_write(&m, 0x2000, bytes, sizeof(bytes)) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, repne_scasb_program, sizeof(repne_scasb_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ECX] == 1u);
        assert(c.registers[TCW_EDI] == 0x2002u);
        assert(c.eflags & TCW_EFLAGS_ZF);
    }

    {
        const uint8_t repe_cmpsb_program[] = {
            0xBE, 0x00, 0x20, 0x00, 0x00, /* mov esi,0x2000 */
            0xBF, 0x10, 0x20, 0x00, 0x00, /* mov edi,0x2010 */
            0xB9, 0x03, 0x00, 0x00, 0x00, /* mov ecx,3 */
            0xF3, 0xA6,                   /* repe cmpsb */
            0xF4
        };
        const uint8_t left[] = {1, 2, 3};
        const uint8_t right[] = {1, 9, 3};
        assert(tcw_memory_write(&m, 0x2000, left, sizeof(left)) == TCW_MEMORY_OK);
        assert(tcw_memory_write(&m, 0x2010, right, sizeof(right)) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, repe_cmpsb_program, sizeof(repe_cmpsb_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ECX] == 1u);
        assert(c.registers[TCW_ESI] == 0x2002u);
        assert(c.registers[TCW_EDI] == 0x2012u);
        assert(!(c.eflags & TCW_EFLAGS_ZF));
    }

    {
        const uint8_t lodsb_program[] = {
            0xBE, 0x00, 0x20, 0x00, 0x00, /* mov esi,0x2000 */
            0xB9, 0x02, 0x00, 0x00, 0x00, /* mov ecx,2 */
            0xF3, 0xAC,                   /* rep lodsb */
            0xF4
        };
        const uint8_t bytes[] = {0x31, 0x82};
        assert(tcw_memory_write(&m, 0x2000, bytes, sizeof(bytes)) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, lodsb_program, sizeof(lodsb_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert((c.registers[TCW_EAX] & 0xFFu) == 0x82u);
        assert(c.registers[TCW_ESI] == 0x2002u);
        assert(c.registers[TCW_ECX] == 0u);
    }

    {
        const uint8_t byte_compare_flags[] = {
            0xB8, 0x80, 0x00, 0x00, 0x00, /* AL=0x80 */
            0xBF, 0x00, 0x20, 0x00, 0x00, /* mov edi,0x2000 */
            0xAE,                         /* scasb */
            0xF4
        };
        uint8_t zero = 0;
        assert(tcw_memory_write(&m, 0x2000, &zero, 1) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, byte_compare_flags, sizeof(byte_compare_flags));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.eflags & TCW_EFLAGS_SF);
        assert(!(c.eflags & TCW_EFLAGS_CF));
        assert(!(c.eflags & TCW_EFLAGS_OF));
    }

    {
        const uint8_t xchg_program[] = {
            0xB8, 0x11, 0x22, 0x33, 0x44, /* mov eax,0x44332211 */
            0xB9, 0x00, 0x20, 0x00, 0x00, /* mov ecx,0x2000 */
            0x87, 0x01,                   /* xchg [ecx],eax */
            0x86, 0x21,                   /* xchg [ecx],ah */
            0xF4
        };
        uint32_t memory_value = 0;
        assert(tcw_memory_write(&m, 0x2000, &(uint32_t){0x12345678u}, 4) == TCW_MEMORY_OK);
        put(&m, 0x1FE0, xchg_program, sizeof(xchg_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 0x12341178u);
        assert(tcw_memory_read(&m, 0x2000, &memory_value, 4) == TCW_MEMORY_OK);
        assert(memory_value == 0x44332256u);
    }

    {
        const uint8_t flags_stack_program[] = {
            0xB8, 0x00, 0x00, 0x00, 0x00, /* mov eax,0 */
            0x2D, 0x01, 0x00, 0x00, 0x00, /* sub eax,1: CF=1 */
            0xFD,                         /* std */
            0x9C,                         /* pushfd */
            0xFC,                         /* cld */
            0x3D, 0x00, 0x00, 0x00, 0x00, /* cmp eax,0: clear CF/DF */
            0x9D,                         /* popfd */
            0xF4
        };
        put(&m, 0x1FE0, flags_stack_program, sizeof(flags_stack_program));
        tcw_cpu_init(&c, 0x1FE0);
        c.registers[TCW_ESP] = 0x2FF0;
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ESP] == 0x2FF0u);
        assert(c.eflags & TCW_EFLAGS_CF);
        assert(c.eflags & TCW_EFLAGS_DF);
        assert(c.eflags & TCW_EFLAGS_SF);
    }

    {
        const uint8_t carry_control_program[] = {
            0xF9, /* stc */
            0xF5, /* cmc */
            0xF5, /* cmc */
            0xF8, /* clc */
            0xF4
        };
        put(&m, 0x1FE0, carry_control_program, sizeof(carry_control_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
        assert(!(c.eflags & TCW_EFLAGS_CF));
    }

    {
        const uint8_t immediate_push_program[] = {
            0x68, 0x78, 0x56, 0x34, 0x12, /* push 0x12345678 */
            0x6A, 0xFE,                   /* push -2 */
            0x5B,                         /* pop ebx */
            0x5A,                         /* pop edx */
            0xF4
        };
        put(&m, 0x1FE0, immediate_push_program, sizeof(immediate_push_program));
        tcw_cpu_init(&c, 0x1FE0);
        c.registers[TCW_ESP] = 0x2FF0;
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EBX] == 0xFFFFFFFEu);
        assert(c.registers[TCW_EDX] == 0x12345678u);
        assert(c.registers[TCW_ESP] == 0x2FF0u);
    }

    {
        const uint8_t accumulator_xchg_program[] = {
            0xB8, 0x11, 0x22, 0x33, 0x44, /* mov eax,0x44332211 */
            0xB9, 0x55, 0x66, 0x77, 0x88, /* mov ecx,0x88776655 */
            0x91,                         /* xchg eax,ecx */
            0x90,                         /* nop */
            0xF4
        };
        put(&m, 0x1FE0, accumulator_xchg_program, sizeof(accumulator_xchg_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 0x88776655u);
        assert(c.registers[TCW_ECX] == 0x44332211u);
    }

    {
        const uint8_t pusha_popa_program[] = {
            0xB8, 0x01, 0x00, 0x00, 0x00,
            0xB9, 0x02, 0x00, 0x00, 0x00,
            0xBA, 0x03, 0x00, 0x00, 0x00,
            0xBB, 0x04, 0x00, 0x00, 0x00,
            0x60,                         /* pusha */
            0xB8, 0xAA, 0x00, 0x00, 0x00,
            0x61,                         /* popa */
            0xF4
        };
        put(&m, 0x1FE0, pusha_popa_program, sizeof(pusha_popa_program));
        tcw_cpu_init(&c, 0x1FE0);
        c.registers[TCW_ESP] = 0x2FF0;
        c.registers[TCW_EBP] = 0x55;
        c.registers[TCW_ESI] = 0x66;
        c.registers[TCW_EDI] = 0x77;
        assert(tcw_cpu_run(&c, &m, 48) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 1u);
        assert(c.registers[TCW_ECX] == 2u);
        assert(c.registers[TCW_EDX] == 3u);
        assert(c.registers[TCW_EBX] == 4u);
        assert(c.registers[TCW_EBP] == 0x55u);
        assert(c.registers[TCW_ESI] == 0x66u);
        assert(c.registers[TCW_EDI] == 0x77u);
        assert(c.registers[TCW_ESP] == 0x2FF0u);
    }

    {
        const uint8_t sign_extension_program[] = {
            0xB8, 0x00, 0x00, 0x00, 0x80, /* eax=INT_MIN */
            0x99,                         /* cdq */
            0xB8, 0xFE, 0xFF, 0xFF, 0xFF, /* eax=-2 */
            0x98,                         /* cwde from AX */
            0xF4
        };
        put(&m, 0x1FE0, sign_extension_program, sizeof(sign_extension_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EDX] == 0xFFFFFFFFu);
        assert(c.registers[TCW_EAX] == 0xFFFFFFFEu);
    }

    {
        const uint8_t bswap_nop_program[] = {
            0xB9, 0x12, 0x34, 0x56, 0x78, /* mov ecx,0x78563412 */
            0x0F, 0xC9,                   /* bswap ecx */
            0xB8, 0x00, 0x20, 0x00, 0x00, /* eax=0x2000 */
            0x0F, 0x1F, 0x00,             /* nop dword [eax] */
            0xF4
        };
        put(&m, 0x1FE0, bswap_nop_program, sizeof(bswap_nop_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ECX] == 0x12345678u);
    }

    {
        const uint8_t loop_program[] = {
            0xB9, 0x03, 0x00, 0x00, 0x00, /* mov ecx,3 */
            0x31, 0xC0,                   /* xor eax,eax */
            0x40,                         /* inc eax */
            0xE2, 0xFD,                   /* loop back to inc */
            0xF4
        };
        put(&m, 0x1FE0, loop_program, sizeof(loop_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 3u);
        assert(c.registers[TCW_ECX] == 0u);
    }

    {
        const uint8_t jecxz_program[] = {
            0x31, 0xC9,                   /* xor ecx,ecx */
            0xE3, 0x05,                   /* jecxz over mov */
            0xB8, 0x01, 0x00, 0x00, 0x00,
            0xBB, 0x2A, 0x00, 0x00, 0x00,
            0xF4
        };
        put(&m, 0x1FE0, jecxz_program, sizeof(jecxz_program));
        tcw_cpu_init(&c, 0x1FE0);
        assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
        assert(c.registers[TCW_EAX] == 0u);
        assert(c.registers[TCW_EBX] == 42u);
    }

    {
        const uint8_t setcc_program[] = {
            0xB8, 0x05, 0x00, 0x00, 0x00, /* mov eax,5 */
            0x83, 0xF8, 0x05,             /* cmp eax,5 */
            0x0F, 0x94, 0xC3,             /* sete bl */
            0x0F, 0x95, 0xC4,             /* setne ah */
            0x0F, 0x9F, 0x05, 0x00, 0x20, 0x00, 0x00, /* setg byte [0x2000] */
            0xF4
        };
        uint8_t byte_value = 0;
        byte_value = 0xFFu;
        assert(tcw_memory_write(&m, 0x2000, &byte_value, 1) == TCW_MEMORY_OK);
        put(&m, 0x1FC0, setcc_program, sizeof(setcc_program));
        tcw_cpu_init(&c, 0x1FC0);
        assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
        assert((c.registers[TCW_EBX] & 0xFFu) == 1u);
        assert((c.registers[TCW_EAX] >> 8 & 0xFFu) == 0u);
        assert(tcw_memory_read(&m, 0x2000, &byte_value, 1) == TCW_MEMORY_OK);
        assert(byte_value == 0u);
    }

    put(&m, 0x1E00, lea_program, sizeof(lea_program));
    tcw_cpu_init(&c, 0x1E00);
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == 0x2040u);
    assert(c.registers[TCW_ECX] == 0x3000u);

    put(&m, 0x1B00, div_program, sizeof(div_program));
    tcw_cpu_init(&c, 0x1B00);
    assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == (uint32_t)-14);
    assert(c.registers[TCW_EDX] == (uint32_t)-2);

    {
        const uint8_t divide_zero[] = {
            0xB8, 0x01, 0x00, 0x00, 0x00,
            0xBB, 0x00, 0x00, 0x00, 0x00,
            0xF7, 0xF3
        };
        put(&m, 0x1C00, divide_zero, sizeof(divide_zero));
        tcw_cpu_init(&c, 0x1C00);
        assert(tcw_cpu_run(&c, &m, 8) == TCW_CPU_E_DIVIDE);
        assert(c.eip == 0x1C00);
    }

    {
        const uint8_t divide_overflow[] = {
            0xBA, 0x01, 0x00, 0x00, 0x00,
            0xB8, 0x00, 0x00, 0x00, 0x00,
            0xBB, 0x01, 0x00, 0x00, 0x00,
            0xF7, 0xF3
        };
        put(&m, 0x1D00, divide_overflow, sizeof(divide_overflow));
        tcw_cpu_init(&c, 0x1D00);
        assert(tcw_cpu_run(&c, &m, 8) == TCW_CPU_E_DIVIDE);
        assert(c.eip == 0x1D00);
    }

    put(&m, 0x1400, parity_program, sizeof(parity_program));
    tcw_cpu_init(&c, 0x1400);
    assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EBX] == 0);
    assert(c.eflags & TCW_EFLAGS_PF);

    put(&m, 0x1500, flags_program, sizeof(flags_program));
    tcw_cpu_init(&c, 0x1500);
    assert(tcw_cpu_run(&c, &m, 32) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == 0);
    assert(c.registers[TCW_EBX] == 0);
    assert(c.eflags & TCW_EFLAGS_CF);
    assert(c.eflags & TCW_EFLAGS_ZF);

    put(&m, 0x1200, syscall_program, sizeof(syscall_program));
    tcw_cpu_init(&c, 0x1200);
    c.registers[TCW_EAX] = 4;
    c.registers[TCW_EBX] = 1;
    c.registers[TCW_ECX] = 0x2200;
    c.registers[TCW_EDX] = 12;
    c.registers[TCW_ESI] = 0x1234;
    c.registers[TCW_EDI] = 0x5678;
    c.registers[TCW_EBP] = 0x9ABC;
    assert(tcw_cpu_step(&c, &m) == TCW_CPU_SYSCALL);
    assert(c.eip == 0x1202);
    assert(c.registers[TCW_EAX] == 4 && c.registers[TCW_EBX] == 1);
    assert(c.registers[TCW_ECX] == 0x2200 && c.registers[TCW_EDX] == 12);
    assert(c.registers[TCW_ESI] == 0x1234 && c.registers[TCW_EDI] == 0x5678);
    assert(c.registers[TCW_EBP] == 0x9ABC);

    tcw_cpu_init(&c, 0x1800);
    assert(tcw_cpu_step(&c, &m) == TCW_CPU_E_OPCODE);

    {
        const uint8_t zero_count_rep_program[] = {
            0xF3, 0xA4, /* rep movsb: ECX=0 must perform no memory access */
            0xF4
        };
        uint32_t original_flags;
        put(&m, 0x1FE0, zero_count_rep_program,
            sizeof(zero_count_rep_program));
        tcw_cpu_init(&c, 0x1FE0);
        c.registers[TCW_ECX] = 0;
        c.registers[TCW_ESI] = 0xFFFFFFFFu;
        c.registers[TCW_EDI] = 0xFFFFFFFFu;
        c.eflags |= TCW_EFLAGS_CF | TCW_EFLAGS_ZF | TCW_EFLAGS_DF;
        original_flags = c.eflags;
        assert(tcw_cpu_run(&c, &m, 8) == TCW_CPU_HALTED);
        assert(c.registers[TCW_ECX] == 0);
        assert(c.registers[TCW_ESI] == 0xFFFFFFFFu);
        assert(c.registers[TCW_EDI] == 0xFFFFFFFFu);
        assert(c.eflags == original_flags);
    }

    {
        const uint8_t zero_count_shift_program[] = {
            0xC1, 0x25, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, /* shl dword [0xffffffff],0 */
            0xF4
        };
        uint32_t original_flags;
        put(&m, 0x1FE0, zero_count_shift_program,
            sizeof(zero_count_shift_program));
        tcw_cpu_init(&c, 0x1FE0);
        c.eflags |= TCW_EFLAGS_CF | TCW_EFLAGS_ZF | TCW_EFLAGS_DF;
        original_flags = c.eflags;
        assert(tcw_cpu_run(&c, &m, 8) == TCW_CPU_HALTED);
        assert(c.eflags == original_flags);
    }

    tcw_memory_destroy(&m);
    puts("CPU tests passed");
    return 0;
}
