#include "loader.h"

#include <stdlib.h>
#include <string.h>

#define PT_LOAD 1u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u
#define ET_DYN 3u

static uint32_t rd32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const unsigned char *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static uint64_t align_down(uint64_t value)
{
    return value & ~((uint64_t)TCW_ELF_PAGE_SIZE - 1u);
}

static int align_up(uint64_t value, uint64_t *result)
{
    const uint64_t mask = (uint64_t)TCW_ELF_PAGE_SIZE - 1u;
    if (value > UINT64_MAX - mask)
        return 0;
    *result = (value + mask) & ~mask;
    return 1;
}

static int add_u64(uint64_t a, uint64_t b, uint64_t *result)
{
    if (a > UINT64_MAX - b)
        return 0;
    *result = a + b;
    return 1;
}

static void get_phdr(const unsigned char *data,
                     const struct tcw_elf_image *elf,
                     unsigned index, uint32_t *type, uint32_t *flags,
                     uint64_t *offset, uint64_t *vaddr,
                     uint64_t *filesz, uint64_t *memsz)
{
    const unsigned char *p = data + (size_t)elf->program_header_offset +
                             (size_t)index * elf->program_header_entry_size;
    if (elf->elf_class == TCW_ELFCLASS32) {
        *type = rd32(p);
        *offset = rd32(p + 4);
        *vaddr = rd32(p + 8);
        *filesz = rd32(p + 16);
        *memsz = rd32(p + 20);
        *flags = rd32(p + 24);
    } else {
        *type = rd32(p);
        *flags = rd32(p + 4);
        *offset = rd64(p + 8);
        *vaddr = rd64(p + 16);
        *filesz = rd64(p + 32);
        *memsz = rd64(p + 40);
    }
}

static void *default_allocate(size_t size, void *context)
{
    (void)context;
    return calloc(1, size);
}

static void default_deallocate(void *memory, void *context)
{
    (void)context;
    free(memory);
}

static void select_ops(const struct tcw_elf_memory_ops *ops,
                       struct tcw_elf_memory_ops *selected)
{
    selected->allocate = (ops && ops->allocate) ? ops->allocate : default_allocate;
    selected->deallocate = (ops && ops->deallocate) ? ops->deallocate : default_deallocate;
    selected->context = ops ? ops->context : NULL;
}

int tcw_elf_load(const void *input, size_t size, uint64_t preferred_base,
                 const struct tcw_elf_memory_ops *ops,
                 struct tcw_elf_loaded_image *out)
{
    const unsigned char *data = (const unsigned char *)input;
    struct tcw_elf_image elf;
    struct tcw_elf_memory_ops use_ops;
    uint64_t lowest = UINT64_MAX, highest = 0, load_bias = 0;
    uint64_t span64, entry;
    uint16_t count = 0;
    unsigned i;
    int rc;

    if (!input || !out)
        return TCW_LOAD_E_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (ops && (!!ops->allocate != !!ops->deallocate))
        return TCW_LOAD_E_ARGUMENT;
    select_ops(ops, &use_ops);

    rc = tcw_elf_inspect(input, size, &elf);
    if (rc != TCW_ELF_OK)
        return TCW_LOAD_E_FORMAT;

    for (i = 0; i < elf.program_header_count; ++i) {
        uint32_t type, flags;
        uint64_t offset, vaddr, filesz, memsz, end, page_end;
        get_phdr(data, &elf, i, &type, &flags, &offset, &vaddr, &filesz, &memsz);
        (void)flags;
        (void)offset;
        (void)filesz;
        if (type != PT_LOAD || memsz == 0)
            continue;
        if (!add_u64(vaddr, memsz, &end) || !align_up(end, &page_end))
            return TCW_LOAD_E_RANGE;
        if (align_down(vaddr) < lowest)
            lowest = align_down(vaddr);
        if (page_end > highest)
            highest = page_end;
        ++count;
    }

    if (!count || lowest == UINT64_MAX || highest <= lowest)
        return TCW_LOAD_E_RANGE;

    if (elf.type == ET_DYN) {
        if (preferred_base < lowest)
            return TCW_LOAD_E_RANGE;
        load_bias = preferred_base - lowest;
    }

    if (elf.elf_class == TCW_ELFCLASS32 &&
        (highest > UINT64_C(0x100000000) ||
         load_bias > UINT64_C(0x100000000) - highest))
        return TCW_LOAD_E_RANGE;

    span64 = highest - lowest;
    if (span64 > (uint64_t)SIZE_MAX || elf.entry > UINT64_MAX - load_bias)
        return TCW_LOAD_E_RANGE;
    entry = elf.entry + load_bias;

    out->memory = use_ops.allocate((size_t)span64, use_ops.context);
    if (!out->memory)
        return TCW_LOAD_E_MEMORY;
    memset(out->memory, 0, (size_t)span64);

    out->segments = (struct tcw_elf_segment *)calloc(count, sizeof(*out->segments));
    if (!out->segments) {
        use_ops.deallocate(out->memory, use_ops.context);
        memset(out, 0, sizeof(*out));
        return TCW_LOAD_E_METADATA;
    }

    out->memory_size = (size_t)span64;
    out->guest_base = lowest + load_bias;
    out->entry = entry;
    out->load_bias = load_bias;

    count = 0;
    for (i = 0; i < elf.program_header_count; ++i) {
        uint32_t type, flags;
        uint64_t offset, vaddr, filesz, memsz, guest_addr, dest_offset;
        struct tcw_elf_segment *segment;

        get_phdr(data, &elf, i, &type, &flags, &offset, &vaddr, &filesz, &memsz);
        if (type != PT_LOAD || memsz == 0)
            continue;

        if (!add_u64(vaddr, load_bias, &guest_addr) || guest_addr < out->guest_base) {
            tcw_elf_unload(&use_ops, out);
            return TCW_LOAD_E_RANGE;
        }
        dest_offset = guest_addr - out->guest_base;
        if (dest_offset > out->memory_size ||
            memsz > out->memory_size - (size_t)dest_offset) {
            tcw_elf_unload(&use_ops, out);
            return TCW_LOAD_E_RANGE;
        }

        memcpy((unsigned char *)out->memory + (size_t)dest_offset,
               data + (size_t)offset, (size_t)filesz);

        segment = &out->segments[count++];
        segment->guest_address = guest_addr;
        segment->memory_size = memsz;
        segment->file_size = filesz;
        segment->flags = ((flags & PF_R) ? TCW_ELF_SEG_READ : 0u) |
                         ((flags & PF_W) ? TCW_ELF_SEG_WRITE : 0u) |
                         ((flags & PF_X) ? TCW_ELF_SEG_EXEC : 0u);
    }

    out->segment_count = count;
    return TCW_LOAD_OK;
}

void tcw_elf_unload(const struct tcw_elf_memory_ops *ops,
                    struct tcw_elf_loaded_image *image)
{
    struct tcw_elf_memory_ops use_ops;

    if (!image)
        return;
    select_ops(ops, &use_ops);
    if (image->memory)
        use_ops.deallocate(image->memory, use_ops.context);
    free(image->segments);
    memset(image, 0, sizeof(*image));
}

void *tcw_elf_guest_pointer(const struct tcw_elf_loaded_image *image,
                            uint64_t guest_address, size_t length)
{
    uint64_t offset;

    if (!image || !image->memory || guest_address < image->guest_base)
        return NULL;
    offset = guest_address - image->guest_base;
    if (offset > image->memory_size ||
        length > image->memory_size - (size_t)offset)
        return NULL;
    return (unsigned char *)image->memory + (size_t)offset;
}

const char *tcw_elf_load_error(int error)
{
    switch (error) {
    case TCW_LOAD_OK: return "success";
    case TCW_LOAD_E_ARGUMENT: return "invalid argument";
    case TCW_LOAD_E_FORMAT: return "invalid or unsupported ELF image";
    case TCW_LOAD_E_RANGE: return "guest image address range is invalid";
    case TCW_LOAD_E_MEMORY: return "unable to allocate guest image backing memory";
    case TCW_LOAD_E_METADATA: return "unable to allocate segment metadata";
    default: return "unknown ELF loading error";
    }
}
