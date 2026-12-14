#include "image.h"

#include <stdint.h>

static unsigned segment_permissions(uint32_t flags)
{
    unsigned permissions = 0;
    if (flags & TCW_ELF_SEG_READ) permissions |= TCW_MEM_READ;
    if (flags & TCW_ELF_SEG_WRITE) permissions |= TCW_MEM_WRITE;
    if (flags & TCW_ELF_SEG_EXEC) permissions |= TCW_MEM_EXEC;
    return permissions;
}

static void rollback(struct tcw_memory *memory,
                     const struct tcw_elf_loaded_image *image,
                     uint16_t mapped)
{
    while (mapped) {
        --mapped;
        (void)tcw_memory_unmap(memory, image->segments[mapped].guest_address);
    }
}

int tcw_elf_map_image(const struct tcw_elf_loaded_image *image,
                      struct tcw_memory *memory)
{
    uint16_t i;

    if (!image || !memory || !image->memory || !image->segments ||
        image->segment_count == 0)
        return TCW_IMAGE_E_ARGUMENT;

    for (i = 0; i < image->segment_count; ++i) {
        const struct tcw_elf_segment *segment = &image->segments[i];
        const unsigned char *source;
        int rc;

        if (segment->memory_size == 0 ||
            segment->memory_size > (uint64_t)SIZE_MAX ||
            segment->file_size > segment->memory_size) {
            rollback(memory, image, i);
            return TCW_IMAGE_E_RANGE;
        }

        source = (const unsigned char *)tcw_elf_guest_pointer(
            image, segment->guest_address, (size_t)segment->file_size);
        if (!source && segment->file_size != 0) {
            rollback(memory, image, i);
            return TCW_IMAGE_E_RANGE;
        }

        /* Map writable during initialization, then apply ELF permissions. */
        rc = tcw_memory_map(memory, segment->guest_address,
                            (size_t)segment->memory_size,
                            TCW_MEM_READ | TCW_MEM_WRITE);
        if (rc != TCW_MEMORY_OK) {
            rollback(memory, image, i);
            return TCW_IMAGE_E_MAP;
        }

        if (segment->file_size != 0) {
            rc = tcw_memory_write(memory, segment->guest_address, source,
                                  (size_t)segment->file_size);
            if (rc != TCW_MEMORY_OK) {
                (void)tcw_memory_unmap(memory, segment->guest_address);
                rollback(memory, image, i);
                return TCW_IMAGE_E_COPY;
            }
        }

        rc = tcw_memory_protect(memory, segment->guest_address,
                                segment_permissions(segment->flags));
        if (rc != TCW_MEMORY_OK) {
            (void)tcw_memory_unmap(memory, segment->guest_address);
            rollback(memory, image, i);
            return TCW_IMAGE_E_PROTECT;
        }
    }

    return TCW_IMAGE_OK;
}

const char *tcw_image_error(int error)
{
    switch (error) {
    case TCW_IMAGE_OK: return "success";
    case TCW_IMAGE_E_ARGUMENT: return "invalid argument";
    case TCW_IMAGE_E_RANGE: return "invalid or unrepresentable segment range";
    case TCW_IMAGE_E_MAP: return "unable to map ELF segment";
    case TCW_IMAGE_E_COPY: return "unable to initialize ELF segment";
    case TCW_IMAGE_E_PROTECT: return "unable to apply ELF segment permissions";
    default: return "unknown ELF mapping error";
    }
}
