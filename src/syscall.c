#include "syscall.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/time.h>
#endif

#define TCW_IO_CHUNK 4096u

enum {
    LINUX_EFAULT = 14,
    LINUX_EINVAL = 22,
    LINUX_EIO = 5,
    LINUX_ESRCH = 3,
    LINUX_ENOMEM = 12,
    LINUX_ENOSYS = 38,
    LINUX_ERANGE = 34
};

#define TCW_GUEST_PAGE_SIZE 4096u

int tcw_syscall_set_heap(struct tcw_syscall_state *state,
                         uint32_t base, uint32_t limit)
{
    if (!state || (base & (TCW_GUEST_PAGE_SIZE - 1u)) != 0 ||
        (limit & (TCW_GUEST_PAGE_SIZE - 1u)) != 0 ||
        limit <= base)
        return TCW_SYSCALL_E_ARGUMENT;
    state->brk_base = base;
    state->brk_current = base;
    state->brk_limit = limit;
    state->brk_mapped = 0;
    return TCW_SYSCALL_OK;
}

static int32_t guest_times(struct tcw_memory *memory, uint32_t address)
{
    uint32_t values[4] = {0, 0, 0, 0};
    clock_t elapsed = clock();

    if (elapsed != (clock_t)-1)
        values[0] = (uint32_t)elapsed;
    if (tcw_memory_write(memory, address, values, sizeof(values)) !=
        TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return (int32_t)values[0];
}

static int32_t guest_getrusage(struct tcw_memory *memory,
                                 int32_t who, uint32_t address)
{
    uint32_t usage[18] = {0};

    /* The current guest has no accounting scheduler or child processes. */
    if (who != -1 && who != 0 && who != 1)
        return -LINUX_EINVAL;
    if (tcw_memory_write(memory, address, usage, sizeof(usage)) !=
        TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return 0;
}

static int32_t guest_brk(struct tcw_memory *memory,
                         struct tcw_syscall_state *state,
                         uint32_t requested)
{
    uint64_t bytes, rounded;
    size_t needed;
    int rc;

    if (!state->brk_limit)
        return -LINUX_ENOMEM;
    if (requested == 0)
        return (int32_t)state->brk_current;
    if (requested < state->brk_base || requested > state->brk_limit)
        return (int32_t)state->brk_current;

    bytes = (uint64_t)requested - state->brk_base;
    rounded = (bytes + TCW_GUEST_PAGE_SIZE - 1u) &
              ~((uint64_t)TCW_GUEST_PAGE_SIZE - 1u);
    needed = (size_t)rounded;

    if (needed != state->brk_mapped) {
        if (needed == 0) {
            if (state->brk_mapped != 0) {
                rc = tcw_memory_unmap(memory, state->brk_base);
                if (rc != TCW_MEMORY_OK)
                    return (int32_t)state->brk_current;
            }
        } else if (state->brk_mapped == 0) {
            rc = tcw_memory_map(memory, state->brk_base, needed,
                                TCW_MEM_READ | TCW_MEM_WRITE);
            if (rc != TCW_MEMORY_OK)
                return (int32_t)state->brk_current;
        } else {
            rc = tcw_memory_resize(memory, state->brk_base, needed);
            if (rc != TCW_MEMORY_OK)
                return (int32_t)state->brk_current;
        }
        state->brk_mapped = needed;
    }
    state->brk_current = requested;
    return (int32_t)state->brk_current;
}


#define LINUX_PROT_READ  0x1u
#define LINUX_PROT_WRITE 0x2u
#define LINUX_PROT_EXEC  0x4u
#define LINUX_MAP_PRIVATE   0x02u
#define LINUX_MAP_ANONYMOUS 0x20u
#define TCW_MMAP_SEARCH_BASE 0x50000000u
#define TCW_MMAP_SEARCH_END  0x70000000u

static int mapping_slot(const struct tcw_syscall_state *state,
                        uint32_t base)
{
    size_t i;
    for (i = 0; i < state->mapping_count; ++i)
        if (state->mappings[i].base == base)
            return (int)i;
    return -1;
}

static int range_is_free(const struct tcw_memory *memory,
                         uint32_t base, size_t size)
{
    uint64_t end = (uint64_t)base + size;
    size_t i;
    if (end > UINT32_MAX + UINT64_C(1))
        return 0;
    for (i = 0; i < memory->count; ++i) {
        uint64_t region_end = memory->regions[i].base +
                              memory->regions[i].size;
        if ((uint64_t)base < region_end &&
            memory->regions[i].base < end)
            return 0;
    }
    return 1;
}

static int32_t guest_mmap2(struct tcw_memory *memory,
                           struct tcw_syscall_state *state,
                           uint32_t hint, uint32_t length, uint32_t prot,
                           uint32_t flags, int32_t fd, uint32_t page_offset)
{
    size_t size, i;
    uint32_t base;
    unsigned permissions = 0;

    if (!length || (prot & ~(LINUX_PROT_READ | LINUX_PROT_WRITE |
                             LINUX_PROT_EXEC)) ||
        flags != (LINUX_MAP_PRIVATE | LINUX_MAP_ANONYMOUS) ||
        fd != -1 || page_offset != 0)
        return -LINUX_EINVAL;
    if (state->mapping_count >= TCW_SYSCALL_MAX_MMAPS)
        return -LINUX_ENOMEM;
    if ((uint64_t)length + TCW_GUEST_PAGE_SIZE - 1u > SIZE_MAX)
        return -LINUX_ENOMEM;
    size = ((size_t)length + TCW_GUEST_PAGE_SIZE - 1u) &
           ~((size_t)TCW_GUEST_PAGE_SIZE - 1u);

    if (hint && !(hint & (TCW_GUEST_PAGE_SIZE - 1u)) &&
        range_is_free(memory, hint, size)) {
        base = hint;
    } else {
        base = TCW_MMAP_SEARCH_BASE;
        for (;;) {
            if (range_is_free(memory, base, size))
                break;
            if ((uint64_t)base + size + TCW_GUEST_PAGE_SIZE >
                TCW_MMAP_SEARCH_END)
                return -LINUX_ENOMEM;
            base += (uint32_t)size;
            base = (base + TCW_GUEST_PAGE_SIZE - 1u) &
                   ~(TCW_GUEST_PAGE_SIZE - 1u);
        }
    }

    if (prot & LINUX_PROT_READ) permissions |= TCW_MEM_READ;
    if (prot & LINUX_PROT_WRITE) permissions |= TCW_MEM_WRITE;
    if (prot & LINUX_PROT_EXEC) permissions |= TCW_MEM_EXEC;
    if (tcw_memory_map(memory, base, size, permissions) != TCW_MEMORY_OK)
        return -LINUX_ENOMEM;
    i = state->mapping_count++;
    state->mappings[i].base = base;
    state->mappings[i].size = size;
    return (int32_t)base;
}


static int32_t guest_mprotect(struct tcw_memory *memory,
                              const struct tcw_syscall_state *state,
                              uint32_t base, uint32_t length,
                              uint32_t prot)
{
    int slot;
    size_t size;
    unsigned permissions = 0;
    if (!length || (base & (TCW_GUEST_PAGE_SIZE - 1u)) ||
        (prot & ~(LINUX_PROT_READ | LINUX_PROT_WRITE | LINUX_PROT_EXEC)) ||
        (uint64_t)length + TCW_GUEST_PAGE_SIZE - 1u > SIZE_MAX)
        return -LINUX_EINVAL;
    size = ((size_t)length + TCW_GUEST_PAGE_SIZE - 1u) &
           ~((size_t)TCW_GUEST_PAGE_SIZE - 1u);
    slot = mapping_slot(state, base);
    if (slot < 0 || state->mappings[slot].size != size)
        return -LINUX_EINVAL;
    if (prot & LINUX_PROT_READ) permissions |= TCW_MEM_READ;
    if (prot & LINUX_PROT_WRITE) permissions |= TCW_MEM_WRITE;
    if (prot & LINUX_PROT_EXEC) permissions |= TCW_MEM_EXEC;
    if (tcw_memory_protect(memory, base, permissions) != TCW_MEMORY_OK)
        return -LINUX_EINVAL;
    return 0;
}

static int32_t guest_munmap(struct tcw_memory *memory,
                            struct tcw_syscall_state *state,
                            uint32_t base, uint32_t length)
{
    int slot;
    size_t size;
    if (!length || (base & (TCW_GUEST_PAGE_SIZE - 1u)))
        return -LINUX_EINVAL;
    if ((uint64_t)length + TCW_GUEST_PAGE_SIZE - 1u > SIZE_MAX)
        return -LINUX_EINVAL;
    size = ((size_t)length + TCW_GUEST_PAGE_SIZE - 1u) &
           ~((size_t)TCW_GUEST_PAGE_SIZE - 1u);
    slot = mapping_slot(state, base);
    if (slot < 0 || state->mappings[slot].size != size)
        return -LINUX_EINVAL;
    if (tcw_memory_unmap(memory, base) != TCW_MEMORY_OK)
        return -LINUX_EINVAL;
    state->mappings[slot] = state->mappings[state->mapping_count - 1u];
    --state->mapping_count;
    return 0;
}


#define TCW_UTS_FIELD_SIZE 65u


static int guest_wall_time(int32_t *seconds, int32_t *microseconds)
{
#ifdef _WIN32
    FILETIME file_time;
    ULARGE_INTEGER ticks;
    uint64_t unix_ticks;
    GetSystemTimeAsFileTime(&file_time);
    ticks.LowPart = file_time.dwLowDateTime;
    ticks.HighPart = file_time.dwHighDateTime;
    if (ticks.QuadPart < UINT64_C(116444736000000000))
        return 0;
    unix_ticks = ticks.QuadPart - UINT64_C(116444736000000000);
    if (unix_ticks / UINT64_C(10000000) > INT32_MAX)
        return 0;
    *seconds = (int32_t)(unix_ticks / UINT64_C(10000000));
    *microseconds = (int32_t)((unix_ticks % UINT64_C(10000000)) / 10u);
#else
    struct timeval now;
    if (gettimeofday(&now, NULL) != 0 || now.tv_sec < 0 ||
        (uint64_t)now.tv_sec > INT32_MAX)
        return 0;
    *seconds = (int32_t)now.tv_sec;
    *microseconds = (int32_t)now.tv_usec;
#endif
    return 1;
}

static int32_t guest_time(struct tcw_memory *memory, uint32_t address)
{
    int32_t seconds, microseconds;
    (void)microseconds;
    if (!guest_wall_time(&seconds, &microseconds))
        return -LINUX_EIO;
    if (address && tcw_memory_write(memory, address, &seconds,
                                    sizeof(seconds)) != TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return seconds;
}

static int32_t guest_getresid(struct tcw_memory *memory,
                               uint32_t real_address,
                               uint32_t effective_address,
                               uint32_t saved_address)
{
    const uint32_t zero = 0;
    if ((real_address &&
         tcw_memory_write(memory, real_address, &zero, sizeof(zero)) != TCW_MEMORY_OK) ||
        (effective_address &&
         tcw_memory_write(memory, effective_address, &zero, sizeof(zero)) != TCW_MEMORY_OK) ||
        (saved_address &&
         tcw_memory_write(memory, saved_address, &zero, sizeof(zero)) != TCW_MEMORY_OK))
        return -LINUX_EFAULT;
    return 0;
}

static int32_t guest_getresid16(struct tcw_memory *memory,
                                 uint32_t real_address,
                                 uint32_t effective_address,
                                 uint32_t saved_address)
{
    const uint16_t zero = 0;
    if ((real_address &&
         tcw_memory_write(memory, real_address, &zero, sizeof(zero)) != TCW_MEMORY_OK) ||
        (effective_address &&
         tcw_memory_write(memory, effective_address, &zero, sizeof(zero)) != TCW_MEMORY_OK) ||
        (saved_address &&
         tcw_memory_write(memory, saved_address, &zero, sizeof(zero)) != TCW_MEMORY_OK))
        return -LINUX_EFAULT;
    return 0;
}

static int32_t guest_gettimeofday(struct tcw_memory *memory,
                                  uint32_t timeval_address,
                                  uint32_t timezone_address)
{
    int32_t timeval[2], timezone[2] = {0, 0};
    if (!guest_wall_time(&timeval[0], &timeval[1]))
        return -LINUX_EIO;
    if (timeval_address &&
        tcw_memory_write(memory, timeval_address, timeval,
                         sizeof(timeval)) != TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    if (timezone_address &&
        tcw_memory_write(memory, timezone_address, timezone,
                         sizeof(timezone)) != TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return 0;
}


static int32_t guest_getrlimit(struct tcw_memory *memory,
                               uint32_t resource, uint32_t address)
{
    /* Linux i386 defines resource IDs 0 through 15. */
    uint32_t limits[2] = { 0x7fffffffu, 0x7fffffffu };
    if (resource > 15u)
        return -LINUX_EINVAL;
    switch (resource) {
    case 2: /* RLIMIT_DATA */
        limits[0] = limits[1] = 64u * 1024u * 1024u;
        break;
    case 3: /* RLIMIT_STACK */
        limits[0] = limits[1] = 8u * 1024u * 1024u;
        break;
    case 4: /* RLIMIT_CORE */
        limits[0] = limits[1] = 0;
        break;
    case 7: /* RLIMIT_NOFILE: descriptors 0..66 */
        limits[0] = limits[1] = 67;
        break;
    case 9: /* RLIMIT_AS */
        limits[0] = limits[1] = 256u * 1024u * 1024u;
        break;
    default:
        break;
    }
    if (tcw_memory_write(memory, address, limits, sizeof(limits)) !=
        TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return 0;
}

static int32_t guest_uname(struct tcw_memory *memory, uint32_t address)
{
    static const char *const fields[6] = {
        "Linux", "tinycore7", "0.1.0-tcw", "#1", "i686", "(none)"
    };
    unsigned char utsname[6u * TCW_UTS_FIELD_SIZE];
    size_t i;
    memset(utsname, 0, sizeof(utsname));
    for (i = 0; i < 6; ++i) {
        size_t length = strlen(fields[i]);
        if (length >= TCW_UTS_FIELD_SIZE)
            length = TCW_UTS_FIELD_SIZE - 1u;
        memcpy(utsname + i * TCW_UTS_FIELD_SIZE, fields[i], length);
    }
    if (tcw_memory_write(memory, address, utsname, sizeof(utsname)) !=
        TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return 0;
}

static int32_t guest_read(struct tcw_memory *memory, uint32_t address,
                          uint32_t count,
                          const struct tcw_syscall_host *host, int fd)
{
    unsigned char buffer[TCW_IO_CHUNK];
    uint32_t done = 0;

    if (count == 0)
        return 0;
    if (!host || !host->read)
        return -LINUX_ENOSYS;
    if (count > INT32_MAX)
        count = INT32_MAX;

    while (done < count) {
        size_t chunk = (size_t)(count - done);
        int64_t amount;
        if (chunk > sizeof(buffer))
            chunk = sizeof(buffer);
        if (address > UINT32_MAX - done)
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

    if (count == 0)
        return 0;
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

#define TCW_GUEST_PATH_MAX 4096u

static int32_t guest_open(struct tcw_memory *memory, uint32_t address,
                          uint32_t flags, uint32_t mode, uint32_t umask_value,
                          const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    size_t i;
    if (!host || !host->open)
        return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)address + i,
                            &path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (path[i] == '\0')
            return host->open(path, flags, mode & ~umask_value, host->context);
    }
    return -36; /* ENAMETOOLONG */
}





static int32_t guest_rename(struct tcw_memory *memory,
                            uint32_t old_address, uint32_t new_address,
                            const struct tcw_syscall_host *host)
{
    char old_path[TCW_GUEST_PATH_MAX], new_path[TCW_GUEST_PATH_MAX];
    size_t i;
    if (!host || !host->rename) return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(old_path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)old_address + i,
                            &old_path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (!old_path[i]) break;
    }
    if (i == sizeof(old_path)) return -36;
    for (i = 0; i < sizeof(new_path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)new_address + i,
                            &new_path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (!new_path[i])
            return host->rename(old_path, new_path, host->context);
    }
    return -36;
}

static int32_t guest_unlink(struct tcw_memory *memory, uint32_t address,
                            const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    size_t i;
    if (!host || !host->unlink) return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)address + i,
                            &path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (!path[i]) return host->unlink(path, host->context);
    }
    return -36;
}

static int32_t guest_mkdir(struct tcw_memory *memory, uint32_t address,
                           uint32_t mode, uint32_t umask_value,
                           const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    size_t i;
    if (!host || !host->mkdir) return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)address + i,
                            &path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (!path[i]) return host->mkdir(path, mode & ~umask_value, host->context);
    }
    return -36;
}

static int32_t guest_rmdir(struct tcw_memory *memory, uint32_t address,
                           const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    size_t i;
    if (!host || !host->rmdir) return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)address + i,
                            &path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (!path[i]) return host->rmdir(path, host->context);
    }
    return -36;
}

static int32_t guest_chdir(struct tcw_memory *memory, uint32_t address,
                           const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    size_t i;
    if (!host || !host->chdir)
        return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)address + i,
                            &path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (path[i] == '\0')
            return host->chdir(path, host->context);
    }
    return -36;
}

static int32_t guest_getcwd(struct tcw_memory *memory, uint32_t address,
                            uint32_t size,
                            const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    int64_t amount;
    if (!host || !host->getcwd)
        return -LINUX_ENOSYS;
    if (!size)
        return -LINUX_EINVAL;
    amount = host->getcwd(path, sizeof(path), host->context);
    if (amount < 0)
        return amount < INT32_MIN ? -LINUX_EIO : (int32_t)amount;
    if (amount == 0 || (uint64_t)amount > sizeof(path))
        return -LINUX_EIO;
    if ((uint64_t)amount > size)
        return -LINUX_ERANGE;
    if (tcw_memory_write(memory, address, path, (size_t)amount) !=
        TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return (int32_t)amount;
}

static int32_t guest_getdents64(struct tcw_memory *memory, int fd,
                                uint32_t address, uint32_t count,
                                const struct tcw_syscall_host *host)
{
    unsigned char buffer[TCW_IO_CHUNK];
    size_t request;
    int64_t amount;

    if (!host || !host->getdents64)
        return -LINUX_ENOSYS;
    if (count == 0)
        return 0;
    request = count < sizeof(buffer) ? count : sizeof(buffer);
    amount = host->getdents64(fd, buffer, request, host->context);
    if (amount < 0)
        return amount < INT32_MIN ? -LINUX_EIO : (int32_t)amount;
    if ((uint64_t)amount > request)
        return -LINUX_EIO;
    if (amount == 0)
        return 0;
    if (tcw_memory_write(memory, address, buffer, (size_t)amount) !=
        TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return (int32_t)amount;
}

static int32_t guest_getdents(struct tcw_memory *memory, int fd,
                               uint32_t address, uint32_t count,
                               const struct tcw_syscall_host *host)
{
    unsigned char input[TCW_IO_CHUNK];
    unsigned char output[TCW_IO_CHUNK];
    size_t input_offset = 0, output_size = 0, request;
    int64_t amount;

    if (!host || !host->getdents64)
        return -LINUX_ENOSYS;
    if (count == 0)
        return 0;
    request = count < sizeof(input) ? count : sizeof(input);
    amount = host->getdents64(fd, input, request, host->context);
    if (amount < 0)
        return amount < INT32_MIN ? -LINUX_EIO : (int32_t)amount;
    if ((uint64_t)amount > request)
        return -LINUX_EIO;

    while (input_offset < (size_t)amount) {
        uint16_t input_record_size;
        uint32_t inode, offset;
        size_t name_length, output_record_size, i;
        unsigned char *record = input + input_offset;
        unsigned char *name = record + 19;

        if ((size_t)amount - input_offset < 19)
            return -LINUX_EIO;
        memcpy(&input_record_size, record + 16, sizeof(input_record_size));
        if (input_record_size < 20 ||
            input_record_size > (size_t)amount - input_offset)
            return -LINUX_EIO;
        for (name_length = 0; name_length < input_record_size - 19;
             ++name_length)
            if (name[name_length] == '\0')
                break;
        if (name_length == input_record_size - 19)
            return -LINUX_EIO;

        output_record_size = (10u + name_length + 1u + 1u + 3u) & ~(size_t)3u;
        if (output_record_size > sizeof(output) - output_size ||
            output_record_size > count - output_size)
            return output_size ? (int32_t)output_size : -LINUX_EINVAL;

        memcpy(&inode, record, sizeof(inode));
        memcpy(&offset, record + 8, sizeof(offset));
        memcpy(output + output_size, &inode, sizeof(inode));
        memcpy(output + output_size + 4, &offset, sizeof(offset));
        {
            uint16_t reclen = (uint16_t)output_record_size;
            memcpy(output + output_size + 8, &reclen, sizeof(reclen));
        }
        memcpy(output + output_size + 10, name, name_length + 1);
        output[output_size + output_record_size - 1] = record[18];
        for (i = 10 + name_length + 1;
             i + 1 < output_record_size; ++i)
            output[output_size + i] = 0;
        output_size += output_record_size;
        input_offset += input_record_size;
    }

    if (output_size && tcw_memory_write(memory, address, output, output_size) !=
                       TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return (int32_t)output_size;
}

static int32_t guest_stat64(struct tcw_memory *memory, uint32_t path_address,
                            uint32_t buffer_address,
                            const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    unsigned char stat_buffer[96];
    size_t i;
    if (!host || !host->stat64)
        return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)path_address + i,
                            &path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (path[i] == '\0') {
            int rc = host->stat64(path, stat_buffer, host->context);
            if (rc != 0)
                return rc;
            if (tcw_memory_write(memory, buffer_address, stat_buffer,
                                 sizeof(stat_buffer)) != TCW_MEMORY_OK)
                return -LINUX_EFAULT;
            return 0;
        }
    }
    return -36;
}


static int32_t guest_fstat64(struct tcw_memory *memory, int fd,
                             uint32_t buffer_address,
                             const struct tcw_syscall_host *host)
{
    unsigned char stat_buffer[96];
    int rc;
    if (!host || !host->fstat64)
        return -LINUX_ENOSYS;
    rc = host->fstat64(fd, stat_buffer, host->context);
    if (rc != 0)
        return rc;
    if (tcw_memory_write(memory, buffer_address, stat_buffer,
                         sizeof(stat_buffer)) != TCW_MEMORY_OK)
        return -LINUX_EFAULT;
    return 0;
}

static int32_t guest_access(struct tcw_memory *memory, uint32_t address,
                            uint32_t mode,
                            const struct tcw_syscall_host *host)
{
    char path[TCW_GUEST_PATH_MAX];
    size_t i;
    if (mode & ~7u)
        return -LINUX_EINVAL;
    if (!host || !host->access)
        return -LINUX_ENOSYS;
    for (i = 0; i < sizeof(path); ++i) {
        if (tcw_memory_read(memory, (uint64_t)address + i,
                            &path[i], 1) != TCW_MEMORY_OK)
            return -LINUX_EFAULT;
        if (path[i] == '\0')
            return host->access(path, mode, host->context);
    }
    return -36;
}

static int32_t guest_pipe(struct tcw_memory *memory, uint32_t address,
                            const struct tcw_syscall_host *host)
{
    int descriptors[2];
    uint32_t guest_descriptors[2];
    int result;
    if (!host || !host->pipe)
        return -LINUX_ENOSYS;
    result = host->pipe(descriptors, host->context);
    if (result < 0)
        return result;
    guest_descriptors[0] = (uint32_t)descriptors[0];
    guest_descriptors[1] = (uint32_t)descriptors[1];
    if (tcw_memory_write(memory, address, guest_descriptors,
                         sizeof(guest_descriptors)) != TCW_MEMORY_OK) {
        if (host->close) {
            host->close(descriptors[0], host->context);
            host->close(descriptors[1], host->context);
        }
        return -LINUX_EFAULT;
    }
    return 0;
}

static int32_t guest_pipe2(struct tcw_memory *memory, uint32_t address,
                             uint32_t flags,
                             const struct tcw_syscall_host *host)
{
    int descriptors[2];
    uint32_t guest_descriptors[2];
    int result;
    const uint32_t supported = 0x800u | 0x80000u; /* NONBLOCK | CLOEXEC */
    if (flags & ~supported)
        return -LINUX_EINVAL;
    if (!host)
        return -LINUX_ENOSYS;
    if (host->pipe2)
        result = host->pipe2(descriptors, flags, host->context);
    else if (flags == 0 && host->pipe)
        result = host->pipe(descriptors, host->context);
    else
        return -LINUX_ENOSYS;
    if (result < 0)
        return result;
    guest_descriptors[0] = (uint32_t)descriptors[0];
    guest_descriptors[1] = (uint32_t)descriptors[1];
    if (tcw_memory_write(memory, address, guest_descriptors,
                         sizeof(guest_descriptors)) != TCW_MEMORY_OK) {
        if (host->close) {
            host->close(descriptors[0], host->context);
            host->close(descriptors[1], host->context);
        }
        return -LINUX_EFAULT;
    }
    return 0;
}

static int32_t guest_close(int fd, const struct tcw_syscall_host *host)
{
    if (!host || !host->close)
        return -LINUX_ENOSYS;
    return host->close(fd, host->context);
}

static int32_t guest_lseek(int fd, int32_t offset, uint32_t whence,
                           const struct tcw_syscall_host *host)
{
    int64_t result;
    if (!host || !host->seek)
        return -LINUX_ENOSYS;
    if (whence > 2u)
        return -LINUX_EINVAL;
    result = host->seek(fd, offset, whence, host->context);
    if (result < INT32_MIN || result > INT32_MAX)
        return -LINUX_EINVAL;
    return (int32_t)result;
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
        if (state->clear_child_tid) {
            const uint32_t zero = 0;
            (void)tcw_memory_write(memory, state->clear_child_tid,
                                  &zero, sizeof(zero));
            state->clear_child_tid = 0;
        }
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
    case 5: /* open */
        result = guest_open(memory, cpu->registers[TCW_EBX],
                            cpu->registers[TCW_ECX],
                            cpu->registers[TCW_EDX], state->umask_value, host);
        break;
    case 6: /* close */
        result = guest_close((int)cpu->registers[TCW_EBX], host);
        break;
    case 331: /* pipe2 */
        result = guest_pipe2(memory, cpu->registers[TCW_EBX],
                             cpu->registers[TCW_ECX], host);
        break;
    case 42: /* pipe */
        result = guest_pipe(memory, cpu->registers[TCW_EBX], host);
        break;
    case 41: /* dup */
        result = (!host || !host->dup) ? -LINUX_ENOSYS :
                 host->dup((int)cpu->registers[TCW_EBX], -1,
                           host->context);
        break;
    case 63: /* dup2 */
        result = (!host || !host->dup) ? -LINUX_ENOSYS :
                 host->dup((int)cpu->registers[TCW_EBX],
                           (int)cpu->registers[TCW_ECX], host->context);
        break;
    case 55: /* fcntl */
        result = (!host || !host->fcntl) ? -LINUX_ENOSYS :
                 host->fcntl((int)cpu->registers[TCW_EBX],
                             cpu->registers[TCW_ECX],
                             cpu->registers[TCW_EDX], host->context);
        break;
    case 93: /* ftruncate */
        if ((int32_t)cpu->registers[TCW_ECX] < 0)
            result = -LINUX_EINVAL;
        else if (!host || !host->truncate)
            result = -LINUX_ENOSYS;
        else
            result = host->truncate((int)cpu->registers[TCW_EBX],
                                    cpu->registers[TCW_ECX], host->context);
        break;
    case 118: /* fsync */
    case 148: /* fdatasync */
        result = (!host || !host->sync) ? -LINUX_ENOSYS :
                 host->sync((int)cpu->registers[TCW_EBX], host->context);
        break;
    case 10: /* unlink */
        result = guest_unlink(memory, cpu->registers[TCW_EBX], host);
        break;
    case 12: /* chdir */
        result = guest_chdir(memory, cpu->registers[TCW_EBX], host);
        break;
    case 183: /* getcwd */
        result = guest_getcwd(memory, cpu->registers[TCW_EBX],
                              cpu->registers[TCW_ECX], host);
        break;
    case 141: /* getdents (legacy i386 dirent layout) */
        result = guest_getdents(memory, (int)cpu->registers[TCW_EBX],
                                cpu->registers[TCW_ECX],
                                cpu->registers[TCW_EDX], host);
        break;
    case 220: /* getdents64 */
        result = guest_getdents64(memory, (int)cpu->registers[TCW_EBX],
                                  cpu->registers[TCW_ECX],
                                  cpu->registers[TCW_EDX], host);
        break;
    case 197: /* fstat64 */
        result = guest_fstat64(memory, (int)cpu->registers[TCW_EBX],
                               cpu->registers[TCW_ECX], host);
        break;
    case 195: /* stat64 */
        result = guest_stat64(memory, cpu->registers[TCW_EBX],
                              cpu->registers[TCW_ECX], host);
        break;
    case 33: /* access */
        result = guest_access(memory, cpu->registers[TCW_EBX],
                              cpu->registers[TCW_ECX], host);
        break;
    case 19: /* lseek */
        result = guest_lseek((int)cpu->registers[TCW_EBX],
                             (int32_t)cpu->registers[TCW_ECX],
                             cpu->registers[TCW_EDX], host);
        break;
    case 38: /* rename */
        result = guest_rename(memory, cpu->registers[TCW_EBX],
                              cpu->registers[TCW_ECX], host);
        break;
    case 39: /* mkdir */
        result = guest_mkdir(memory, cpu->registers[TCW_EBX],
                             cpu->registers[TCW_ECX], state->umask_value, host);
        break;
    case 40: /* rmdir */
        result = guest_rmdir(memory, cpu->registers[TCW_EBX], host);
        break;
    case 199: /* getuid32 */
    case 200: /* getgid32 */
    case 201: /* geteuid32 */
    case 202: /* getegid32 */
        result = 0;
        break;
    case 13: /* time */
        result = guest_time(memory, cpu->registers[TCW_EBX]);
        break;
    case 78: /* gettimeofday */
        result = guest_gettimeofday(memory, cpu->registers[TCW_EBX],
                                    cpu->registers[TCW_ECX]);
        break;
    case 43: /* times */
        result = guest_times(memory, cpu->registers[TCW_EBX]);
        break;
    case 77: /* getrusage */
        result = guest_getrusage(memory, (int32_t)cpu->registers[TCW_EBX],
                                 cpu->registers[TCW_ECX]);
        break;
    case 20: /* getpid */
        result = 1;
        break;
    case 224: /* gettid */
        result = 1;
        break;
    case 258: /* set_tid_address */
        state->clear_child_tid = cpu->registers[TCW_EBX];
        result = 1;
        break;
    case 209: /* getresuid32 */
    case 211: /* getresgid32 */
        result = guest_getresid(memory, cpu->registers[TCW_EBX],
                                cpu->registers[TCW_ECX],
                                cpu->registers[TCW_EDX]);
        break;
    case 165: /* getresuid */
    case 170: /* getresgid */
        result = guest_getresid16(memory, cpu->registers[TCW_EBX],
                                  cpu->registers[TCW_ECX],
                                  cpu->registers[TCW_EDX]);
        break;
    case 158: /* sched_yield */
        /* The guest currently runs one thread; there is nothing to yield to. */
        result = 0;
        break;
    case 24: /* getuid */
    case 47: /* getgid */
    case 49: /* geteuid */
    case 50: /* getegid */
        result = 0;
        break;
    case 64: /* getppid */
        result = 0;
        break;
    case 57: { /* setpgid */
        uint32_t pid = cpu->registers[TCW_EBX];
        uint32_t pgid = cpu->registers[TCW_ECX];
        if (pid == 0) pid = 1;
        if (pgid == 0) pgid = pid;
        result = pid != 1 ? -LINUX_ESRCH :
                 pgid != 1 ? -LINUX_ESRCH : 0;
        break;
    }
    case 66: /* setsid: PID 1 is already a process-group leader. */
        result = -1;
        break;
    case 65: /* getpgrp */
        result = 1;
        break;
    case 132: /* getpgid */
        result = (cpu->registers[TCW_EBX] == 0 ||
                  cpu->registers[TCW_EBX] == 1) ? 1 : -LINUX_ESRCH;
        break;
    case 147: /* getsid */
        result = (cpu->registers[TCW_EBX] == 0 ||
                  cpu->registers[TCW_EBX] == 1) ? 1 : -LINUX_ESRCH;
        break;
    case 96: { /* getpriority */
        uint32_t which = cpu->registers[TCW_EBX];
        uint32_t who = cpu->registers[TCW_ECX];
        if (which != 0)
            result = -LINUX_EINVAL;
        else if (who != 0 && who != 1)
            result = -LINUX_ESRCH;
        else
            result = 20 - (int32_t)state->nice_value;
        break;
    }
    case 97: { /* setpriority */
        uint32_t which = cpu->registers[TCW_EBX];
        uint32_t who = cpu->registers[TCW_ECX];
        int32_t nice_value = (int32_t)cpu->registers[TCW_EDX];
        if (which != 0 || nice_value < -20 || nice_value > 19)
            result = -LINUX_EINVAL;
        else if (who != 0 && who != 1)
            result = -LINUX_ESRCH;
        else {
            state->nice_value = (int)nice_value;
            result = 0;
        }
        break;
    }
    case 60: /* umask */
        result = (int32_t)state->umask_value;
        state->umask_value = cpu->registers[TCW_EBX] & 0777u;
        break;
    case 80:  /* getgroups */
    case 205: /* getgroups32 */
        result = (int32_t)cpu->registers[TCW_EBX] < 0 ?
                 -LINUX_EINVAL : 0;
        break;
    case 76:  /* getrlimit */
    case 191: /* ugetrlimit */
        result = guest_getrlimit(memory, cpu->registers[TCW_EBX],
                                 cpu->registers[TCW_ECX]);
        break;
    case 122: /* uname */
        result = guest_uname(memory, cpu->registers[TCW_EBX]);
        break;
    case 45: /* brk */
        result = guest_brk(memory, state, cpu->registers[TCW_EBX]);
        break;
    case 125: /* mprotect */
        result = guest_mprotect(memory, state, cpu->registers[TCW_EBX],
                                cpu->registers[TCW_ECX],
                                cpu->registers[TCW_EDX]);
        break;
    case 91: /* munmap */
        result = guest_munmap(memory, state, cpu->registers[TCW_EBX],
                              cpu->registers[TCW_ECX]);
        break;
    case 192: /* mmap2 */
        result = guest_mmap2(memory, state, cpu->registers[TCW_EBX],
                             cpu->registers[TCW_ECX],
                             cpu->registers[TCW_EDX],
                             cpu->registers[TCW_ESI],
                             (int32_t)cpu->registers[TCW_EDI],
                             cpu->registers[TCW_EBP]);
        break;
    default:
        result = -LINUX_ENOSYS;
        break;
    }

    cpu->registers[TCW_EAX] = (uint32_t)result;
    return TCW_SYSCALL_OK;
}

int tcw_guest_run(struct tcw_cpu *cpu, struct tcw_memory *memory,
                  const struct tcw_syscall_host *host,
                  struct tcw_syscall_state *state, uint64_t max_steps)
{
    uint64_t step;
    int rc;

    if (!cpu || !memory || !state)
        return TCW_SYSCALL_E_ARGUMENT;
    for (step = 0; step < max_steps; ++step) {
        rc = tcw_cpu_step(cpu, memory);
        if (rc == TCW_CPU_OK)
            continue;
        if (rc == TCW_CPU_SYSCALL) {
            rc = tcw_syscall_dispatch(cpu, memory, host, state);
            if (rc != TCW_SYSCALL_OK)
                return rc;
            if (state->exited)
                return TCW_GUEST_EXITED;
            continue;
        }
        return rc;
    }
    return TCW_CPU_STEP_LIMIT;
}
