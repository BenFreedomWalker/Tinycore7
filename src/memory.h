#ifndef TCW_MEMORY_H
#define TCW_MEMORY_H

#include <stddef.h>
#include <stdint.h>

enum tcw_memory_permissions {
    TCW_MEM_READ = 1u,
    TCW_MEM_WRITE = 2u,
    TCW_MEM_EXEC = 4u
};

enum {
    TCW_MEMORY_OK = 0,
    TCW_MEMORY_E_ARGUMENT = -1,
    TCW_MEMORY_E_RANGE = -2,
    TCW_MEMORY_E_OVERLAP = -3,
    TCW_MEMORY_E_NOT_MAPPED = -4,
    TCW_MEMORY_E_PERMISSION = -5,
    TCW_MEMORY_E_HOST_ALLOC = -6
};

struct tcw_memory_region {
    uint64_t base;
    size_t size;
    unsigned permissions;
    unsigned char *data;
};

struct tcw_memory {
    struct tcw_memory_region *regions;
    size_t count;
    size_t capacity;
    unsigned address_bits;
};

/* address_bits must be 32 or 64. Guest addresses are never host pointers. */
int tcw_memory_init(struct tcw_memory *memory, unsigned address_bits);
void tcw_memory_destroy(struct tcw_memory *memory);

/* Maps a zero-initialized region. Regions may not overlap. */
int tcw_memory_map(struct tcw_memory *memory, uint64_t base, size_t size,
                   unsigned permissions);
int tcw_memory_unmap(struct tcw_memory *memory, uint64_t base);
/* Resizes an existing region without changing its base or permissions. */
int tcw_memory_resize(struct tcw_memory *memory, uint64_t base, size_t size);
int tcw_memory_protect(struct tcw_memory *memory, uint64_t base,
                       unsigned permissions);

/* Accesses may span adjacent mapped regions; every byte must be mapped and permitted. */
int tcw_memory_read(const struct tcw_memory *memory, uint64_t address,
                    void *destination, size_t size);
int tcw_memory_write(struct tcw_memory *memory, uint64_t address,
                     const void *source, size_t size);
int tcw_memory_fetch(const struct tcw_memory *memory, uint64_t address,
                     void *destination, size_t size);

const char *tcw_memory_error(int error);

#endif
