#include "syscall.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct io_state {
    const unsigned char *input;
    size_t input_size;
    size_t input_offset;
    unsigned char output[64];
    size_t output_size;
};

static int64_t host_read(int fd, void *buffer, size_t count, void *context)
{
    struct io_state *io = (struct io_state *)context;
    size_t available;
    if (fd != 0) return -9;
    available = io->input_size - io->input_offset;
    if (count > available) count = available;
    memcpy(buffer, io->input + io->input_offset, count);
    io->input_offset += count;
    return (int64_t)count;
}

static int64_t host_write(int fd, const void *buffer, size_t count,
                          void *context)
{
    struct io_state *io = (struct io_state *)context;
    if (fd != 1) return -9;
    if (count > sizeof(io->output) - io->output_size) return -5;
    memcpy(io->output + io->output_size, buffer, count);
    io->output_size += count;
    return (int64_t)count;
}

static int host_open(const char *path, uint32_t flags, uint32_t mode,
                      void *context)
{
    (void)context;
    if (strcmp(path, "/etc/passwd") != 0 || flags != 0 || mode != 0)
        return -2;
    return 7;
}

static int host_close(int fd, void *context)
{
    (void)context;
    return (fd == 7 || fd == 10 || fd == 11) ? 0 : -9;
}

static int host_dup(int old_fd, int new_fd, void *context)
{
    (void)context;
    if (old_fd != 7) return -9;
    return new_fd < 0 ? 8 : new_fd;
}

static int mock_fcntl(int fd, uint32_t command, uint32_t argument,
                         void *context)
{
    (void)context;
    if (fd != 7) return -9;
    if (command == 1) return 1;
    if (command == 2) return argument == 1u ? 0 : -22;
    if (command == 3) return 0x8000;
    if (command == 4) return 0;
    if (command == 0 || command == 1030) return 8;
    return -22;
}

static int host_truncate(int fd, uint32_t length, void *context)
{
    (void)context;
    return fd == 7 && length == 1234u ? 0 : -9;
}

static int host_sync(int fd, void *context)
{
    (void)context;
    return fd == 7 ? 0 : -9;
}

static int host_pipe(int descriptors[2], void *context)
{
    (void)context;
    descriptors[0] = 10;
    descriptors[1] = 11;
    return 0;
}

static int host_pipe2(int descriptors[2], uint32_t flags, void *context)
{
    (void)context;
    if (flags & ~(0x800u | 0x80000u)) return -22;
    descriptors[0] = 10;
    descriptors[1] = 11;
    return 0;
}

static int host_stat64(const char *path, void *buffer, void *context)
{
    (void)context;
    if (strcmp(path, "/etc/passwd") != 0) return -2;
    memset(buffer, 0, 96);
    ((unsigned char *)buffer)[16] = 0xA4;
    return 0;
}

static int host_fstat64(int fd, void *buffer, void *context)
{
    (void)context;
    if (fd != 7) return -9;
    memset(buffer, 0, 96);
    ((unsigned char *)buffer)[16] = 0xB6;
    return 0;
}

static int host_access(const char *path, uint32_t mode, void *context)
{
    (void)context;
    if (strcmp(path, "/etc/passwd") != 0 || mode != 4u) return -13;
    return 0;
}


static int host_rename(const char *old_path, const char *new_path,
                         void *context)
{
    (void)context;
    return strcmp(old_path, "/tmp/old") == 0 &&
           strcmp(new_path, "/tmp/newname") == 0 ? 0 : -2;
}

static int host_unlink(const char *path, void *context)
{
    (void)context;
    return strcmp(path, "/tmp/file") == 0 ? 0 : -2;
}

static int host_mkdir(const char *path, uint32_t mode, void *context)
{
    (void)context;
    return strcmp(path, "/tmp/new") == 0 && mode == 0755u ? 0 : -17;
}

static int host_rmdir(const char *path, void *context)
{
    (void)context;
    return strcmp(path, "/tmp/empty") == 0 ? 0 : -39;
}

static int host_chdir(const char *path, void *context)
{
    (void)context;
    return strcmp(path, "/tmp") == 0 ? 0 : -2;
}

static int64_t host_getcwd(char *buffer, size_t size, void *context)
{
    const char cwd[] = "/tmp";
    (void)context;
    if (size < sizeof(cwd)) return -34;
    memcpy(buffer, cwd, sizeof(cwd));
    return sizeof(cwd);
}

static int64_t host_getcwd_oversized(char *buffer, size_t size, void *context)
{
    (void)buffer;
    (void)size;
    (void)context;
    return 4097;
}

static int64_t host_getdents64(int fd, void *buffer, size_t count,
                               void *context)
{
    unsigned char *out = (unsigned char *)buffer;
    (void)context;
    if (fd != 8) return -9;
    if (count < 32) return -22;
    memset(out, 0, 32);
    out[16] = 32;
    out[18] = 8; /* DT_REG */
    memcpy(out + 19, "entry", 6);
    return 32;
}

static int64_t host_seek(int fd, int32_t offset, uint32_t whence,
                         void *context)
{
    (void)context;
    if (fd != 7 || whence > 2u) return -9;
    if (whence == 0) return offset;
    if (whence == 1) return 10 + offset;
    return 100 + offset;
}

int main(void)
{
    struct tcw_memory memory;
    struct tcw_cpu cpu;
    struct tcw_syscall_state state = {0, 0};
    struct io_state io = {
        (const unsigned char *)"abc", 3, 0, {0}, 0
    };
    struct tcw_syscall_host host = {
        host_read, host_write, host_open, host_close, host_dup, host_seek, host_access,
        host_stat64, host_fstat64, host_getdents64, host_chdir, host_getcwd,
        host_unlink, host_mkdir, host_rmdir, host_rename, host_sync, host_pipe, host_truncate, &io
    };
    host.fcntl = mock_fcntl;
    host.pipe2 = host_pipe2;
    const unsigned char message[] = "hello";
    unsigned char received[3];

    assert(tcw_memory_init(&memory, 32) == TCW_MEMORY_OK);
    assert(tcw_memory_map(&memory, 0x1000, 0x1000,
                          TCW_MEM_READ | TCW_MEM_WRITE | TCW_MEM_EXEC) == TCW_MEMORY_OK);
    assert(tcw_memory_write(&memory, 0x1100, message, 5) == TCW_MEMORY_OK);

    tcw_cpu_init(&cpu, 0);
    cpu.registers[TCW_EAX] = 4;
    cpu.registers[TCW_EBX] = 1;
    cpu.registers[TCW_ECX] = 0x1100;
    cpu.registers[TCW_EDX] = 5;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 5);
    assert(io.output_size == 5);
    assert(memcmp(io.output, "hello", 5) == 0);

    cpu.registers[TCW_EAX] = 3;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0x1200;
    cpu.registers[TCW_EDX] = 3;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 3);
    assert(tcw_memory_read(&memory, 0x1200, received, sizeof(received)) == TCW_MEMORY_OK);
    assert(memcmp(received, "abc", 3) == 0);

    cpu.registers[TCW_EAX] = 4;
    cpu.registers[TCW_EBX] = 1;
    cpu.registers[TCW_ECX] = 0x1FFF;
    cpu.registers[TCW_EDX] = 2;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* fcntl is dispatched with the descriptor, command, and argument. */
    cpu.registers[TCW_EAX] = 55;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 1;
    cpu.registers[TCW_EDX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 1);
    cpu.registers[TCW_EAX] = 55;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 3;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0x8000u);
    cpu.registers[TCW_EAX] = 55;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 2;
    cpu.registers[TCW_EDX] = 1;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 55;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 999;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);

    /* brk grows, shrinks, and releases its dedicated heap region. */
    assert(tcw_syscall_set_heap(&state, 0x3000, 0x8000) == TCW_SYSCALL_OK);
    cpu.registers[TCW_EAX] = 45;
    cpu.registers[TCW_EBX] = 0x3100;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0x3100);
    assert(tcw_memory_write(&memory, 0x3000, "heap", 4) == TCW_MEMORY_OK);
    cpu.registers[TCW_EAX] = 45;
    cpu.registers[TCW_EBX] = 0x4100;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0x4100);
    assert(tcw_memory_read(&memory, 0x3000, received, 3) == TCW_MEMORY_OK);
    assert(memcmp(received, "hea", 3) == 0);
    cpu.registers[TCW_EAX] = 45;
    cpu.registers[TCW_EBX] = 0x3050;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0x3050);
    cpu.registers[TCW_EAX] = 45;
    cpu.registers[TCW_EBX] = 0x4100;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(tcw_memory_read(&memory, 0x3100, received, 3) == TCW_MEMORY_OK);
    assert(received[0] == 0 && received[1] == 0 && received[2] == 0);
    cpu.registers[TCW_EAX] = 45;
    cpu.registers[TCW_EBX] = 0x3000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0x3000);
    assert(tcw_memory_read(&memory, 0x3000, received, 1) == TCW_MEMORY_E_NOT_MAPPED);


    /* mmap2 creates zeroed anonymous pages; munmap releases the exact mapping. */
    memset(&state, 0, sizeof(state));
    cpu.registers[TCW_EAX] = 192;
    cpu.registers[TCW_EBX] = 0x60000000;
    cpu.registers[TCW_ECX] = 5000;
    cpu.registers[TCW_EDX] = 3;
    cpu.registers[TCW_ESI] = 0x22;
    cpu.registers[TCW_EDI] = UINT32_MAX;
    cpu.registers[TCW_EBP] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0x60000000);
    {
        unsigned char zeroes[8];
        assert(tcw_memory_read(&memory, 0x60000000, zeroes,
                               sizeof(zeroes)) == TCW_MEMORY_OK);
        for (size_t i = 0; i < sizeof(zeroes); ++i) assert(zeroes[i] == 0);
        assert(tcw_memory_write(&memory, 0x60000000, "mapped", 6) ==
               TCW_MEMORY_OK);
        assert(tcw_memory_read(&memory, 0x60001000, zeroes, 1) ==
               TCW_MEMORY_OK);
        assert(zeroes[0] == 0);
    }
    cpu.registers[TCW_EAX] = 125;
    cpu.registers[TCW_EBX] = 0x60000000;
    cpu.registers[TCW_ECX] = 5000;
    cpu.registers[TCW_EDX] = 1;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    assert(tcw_memory_write(&memory, 0x60000000, "x", 1) ==
           TCW_MEMORY_E_PERMISSION);
    cpu.registers[TCW_EAX] = 125;
    cpu.registers[TCW_EBX] = 0x60000000;
    cpu.registers[TCW_ECX] = 5000;
    cpu.registers[TCW_EDX] = 3;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 91;
    cpu.registers[TCW_EBX] = 0x60000000;
    cpu.registers[TCW_ECX] = 5000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    assert(tcw_memory_read(&memory, 0x60000000, received, 1) ==
           TCW_MEMORY_E_NOT_MAPPED);

    /* Reject file-backed mappings and attempts to unmap non-mmap regions. */
    cpu.registers[TCW_EAX] = 192;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 4096;
    cpu.registers[TCW_EDX] = 3;
    cpu.registers[TCW_ESI] = 2;
    cpu.registers[TCW_EDI] = 0;
    cpu.registers[TCW_EBP] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);
    cpu.registers[TCW_EAX] = 91;
    cpu.registers[TCW_EBX] = 0x1000;
    cpu.registers[TCW_ECX] = 4096;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);


    /* Basic Linux identity calls and the i386 uname layout. */
    cpu.registers[TCW_EAX] = 20;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 1);
    cpu.registers[TCW_EAX] = 24;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 122;
    cpu.registers[TCW_EBX] = 0x1400;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        unsigned char utsname[390];
        assert(tcw_memory_read(&memory, 0x1400, utsname, sizeof(utsname)) ==
               TCW_MEMORY_OK);
        assert(strcmp((const char *)utsname, "Linux") == 0);
        assert(strcmp((const char *)utsname + 65, "tinycore7") == 0);
        assert(strcmp((const char *)utsname + 260, "i686") == 0);
    }
    cpu.registers[TCW_EAX] = 122;
    cpu.registers[TCW_EBX] = 0x9000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* open/close pass guest paths and descriptors through host callbacks. */
    assert(tcw_memory_write(&memory, 0x1500, "/etc/passwd", 12) ==
           TCW_MEMORY_OK);
    cpu.registers[TCW_EAX] = 5;
    cpu.registers[TCW_EBX] = 0x1500;
    cpu.registers[TCW_ECX] = 0;
    cpu.registers[TCW_EDX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 7);
    cpu.registers[TCW_EAX] = 6;
    cpu.registers[TCW_EBX] = 7;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);

    /* dup allocates the lowest free descriptor; dup2 selects its target. */
    cpu.registers[TCW_EAX] = 41;
    cpu.registers[TCW_EBX] = 7;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 8);
    cpu.registers[TCW_EAX] = 63;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 9;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 9);

    /* ftruncate changes the file length without changing guest memory. */
    cpu.registers[TCW_EAX] = 93;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 1234;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EBX] = 8;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -9);
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = UINT32_MAX;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);

    /* pipe returns a pair of guest descriptors in the supplied array. */
    cpu.registers[TCW_EAX] = 42;
    cpu.registers[TCW_EBX] = 0x1300;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        uint32_t pipe_fds[2] = {0, 0};
        assert(tcw_memory_read(&memory, 0x1300, pipe_fds,
                               sizeof(pipe_fds)) == TCW_MEMORY_OK);
        assert(pipe_fds[0] == 10 && pipe_fds[1] == 11);
    }
    cpu.registers[TCW_EAX] = 42;
    cpu.registers[TCW_EBX] = 0x3000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* setpgid accepts the existing process/group and rejects unknown IDs. */
    cpu.registers[TCW_EAX] = 57;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EBX] = 1;
    cpu.registers[TCW_ECX] = 2;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -3);
    cpu.registers[TCW_EBX] = 999;
    cpu.registers[TCW_ECX] = 1;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -3);

    /* PID 1 is already a process-group leader, so setsid fails with EPERM. */
    cpu.registers[TCW_EAX] = 66;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -1);

    /* The single guest process belongs to process group 1. */
    cpu.registers[TCW_EAX] = 65;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 1);
    cpu.registers[TCW_EAX] = 132;
    cpu.registers[TCW_EBX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 1);
    cpu.registers[TCW_EAX] = 132;
    cpu.registers[TCW_EBX] = 999;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -3);

    /* The single guest process belongs to session 1. */
    cpu.registers[TCW_EAX] = 147;
    cpu.registers[TCW_EBX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 1);
    cpu.registers[TCW_EAX] = 147;
    cpu.registers[TCW_EBX] = 999;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -3);

    /* Yield is a successful no-op while only one guest thread exists. */
    cpu.registers[TCW_EAX] = 158;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);

    /* The single-threaded guest process has thread ID 1. */
    cpu.registers[TCW_EAX] = 224;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 1);

    /* The guest has no supplemental groups; invalid negative sizes fail. */
    cpu.registers[TCW_EAX] = 80;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0x1400;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 205;
    cpu.registers[TCW_EBX] = 4;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 205;
    cpu.registers[TCW_EBX] = UINT32_MAX;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);

    /* umask returns the previous mask and stores only permission bits. */
    cpu.registers[TCW_EAX] = 60;
    cpu.registers[TCW_EBX] = 0027;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EBX] = 07777;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0027);
    assert(state.umask_value == 0777);

    /* getrlimit and ugetrlimit expose the guest's fixed i386 limits. */
    cpu.registers[TCW_EAX] = 76;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 0x1400;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        uint32_t limits[2] = {0, 0};
        assert(tcw_memory_read(&memory, 0x1400, limits,
                               sizeof(limits)) == TCW_MEMORY_OK);
        assert(limits[0] == 67 && limits[1] == 67);
    }
    cpu.registers[TCW_EAX] = 191;
    cpu.registers[TCW_EBX] = 4;
    cpu.registers[TCW_ECX] = 0x1408;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        uint32_t limits[2] = {1, 1};
        assert(tcw_memory_read(&memory, 0x1408, limits,
                               sizeof(limits)) == TCW_MEMORY_OK);
        assert(limits[0] == 0 && limits[1] == 0);
    }
    cpu.registers[TCW_EAX] = 76;
    cpu.registers[TCW_EBX] = 16;
    cpu.registers[TCW_ECX] = 0x1408;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);

    /* pipe2 forwards supported flags and rejects unknown flag bits. */
    cpu.registers[TCW_EAX] = 331;
    cpu.registers[TCW_EBX] = 0x1300;
    cpu.registers[TCW_ECX] = 0x800u | 0x80000u;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 331;
    cpu.registers[TCW_EBX] = 0x1300;
    cpu.registers[TCW_ECX] = 0x40000000u;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);

    /* fsync and fdatasync share the host durability operation. */
    cpu.registers[TCW_EAX] = 118;
    cpu.registers[TCW_EBX] = 7;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 148;
    cpu.registers[TCW_EBX] = 99;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -9);

    cpu.registers[TCW_EAX] = 41;
    cpu.registers[TCW_EBX] = 99;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -9);

    /* stat64 writes the fixed Linux i386 stat64 structure to guest memory. */
    cpu.registers[TCW_EAX] = 195;
    cpu.registers[TCW_EBX] = 0x1500;
    cpu.registers[TCW_ECX] = 0x1600;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        unsigned char stat_buffer[96];
        assert(tcw_memory_read(&memory, 0x1600, stat_buffer,
                               sizeof(stat_buffer)) == TCW_MEMORY_OK);
        assert(stat_buffer[16] == 0xA4);
    }
    cpu.registers[TCW_ECX] = 0x9000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* fstat64 obtains metadata from an open descriptor. */
    cpu.registers[TCW_EAX] = 197;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 0x1600;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        unsigned char stat_buffer[96];
        assert(tcw_memory_read(&memory, 0x1600, stat_buffer,
                               sizeof(stat_buffer)) == TCW_MEMORY_OK);
        assert(stat_buffer[16] == 0xB6);
    }
    cpu.registers[TCW_EBX] = 99;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -9);



    /* chdir and getcwd expose the guest working directory. */
    assert(tcw_memory_write(&memory,  0x1800, "/tmp", 5) == TCW_MEMORY_OK);
    cpu.registers[TCW_EAX] = 12;
    cpu.registers[TCW_EBX] = 0x1800;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 183;
    cpu.registers[TCW_EBX] = 0x1810;
    cpu.registers[TCW_ECX] = 16;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 5);
    {
        char cwd[5];
        assert(tcw_memory_read(&memory, 0x1810, cwd, sizeof(cwd)) == TCW_MEMORY_OK);
        assert(memcmp(cwd, "/tmp", 5) == 0);
    }
    cpu.registers[TCW_ECX] = 2;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -34);
    host.getcwd = host_getcwd_oversized;
    cpu.registers[TCW_ECX] = 4096;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -5);
    host.getcwd = host_getcwd;

    /* rename forwards both guest paths. */
    assert(tcw_memory_write(&memory, 0x1960, "/tmp/old", 9) == TCW_MEMORY_OK);
    assert(tcw_memory_write(&memory, 0x1980, "/tmp/newname", 13) == TCW_MEMORY_OK);
    cpu.registers[TCW_EAX] = 38;
    cpu.registers[TCW_EBX] = 0x1960;
    cpu.registers[TCW_ECX] = 0x1980;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);

    /* unlink, mkdir and rmdir forward guest paths and mkdir mode. */
    assert(tcw_memory_write(&memory, 0x1900, "/tmp/file", 10) == TCW_MEMORY_OK);
    cpu.registers[TCW_EAX] = 10;
    cpu.registers[TCW_EBX] = 0x1900;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 39;
    cpu.registers[TCW_EBX] = 0x1920;
    cpu.registers[TCW_ECX] = 0755;
    assert(tcw_memory_write(&memory, 0x1920, "/tmp/new", 9) == TCW_MEMORY_OK);
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 40;
    cpu.registers[TCW_EBX] = 0x1940;
    assert(tcw_memory_write(&memory, 0x1940, "/tmp/empty", 11) == TCW_MEMORY_OK);
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EBX] = 0x1900;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -39);

    /* getdents64 copies a bounded Linux dirent64 record from the host. */
    cpu.registers[TCW_EAX] = 220;
    cpu.registers[TCW_EBX] = 8;
    cpu.registers[TCW_ECX] = 0x1700;
    cpu.registers[TCW_EDX] = 64;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 32);
    {
        unsigned char dirent[32];
        assert(tcw_memory_read(&memory, 0x1700, dirent, sizeof(dirent)) ==
               TCW_MEMORY_OK);
        assert(dirent[16] == 32 && dirent[18] == 8);
        assert(strcmp((const char *)dirent + 19, "entry") == 0);
    }
    cpu.registers[TCW_ECX] = 0x9000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* Legacy getdents converts the host dirent64 entry to i386 dirent. */
    cpu.registers[TCW_EAX] = 141;
    cpu.registers[TCW_EBX] = 8;
    cpu.registers[TCW_ECX] = 0x1740;
    cpu.registers[TCW_EDX] = 64;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 20);
    {
        unsigned char dirent[20];
        uint16_t reclen;
        assert(tcw_memory_read(&memory, 0x1740, dirent, sizeof(dirent)) ==
               TCW_MEMORY_OK);
        memcpy(&reclen, dirent + 8, sizeof(reclen));
        assert(reclen == 20);
        assert(strcmp((const char *)dirent + 10, "entry") == 0);
        assert(dirent[19] == 8);
    }
    cpu.registers[TCW_ECX] = 0x9000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* access checks a guest pathname and forwards Linux mode bits. */
    cpu.registers[TCW_EAX] = 33;
    cpu.registers[TCW_EBX] = 0x1500;
    cpu.registers[TCW_ECX] = 4;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_ECX] = 8;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);
    cpu.registers[TCW_ECX] = 4;
    cpu.registers[TCW_EBX] = 0x9000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* lseek forwards signed offsets and all three Linux whence modes. */
    cpu.registers[TCW_EAX] = 19;
    cpu.registers[TCW_EBX] = 7;
    cpu.registers[TCW_ECX] = 25;
    cpu.registers[TCW_EDX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == 25);
    cpu.registers[TCW_ECX] = (uint32_t)-5;
    cpu.registers[TCW_EDX] = 1;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == 5);
    cpu.registers[TCW_ECX] = 0;
    cpu.registers[TCW_EDX] = 3;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);
    cpu.registers[TCW_EAX] = 5;
    cpu.registers[TCW_EBX] = 0x9000;
    cpu.registers[TCW_ECX] = 0;
    cpu.registers[TCW_EDX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);


    /* time and gettimeofday expose the host wall clock in i386 layouts. */
    cpu.registers[TCW_EAX] = 13;
    cpu.registers[TCW_EBX] = 0x1A00;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] > 0);
    {
        int32_t seconds;
        assert(tcw_memory_read(&memory, 0x1A00, &seconds,
                               sizeof(seconds)) == TCW_MEMORY_OK);
        assert(seconds == (int32_t)cpu.registers[TCW_EAX]);
    }
    cpu.registers[TCW_EAX] = 78;
    cpu.registers[TCW_EBX] = 0x1A10;
    cpu.registers[TCW_ECX] = 0x1A20;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        int32_t timeval[2], timezone[2];
        assert(tcw_memory_read(&memory, 0x1A10, timeval,
                               sizeof(timeval)) == TCW_MEMORY_OK);
        assert(tcw_memory_read(&memory, 0x1A20, timezone,
                               sizeof(timezone)) == TCW_MEMORY_OK);
        assert(timeval[0] > 0 && timeval[1] >= 0 && timeval[1] < 1000000);
        assert(timezone[0] == 0 && timezone[1] == 0);
    }
    cpu.registers[TCW_EAX] = 78;
    cpu.registers[TCW_EBX] = 0x9000;
    cpu.registers[TCW_ECX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);
    /* Linux permits either gettimeofday output pointer to be NULL. */
    cpu.registers[TCW_EAX] = 78;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 78;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0x1A20;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        int32_t timezone[2] = {1, 1};
        assert(tcw_memory_read(&memory, 0x1A20, timezone,
                               sizeof(timezone)) == TCW_MEMORY_OK);
        assert(timezone[0] == 0 && timezone[1] == 0);
    }

    /* times writes the four-field i386 tms structure. */
    cpu.registers[TCW_EAX] = 43;
    cpu.registers[TCW_EBX] = 0x1A50;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    {
        uint32_t times_values[4] = {1, 1, 1, 1};
        assert(tcw_memory_read(&memory, 0x1A50, times_values,
                               sizeof(times_values)) == TCW_MEMORY_OK);
        assert(times_values[1] == 0 && times_values[2] == 0 &&
               times_values[3] == 0);
        assert((int32_t)cpu.registers[TCW_EAX] >= 0);
        assert(times_values[0] == cpu.registers[TCW_EAX]);
    }
    cpu.registers[TCW_EBX] = 0x9000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);

    /* getrusage returns the fixed 72-byte i386 structure for self/children/thread. */
    cpu.registers[TCW_EAX] = 77;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0x1A30;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    {
        uint32_t usage[18];
        size_t i;
        assert(tcw_memory_read(&memory, 0x1A30, usage, sizeof(usage)) ==
               TCW_MEMORY_OK);
        for (i = 0; i < 18; ++i)
            assert(usage[i] == 0);
    }
    cpu.registers[TCW_EBX] = (uint32_t)-1;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EBX] = 1;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EBX] = 2;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0x9000;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -14);


    /* Extended UID/GID queries write zero IDs to each supplied pointer. */
    {
        uint32_t ids[3] = { 7, 7, 7 };
        assert(tcw_memory_write(&memory, 0x1B00, ids, sizeof(ids)) == TCW_MEMORY_OK);
        cpu.registers[TCW_EAX] = 209;
        cpu.registers[TCW_EBX] = 0x1B00;
        cpu.registers[TCW_ECX] = 0x1B04;
        cpu.registers[TCW_EDX] = 0x1B08;
        assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
        assert(cpu.registers[TCW_EAX] == 0);
        assert(tcw_memory_read(&memory, 0x1B00, ids, sizeof(ids)) == TCW_MEMORY_OK);
        assert(ids[0] == 0 && ids[1] == 0 && ids[2] == 0);
        cpu.registers[TCW_EAX] = 211;
        cpu.registers[TCW_EBX] = 0;
        cpu.registers[TCW_ECX] = 0x1B04;
        cpu.registers[TCW_EDX] = 0x1B08;
        assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
        assert(cpu.registers[TCW_EAX] == 0);
        cpu.registers[TCW_EAX] = 209;
        cpu.registers[TCW_EBX] = 0x9000;
        cpu.registers[TCW_ECX] = 0;
        cpu.registers[TCW_EDX] = 0;
        assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
        assert((int32_t)cpu.registers[TCW_EAX] == -14);
    }

    /* Legacy extended UID/GID calls use 16-bit output values. */
    {
        uint16_t ids[3] = { 9, 9, 9 };
        assert(tcw_memory_write(&memory, 0x1B10, ids, sizeof(ids)) == TCW_MEMORY_OK);
        cpu.registers[TCW_EAX] = 165;
        cpu.registers[TCW_EBX] = 0x1B10;
        cpu.registers[TCW_ECX] = 0x1B12;
        cpu.registers[TCW_EDX] = 0x1B14;
        assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
        assert(cpu.registers[TCW_EAX] == 0);
        assert(tcw_memory_read(&memory, 0x1B10, ids, sizeof(ids)) == TCW_MEMORY_OK);
        assert(ids[0] == 0 && ids[1] == 0 && ids[2] == 0);
        cpu.registers[TCW_EAX] = 170;
        cpu.registers[TCW_EBX] = 0;
        cpu.registers[TCW_ECX] = 0x1B12;
        cpu.registers[TCW_EDX] = 0x1B14;
        assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
        assert(cpu.registers[TCW_EAX] == 0);
    }

    /* 32-bit identity syscalls return the effective host-independent IDs. */
    cpu.registers[TCW_EAX] = 199;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 200;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 201;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);
    cpu.registers[TCW_EAX] = 202;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0);

    /* Process priority is guest-local and defaults to nice 0. */
    cpu.registers[TCW_EAX] = 96;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 20);
    cpu.registers[TCW_EAX] = 97;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 0;
    cpu.registers[TCW_EDX] = 5;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 0 && state.nice_value == 5);
    cpu.registers[TCW_EAX] = 96;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 1;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(cpu.registers[TCW_EAX] == 15);
    cpu.registers[TCW_EAX] = 97;
    cpu.registers[TCW_EBX] = 0;
    cpu.registers[TCW_ECX] = 1;
    cpu.registers[TCW_EDX] = 20;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);
    cpu.registers[TCW_EBX] = 1;
    cpu.registers[TCW_EDX] = 0;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -22);

    cpu.registers[TCW_EAX] = 999;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert((int32_t)cpu.registers[TCW_EAX] == -38);

    {
        uint32_t tid_value = 1;
        assert(tcw_memory_write(&memory, 0x1B20, &tid_value,
                                sizeof(tid_value)) == TCW_MEMORY_OK);
        cpu.registers[TCW_EAX] = 258;
        cpu.registers[TCW_EBX] = 0x1B20;
        assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
        assert(cpu.registers[TCW_EAX] == 1);
        assert(state.clear_child_tid == 0x1B20);
    }
    cpu.registers[TCW_EAX] = 1;
    cpu.registers[TCW_EBX] = 0x123;
    assert(tcw_syscall_dispatch(&cpu, &memory, &host, &state) == TCW_SYSCALL_OK);
    assert(state.exited == 1 && state.exit_status == 0x23);
    {
        uint32_t tid_value = 1;
        assert(tcw_memory_read(&memory, 0x1B20, &tid_value,
                               sizeof(tid_value)) == TCW_MEMORY_OK);
        assert(tid_value == 0 && state.clear_child_tid == 0);
    }

    {
        const unsigned char guest_program[] = {
            0xB8, 0x04, 0x00, 0x00, 0x00, /* mov eax,4 (write) */
            0xBB, 0x01, 0x00, 0x00, 0x00, /* mov ebx,1 (stdout) */
            0xB9, 0x00, 0x13, 0x00, 0x00, /* mov ecx,0x1300 */
            0xBA, 0x05, 0x00, 0x00, 0x00, /* mov edx,5 */
            0xCD, 0x80,                   /* int 0x80 */
            0xB8, 0x01, 0x00, 0x00, 0x00, /* mov eax,1 (exit) */
            0xBB, 0x07, 0x00, 0x00, 0x00, /* mov ebx,7 */
            0xCD, 0x80                    /* int 0x80 */
        };
        assert(tcw_memory_write(&memory, 0x1000, guest_program,
                                sizeof(guest_program)) == TCW_MEMORY_OK);
        assert(tcw_memory_write(&memory, 0x1300, message, 5) == TCW_MEMORY_OK);
        memset(&state, 0, sizeof(state));
        io.output_size = 0;
        tcw_cpu_init(&cpu, 0x1000);
        assert(tcw_guest_run(&cpu, &memory, &host, &state, 32) == TCW_GUEST_EXITED);
        assert(state.exited == 1 && state.exit_status == 7);
        assert(io.output_size == 5 && memcmp(io.output, "hello", 5) == 0);
    }

    tcw_memory_destroy(&memory);
    puts("Syscall tests passed");
    return 0;
}
