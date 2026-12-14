#include "syscall.h"

#include <limits.h>
#include <stdint.h>

#define TCW_IO_CHUNK 4096u

enum {
    LINUX_EBADF = 9,
    LINUX_EFAULT = 14,
    LINUX_EINVAL = 22,
    LINUX_EIO = 5,
    LINUX_ENOSYS = 38
};

static int32_t guest_read(struct tcw_memory *memory, uint32_t address,
                          uint32_t count,
                          const struct tcw_syscall_host *host, int fd)
{
    unsigned char buffer[TCW_IO_CHUNK];
    uint32_t done = 0;

    if (!host || !host->read)
        return -LINUX_ENOSYS;
    if (count > INT32_MAX)
        count = INT32_MAX;

    while (done < count) {
        size_t chunk = (size_t)(count - done);
        int64_t amount;
        if (chunk > sizeof(buffer))
            chunk = sizeof(buffer);
        if (address > UINT32_MAX - done ||
            tcw_memory_write(memory, (uint64_t)address + done,
                             buffer, 0) != TCW_MEMORY_OK)
            return done ? (int32_t)done : -LINUX_EFAULT;

        amount = host->read(fd, buffer, chunk, host->context);
        if (amount < 0)
            return done ? (int32_t)done :
                   (amount < INT32_MIN ? -LINUX_EIO : (int32_t)amount);
        if ((uint64_t)amount > chunk)
            return done ? (int32_t)done : -LINUX_EIO;
        if (amount == 0)
            break;
        if (tcw_memory_write(memory, (uint64_t)address + done,
                             buffer, (size_t)amount) != TCW_MEMORY_OK)
            return done ? (int32_t)done : -LINUX_EFAULT;
        done += (uint32_t)amount;
        if ((size_t)amount < chunk)
            break;
    }
    return (int32_t)done;
}

static int32_t guest_write(const struct tcw_memory *memory, uint32_t address,
                           uint32_t count,
                           const struct tcw_syscall_host *host, int fd)
{
    unsigned char buffer[TCW_IO_CHUNK];
    uint32_t done = 0;

    if (!host || !host->write)
        return -LINUX_ENOSYS;
    if (count > INT32_MAX)
        count = INT32_MAX;

    while (done < count) {
        size_t chunk = (size_t)(count - done);
        int64_t amount;
        if (chunk > sizeof(buffer))
            chunk = sizeof(buffer);
        if (address > UINT32_MAX - done ||
            tcw_memory_read(memory, (uint64_t)address + done,
                            buffer, chunk) != TCW_MEMORY_OK)
            return done ? (int32_t)done : -LINUX_EFAULT;

        amount = host->write(fd, buffer, chunk, host->context);
        if (amount < 0)
            return done ? (int32_t)done :
                   (amount < INT32_MIN ? -LINUX_EIO : (int32_t)amount);
        if ((uint64_t)amount > chunk)
            return done ? (int32_t)done : -LINUX_EIO;
        if (amount == 0)
            break;
        done += (uint32_t)amount;
        if ((size_t)amount < chunk)
            break;
    }
    return (int32_t)done;
}

int tcw_syscall_dispatch(struct tcw_cpu *cpu, struct tcw_memory *memory,
                         const struct tcw_syscall_host *host,
                         struct tcw_syscall_state *state)
{
    uint32_t number;
    int32_t result;

    if (!cpu || !memory || !state)
        return TCW_SYSCALL_E_ARGUMENT;

    number = cpu->registers[TCW_EAX];
    switch (number) {
    case 1:  /* exit */
    case 252: /* exit_group */
        state->exit_status = (int)(cpu->registers[TCW_EBX] & 0xFFu);
        state->exited = 1;
        return TCW_SYSCALL_OK;
    case 3: /* read */
        result = guest_read(memory, cpu->registers[TCW_ECX],
                            cpu->registers[TCW_EDX], host,
                            (int)cpu->registers[TCW_EBX]);
        break;
    case 4: /* write */
        result = guest_write(memory, cpu->registers[TCW_ECX],
                             cpu->registers[TCW_EDX], host,
                             (int)cpu->registers[TCW_EBX]);
        break;
    default:
        result = -LINUX_ENOSYS;
        break;
    }

    cpu->registers[TCW_EAX] = (uint32_t)result;
    return TCW_SYSCALL_OK;
}
