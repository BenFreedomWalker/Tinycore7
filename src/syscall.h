#ifndef TCW_SYSCALL_H
#define TCW_SYSCALL_H

#include "cpu.h"
#include <stddef.h>
#include <stdint.h>

enum {
    TCW_SYSCALL_OK = 0,
    TCW_SYSCALL_E_ARGUMENT = -1,
    TCW_GUEST_EXITED = 4
};

/* Host I/O callbacks return a byte count or a negative Linux errno value. */
struct tcw_syscall_host {
    int64_t (*read)(int fd, void *buffer, size_t count, void *context);
    int64_t (*write)(int fd, const void *buffer, size_t count, void *context);
    int (*open)(const char *path, uint32_t flags, uint32_t mode, void *context);
    int (*close)(int fd, void *context);
    int (*dup)(int old_fd, int new_fd, void *context);
    int64_t (*seek)(int fd, int32_t offset, uint32_t whence, void *context);
    int (*access)(const char *path, uint32_t mode, void *context);
    int (*stat64)(const char *path, void *buffer, void *context);
    int (*fstat64)(int fd, void *buffer, void *context);
    int64_t (*getdents64)(int fd, void *buffer, size_t count, void *context);
    int (*chdir)(const char *path, void *context);
    int64_t (*getcwd)(char *buffer, size_t size, void *context);
    int (*unlink)(const char *path, void *context);
    int (*mkdir)(const char *path, uint32_t mode, void *context);
    int (*rmdir)(const char *path, void *context);
    int (*rename)(const char *old_path, const char *new_path, void *context);
    int (*sync)(int fd, void *context);
    int (*pipe)(int descriptors[2], void *context);
    int (*truncate)(int fd, uint32_t length, void *context);
    void *context;
    int (*fcntl)(int fd, uint32_t command, uint32_t argument, void *context);
    int (*pipe2)(int descriptors[2], uint32_t flags, void *context);
};

#define TCW_SYSCALL_MAX_MMAPS 64u

struct tcw_syscall_mapping {
    uint32_t base;
    size_t size;
};

/* Exit syscalls set this state instead of terminating the Windows process. */
struct tcw_syscall_state {
    int exited;
    int exit_status;
    int nice_value;
    uint32_t umask_value;
    uint32_t clear_child_tid;
    char cwd[4096];
    uint32_t brk_base;
    uint32_t brk_current;
    uint32_t brk_limit;
    size_t brk_mapped;
    struct tcw_syscall_mapping mappings[TCW_SYSCALL_MAX_MMAPS];
    size_t mapping_count;
};

/* Dispatches the Linux i386 syscall in EAX; arguments are EBX, ECX, EDX.
 * Implemented calls: exit(1), time(13), gettimeofday(78), getrusage(77), times(43), getuid32(199), getgid32(200), getresuid(165), getresgid(170), getresuid32(209), getresgid32(211), geteuid32(201), getegid32(202), unlink(10), rename(38), mkdir(39), rmdir(40), read(3), write(4), open(5), close(6), chdir(12), lseek(19), access(33), getcwd(183), stat64(195), fstat64(197), getdents(141), getdents64(220), brk(45), getpid(20), getuid(24), getgid(47), geteuid(49), getegid(50), getppid(64), munmap(91), mprotect(125), uname(122), mmap2(192), exit_group(252), dup(41), dup2(63), pipe(42), pipe2(331, O_NONBLOCK|O_CLOEXEC), getrlimit(76), ugetrlimit(191), umask(60), getgroups(80), getgroups32(205), getpgrp(65), setpgid(57), setsid(66), getpgid(132), getsid(147), gettid(224), set_tid_address(258), sched_yield(158), getpriority(96), setpriority(97), fsync(118), fdatasync(148), ftruncate(93), fcntl(55).
 * Unsupported calls return -ENOSYS in guest EAX. */
/* Reserves a page-aligned guest heap interval for Linux brk(2). */
int tcw_syscall_set_heap(struct tcw_syscall_state *state,
                         uint32_t base, uint32_t limit);

int tcw_syscall_dispatch(struct tcw_cpu *cpu, struct tcw_memory *memory,
                         const struct tcw_syscall_host *host,
                         struct tcw_syscall_state *state);

/* Runs guest instructions and dispatches int 0x80 until exit or a stop/error. */
int tcw_guest_run(struct tcw_cpu *cpu, struct tcw_memory *memory,
                  const struct tcw_syscall_host *host,
                  struct tcw_syscall_state *state, uint64_t max_steps);

#endif
