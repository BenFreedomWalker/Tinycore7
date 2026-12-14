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
    const uint8_t program[] = {
        0xB8, 0x05, 0x00, 0x00, 0x00, /* mov eax,5 */
        0x05, 0x03, 0x00, 0x00, 0x00, /* add eax,3 */
        0x3D, 0x08, 0x00, 0x00, 0x00, /* cmp eax,8 */
        0x75, 0x02,                   /* jnz skip (not taken) */
        0xBB, 0x2A, 0x00, 0x00, 0x00, /* mov ebx,42 */
        0xF4                          /* hlt */
    };
    assert(tcw_memory_init(&m, 32) == TCW_MEMORY_OK);
    assert(tcw_memory_map(&m, 0x1000, 0x1000,
                          TCW_MEM_READ | TCW_MEM_WRITE | TCW_MEM_EXEC) == TCW_MEMORY_OK);
    put(&m, 0x1000, program, sizeof(program));
    tcw_cpu_init(&c, 0x1000);
    assert(tcw_cpu_run(&c, &m, 16) == TCW_CPU_HALTED);
    assert(c.registers[TCW_EAX] == 8);
    assert(c.registers[TCW_EBX] == 42);
    assert(c.eflags & TCW_EFLAGS_ZF);
    assert(c.eip == 0x1017);

    tcw_cpu_init(&c, 0x1000);
    assert(tcw_cpu_step(&c, &m) == TCW_CPU_OK);
    assert(c.registers[TCW_EAX] == 5 && c.eip == 0x1005);

    tcw_cpu_init(&c, 0x1000);
    c.eip = 0x1800;
    assert(tcw_cpu_step(&c, &m) == TCW_CPU_E_OPCODE ||
           tcw_cpu_step(&c, &m) == TCW_CPU_E_OPCODE);

    tcw_memory_destroy(&m);
    puts("CPU tests passed");
    return 0;
}
