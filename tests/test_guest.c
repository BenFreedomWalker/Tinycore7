#include "image.h"
#include "loader.h"
#include "syscall.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct output_state {
    unsigned char bytes[16];
    size_t size;
};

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

int main(int argc, char **argv)
{
    enum { STACK_BASE = 0xBFFFE000 };
    FILE *file;
    unsigned char *elf_file;
    long elf_size;
    struct tcw_elf_loaded_image image;
    struct tcw_memory memory;
    struct tcw_cpu cpu;
    struct tcw_syscall_state state = {0};
    struct output_state output = {{0}, 0};
    struct tcw_syscall_host host = {0};
    int rc;

    if (argc != 2) {
        fprintf(stderr, "usage: %s guest-elf\\n", argv[0]);
        return 1;
    }
    file = fopen(argv[1], "rb");
    if (!file) {
        perror("open guest ELF");
        return 1;
    }
    if (fseek(file, 0, SEEK_END) != 0 ||
        (elf_size = ftell(file)) <= 0 ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        fputs("cannot size guest ELF\\n", stderr);
        return 1;
    }
    elf_file = (unsigned char *)malloc((size_t)elf_size);
    if (!elf_file ||
        fread(elf_file, 1, (size_t)elf_size, file) != (size_t)elf_size) {
        free(elf_file);
        fclose(file);
        fputs("cannot read guest ELF\\n", stderr);
        return 1;
    }
    fclose(file);

    memset(&image, 0, sizeof(image));
    rc = tcw_elf_load(elf_file, (size_t)elf_size, 0, NULL, &image);
    free(elf_file);
    if (rc != TCW_LOAD_OK) {
        fprintf(stderr, "ELF load failed: %s (%d)\\n",
                tcw_elf_load_error(rc), rc);
        return 2;
    }

    host.write = guest_write;
    host.context = &output;

    if (tcw_memory_init(&memory, 32) != TCW_MEMORY_OK) {
        tcw_elf_unload(NULL, &image);
        return 3;
    }
    if (tcw_elf_map_image(&image, &memory) != TCW_IMAGE_OK) {
        tcw_memory_destroy(&memory);
        tcw_elf_unload(NULL, &image);
        return 4;
    }
    if (tcw_memory_map(&memory, STACK_BASE, 4096,
                       TCW_MEM_READ | TCW_MEM_WRITE) != TCW_MEMORY_OK) {
        tcw_memory_destroy(&memory);
        tcw_elf_unload(NULL, &image);
        return 5;
    }

    tcw_cpu_init(&cpu, (uint32_t)image.entry);
    cpu.registers[TCW_ESP] = STACK_BASE + 4096;
    rc = tcw_guest_run(&cpu, &memory, &host, &state, 64);
    if (rc != TCW_GUEST_EXITED) {
        fprintf(stderr, "guest did not exit: rc=%d eip=%08x eax=%08x\\n",
                rc, cpu.eip, cpu.registers[TCW_EAX]);
        tcw_memory_destroy(&memory);
        tcw_elf_unload(NULL, &image);
        return 6;
    }
    if (!state.exited || state.exit_status != 7 ||
        output.size != 5 || memcmp(output.bytes, "hello", 5) != 0) {
        fprintf(stderr, "guest result mismatch: exited=%d status=%d output=%lu\\n",
                state.exited, state.exit_status, (unsigned long)output.size);
        tcw_memory_destroy(&memory);
        tcw_elf_unload(NULL, &image);
        return 7;
    }

    tcw_memory_destroy(&memory);
    tcw_elf_unload(NULL, &image);
    puts("compiler-built i386 ELF execution integration passed");
    return 0;
}
