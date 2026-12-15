#include "image.h"
#include "loader.h"
#include "syscall.h"

#include <stdio.h>
#include <string.h>

struct output_state {
    unsigned char bytes[16];
    size_t size;
};

static void put16(unsigned char *p, unsigned value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void put32(unsigned char *p, unsigned long value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

static void make_guest_elf(unsigned char *elf, size_t size)
{
    unsigned char *ph;
    const unsigned char code[] = {
        0xB8, 0x04, 0x00, 0x00, 0x00,
        0xBB, 0x01, 0x00, 0x00, 0x00,
        0xB9, 0x00, 0x82, 0x04, 0x08,
        0xBA, 0x05, 0x00, 0x00, 0x00,
        0xCD, 0x80,
        0xB8, 0x01, 0x00, 0x00, 0x00,
        0xBB, 0x07, 0x00, 0x00, 0x00,
        0xCD, 0x80
    };
    memset(elf, 0, size);
    memcpy(elf, "\177ELF", 4);
    elf[4] = TCW_ELFCLASS32;
    elf[5] = 1;
    elf[6] = 1;
    put16(elf + 16, 2); /* ET_EXEC */
    put16(elf + 18, TCW_EM_386);
    put32(elf + 20, 1);
    put32(elf + 24, 0x08048100);
    put32(elf + 28, 52);
    put16(elf + 40, 52);
    put16(elf + 42, 32);
    put16(elf + 44, 1);
    ph = elf + 52;
    put32(ph, 1);          /* PT_LOAD */
    put32(ph + 4, 0x100);  /* file offset */
    put32(ph + 8, 0x08048000);
    put32(ph + 16, 0x106); /* code + message */
    put32(ph + 20, 0x1000);
    put32(ph + 24, 7);     /* R | W | X */
    put32(ph + 28, 1);
    memcpy(elf + 0x100, code, sizeof(code));
    memcpy(elf + 0x200, "hello", 5);
}

static int64_t guest_write(int fd, const void *buffer, size_t count,
                           void *context)
{
    struct output_state *out = (struct output_state *)context;
    if (fd != 1) return -9;
    if (count > sizeof(out->bytes) - out->size) return -5;
    memcpy(out->bytes + out->size, buffer, count);
    out->size += count;
    return (int64_t)count;
}

int main(void)
{
    enum { IMAGE_BASE = 0x08048000, STACK_BASE = 0xBFFFE000 };
    unsigned char backing[4096] = {0};
    const unsigned char program[] = {
        0xB8, 0x04, 0x00, 0x00, 0x00, /* write */
        0xBB, 0x01, 0x00, 0x00, 0x00, /* stdout */
        0xB9, 0x00, 0x81, 0x04, 0x08, /* message at IMAGE_BASE+0x100 */
        0xBA, 0x05, 0x00, 0x00, 0x00,
        0xCD, 0x80,
        0xB8, 0x01, 0x00, 0x00, 0x00, /* exit */
        0xBB, 0x07, 0x00, 0x00, 0x00,
        0xCD, 0x80
    };
    static const unsigned char message[] = "hello";
    struct tcw_elf_segment segment = {
        IMAGE_BASE, sizeof(backing), sizeof(backing),
        TCW_ELF_SEG_READ | TCW_ELF_SEG_WRITE | TCW_ELF_SEG_EXEC
    };
    struct tcw_elf_loaded_image image;
    struct tcw_memory memory;
    struct tcw_cpu cpu;
    struct tcw_syscall_state state = {0};
    struct output_state output = {{0}, 0};
    struct tcw_syscall_host host = {0};

    memcpy(backing, program, sizeof(program));
    memcpy(backing + 0x100, message, sizeof(message));
    memset(&image, 0, sizeof(image));
    image.memory = backing;
    image.memory_size = sizeof(backing);
    image.guest_base = IMAGE_BASE;
    image.entry = IMAGE_BASE;
    image.segment_count = 1;
    image.segments = &segment;
    host.write = guest_write;
    host.context = &output;

    if (tcw_memory_init(&memory, 32) != TCW_MEMORY_OK) return 1;
    if (tcw_elf_map_image(&image, &memory) != TCW_IMAGE_OK) return 2;
    if (tcw_memory_map(&memory, STACK_BASE, 4096,
                       TCW_MEM_READ | TCW_MEM_WRITE) != TCW_MEMORY_OK) return 3;
    tcw_cpu_init(&cpu, (uint32_t)image.entry);
    cpu.registers[TCW_ESP] = STACK_BASE + 4096;

    if (tcw_guest_run(&cpu, &memory, &host, &state, 64) != TCW_GUEST_EXITED) {
        fprintf(stderr, "guest did not exit: eip=%08x eax=%08x\n",
                cpu.eip, cpu.registers[TCW_EAX]);
        tcw_memory_destroy(&memory);
        return 4;
    }
    if (!state.exited || state.exit_status != 7 ||
        output.size != 5 || memcmp(output.bytes, "hello", 5) != 0) {
        fprintf(stderr, "guest result mismatch: exited=%d status=%d output=%lu\n",
                state.exited, state.exit_status, (unsigned long)output.size);
        tcw_memory_destroy(&memory);
        return 5;
    }

    tcw_memory_destroy(&memory);
    puts("ELF image to guest execution integration passed");
    return 0;
}
