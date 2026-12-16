#include "memory.h"

#include <stdlib.h>
#include <string.h>

#define TCW_MEM_VALID_FLAGS (TCW_MEM_READ | TCW_MEM_WRITE | TCW_MEM_EXEC)

static int guest_range_valid(const struct tcw_memory *memory,
                             uint64_t base, size_t size)
{
    uint64_t end;

    if (!memory || size == 0 || (uint64_t)size > UINT64_MAX - base)
        return 0;
    end = base + (uint64_t)size;
    if (memory->address_bits == 32)
        return base <= UINT32_MAX && end <= UINT64_C(0x100000000);
    return memory->address_bits == 64;
}

static size_t find_region(const struct tcw_memory *memory, uint64_t address)
{
    size_t i;
    for (i = 0; i < memory->count; ++i) {
        const struct tcw_memory_region *region = &memory->regions[i];
        if (address >= region->base &&
            address - region->base < region->size)
            return i;
    }
    return memory->count;
}

int tcw_memory_init(struct tcw_memory *memory, unsigned address_bits)
{
    if (!memory || (address_bits != 32 && address_bits != 64))
        return TCW_MEMORY_E_ARGUMENT;
    memset(memory, 0, sizeof(*memory));
    memory->address_bits = address_bits;
    return TCW_MEMORY_OK;
}

void tcw_memory_destroy(struct tcw_memory *memory)
{
    size_t i;
    if (!memory) return;
    for (i = 0; i < memory->count; ++i)
        free(memory->regions[i].data);
    free(memory->regions);
    memset(memory, 0, sizeof(*memory));
}

int tcw_memory_map(struct tcw_memory *memory, uint64_t base, size_t size,
                   unsigned permissions)
{
    struct tcw_memory_region *grown;
    unsigned char *data;
    size_t i, insert_at;

    if (!memory || !memory->address_bits || (permissions & ~TCW_MEM_VALID_FLAGS))
        return TCW_MEMORY_E_ARGUMENT;
    if (!guest_range_valid(memory, base, size))
        return TCW_MEMORY_E_RANGE;

    insert_at = memory->count;
    for (i = 0; i < memory->count; ++i) {
        const struct tcw_memory_region *region = &memory->regions[i];
        uint64_t new_end = base + (uint64_t)size;
        uint64_t old_end = region->base + (uint64_t)region->size;
        if (base < old_end && region->base < new_end)
            return TCW_MEMORY_E_OVERLAP;
        if (insert_at == memory->count && base < region->base)
            insert_at = i;
    }

    data = (unsigned char *)calloc(1, size);
    if (!data) return TCW_MEMORY_E_HOST_ALLOC;

    if (memory->count == memory->capacity) {
        size_t next = memory->capacity ? memory->capacity * 2 : 8;
        if (next < memory->capacity || next > SIZE_MAX / sizeof(*memory->regions)) {
            free(data);
            return TCW_MEMORY_E_HOST_ALLOC;
        }
        grown = (struct tcw_memory_region *)realloc(
            memory->regions, next * sizeof(*memory->regions));
        if (!grown) {
            free(data);
            return TCW_MEMORY_E_HOST_ALLOC;
        }
        memory->regions = grown;
        memory->capacity = next;
    }

    memmove(&memory->regions[insert_at + 1], &memory->regions[insert_at],
            (memory->count - insert_at) * sizeof(*memory->regions));
    memory->regions[insert_at].base = base;
    memory->regions[insert_at].size = size;
    memory->regions[insert_at].permissions = permissions;
    memory->regions[insert_at].data = data;
    ++memory->count;
    return TCW_MEMORY_OK;
}

int tcw_memory_unmap(struct tcw_memory *memory, uint64_t base)
{
    size_t i;
    if (!memory) return TCW_MEMORY_E_ARGUMENT;
    for (i = 0; i < memory->count; ++i) {
        if (memory->regions[i].base == base) {
            free(memory->regions[i].data);
            memmove(&memory->regions[i], &memory->regions[i + 1],
                    (memory->count - i - 1) * sizeof(*memory->regions));
            --memory->count;
            return TCW_MEMORY_OK;
        }
    }
    return TCW_MEMORY_E_NOT_MAPPED;
}

int tcw_memory_resize(struct tcw_memory *memory, uint64_t base, size_t size)
{
    size_t i;
    unsigned char *grown;
    uint64_t new_end;

    if (!memory || !memory->address_bits || size == 0)
        return TCW_MEMORY_E_ARGUMENT;
    if (!guest_range_valid(memory, base, size))
        return TCW_MEMORY_E_RANGE;
    new_end = base + (uint64_t)size;

    for (i = 0; i < memory->count; ++i) {
        struct tcw_memory_region *region = &memory->regions[i];
        uint64_t old_end;
        size_t j;
        if (region->base != base)
            continue;
        old_end = region->base + (uint64_t)region->size;
        for (j = 0; j < memory->count; ++j) {
            uint64_t other_end;
            if (j == i) continue;
            other_end = memory->regions[j].base +
                        (uint64_t)memory->regions[j].size;
            if (base < other_end && memory->regions[j].base < new_end)
                return TCW_MEMORY_E_OVERLAP;
        }
        grown = (unsigned char *)realloc(region->data, size);
        if (!grown)
            return TCW_MEMORY_E_HOST_ALLOC;
        if (size > region->size)
            memset(grown + region->size, 0, size - region->size);
        region->data = grown;
        region->size = size;
        (void)old_end;
        return TCW_MEMORY_OK;
    }
    return TCW_MEMORY_E_NOT_MAPPED;
}

int tcw_memory_protect(struct tcw_memory *memory, uint64_t base,
                       unsigned permissions)
{
    size_t i;
    if (!memory || (permissions & ~TCW_MEM_VALID_FLAGS))
        return TCW_MEMORY_E_ARGUMENT;
    for (i = 0; i < memory->count; ++i) {
        if (memory->regions[i].base == base) {
            memory->regions[i].permissions = permissions;
            return TCW_MEMORY_OK;
        }
    }
    return TCW_MEMORY_E_NOT_MAPPED;
}

static int transfer_guest_memory(const struct tcw_memory *memory,
                                  uint64_t address, void *buffer, size_t size,
                                  unsigned permission, int write_to_guest)
{
    unsigned char *bytes = (unsigned char *)buffer;
    uint64_t cursor = address;
    size_t remaining = size;

    if (!guest_range_valid(memory, address, size))
        return TCW_MEMORY_E_RANGE;

    while (remaining) {
        size_t index = find_region(memory, cursor);
        const struct tcw_memory_region *region;
        size_t offset, available, chunk;

        if (index == memory->count)
            return TCW_MEMORY_E_NOT_MAPPED;
        region = &memory->regions[index];
        offset = (size_t)(cursor - region->base);
        available = region->size - offset;
        if ((region->permissions & permission) != permission)
            return TCW_MEMORY_E_PERMISSION;
        chunk = remaining < available ? remaining : available;
        cursor += chunk;
        remaining -= chunk;
    }

    cursor = address;
    remaining = size;
    while (remaining) {
        size_t index = find_region(memory, cursor);
        const struct tcw_memory_region *region = &memory->regions[index];
        size_t offset = (size_t)(cursor - region->base);
        size_t available = region->size - offset;
        size_t chunk = remaining < available ? remaining : available;

        if (write_to_guest)
            memcpy(region->data + offset, bytes, chunk);
        else
            memcpy(bytes, region->data + offset, chunk);

        bytes += chunk;
        cursor += chunk;
        remaining -= chunk;
    }
    return TCW_MEMORY_OK;
}

int tcw_memory_read(const struct tcw_memory *memory, uint64_t address,
                    void *destination, size_t size)
{
    if (!destination) return TCW_MEMORY_E_ARGUMENT;
    return transfer_guest_memory(memory, address, destination, size,
                                 TCW_MEM_READ, 0);
}

int tcw_memory_write(struct tcw_memory *memory, uint64_t address,
                     const void *source, size_t size)
{
    if (!source) return TCW_MEMORY_E_ARGUMENT;
    return transfer_guest_memory(memory, address, (void *)source, size,
                                 TCW_MEM_WRITE, 1);
}

int tcw_memory_fetch(const struct tcw_memory *memory, uint64_t address,
                     void *destination, size_t size)
{
    if (!destination) return TCW_MEMORY_E_ARGUMENT;
    return transfer_guest_memory(memory, address, destination, size,
                                 TCW_MEM_EXEC, 0);
}

const char *tcw_memory_error(int error)
{
    switch (error) {
    case TCW_MEMORY_OK: return "success";
    case TCW_MEMORY_E_ARGUMENT: return "invalid argument";
    case TCW_MEMORY_E_RANGE: return "invalid guest address range";
    case TCW_MEMORY_E_OVERLAP: return "guest memory regions overlap";
    case TCW_MEMORY_E_NOT_MAPPED: return "guest address is not mapped";
    case TCW_MEMORY_E_PERMISSION: return "guest memory permission denied";
    case TCW_MEMORY_E_HOST_ALLOC: return "host memory allocation failed";
    default: return "unknown guest memory error";
    }
}
