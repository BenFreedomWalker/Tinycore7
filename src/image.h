#ifndef TCW_IMAGE_H
#define TCW_IMAGE_H

#include "loader.h"
#include "memory.h"

/* Maps each PT_LOAD segment as an independent guest region.
 * File bytes are copied, BSS remains zero-filled, and final ELF permissions
 * are applied after initialization. On failure, regions mapped by this call
 * are rolled back; pre-existing guest mappings are left untouched. */
enum {
    TCW_IMAGE_OK = 0,
    TCW_IMAGE_E_ARGUMENT = -1,
    TCW_IMAGE_E_RANGE = -2,
    TCW_IMAGE_E_MAP = -3,
    TCW_IMAGE_E_COPY = -4,
    TCW_IMAGE_E_PROTECT = -5
};

int tcw_elf_map_image(const struct tcw_elf_loaded_image *image,
                      struct tcw_memory *memory);
const char *tcw_image_error(int error);

#endif
