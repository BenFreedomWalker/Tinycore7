#ifndef TCW_ELF_H
#define TCW_ELF_H

#include <stddef.h>
#include <stdint.h>

enum tcw_elf_class {
    TCW_ELFCLASS32 = 1,
    TCW_ELFCLASS64 = 2
};

enum tcw_elf_machine {
    TCW_EM_386 = 3,
    TCW_EM_X86_64 = 62
};

struct tcw_elf_image {
    uint8_t elf_class;
    uint16_t machine;
    uint16_t type;
    uint64_t entry;
    uint64_t program_header_offset;
    uint16_t program_header_entry_size;
    uint16_t program_header_count;
    uint16_t load_segment_count;
};

/* Parse and validate the ELF header and program-header table in memory.
 * This does not map or execute the image. Returns 0 on success. */
int tcw_elf_inspect(const void *data, size_t size, struct tcw_elf_image *out);
const char *tcw_elf_error(int error);

enum {
    TCW_ELF_OK = 0,
    TCW_ELF_E_ARGUMENT = -1,
    TCW_ELF_E_TRUNCATED = -2,
    TCW_ELF_E_MAGIC = -3,
    TCW_ELF_E_CLASS = -4,
    TCW_ELF_E_ENDIAN = -5,
    TCW_ELF_E_VERSION = -6,
    TCW_ELF_E_MACHINE = -7,
    TCW_ELF_E_TYPE = -8,
    TCW_ELF_E_HEADER = -9,
    TCW_ELF_E_PROGRAM_HEADERS = -10,
    TCW_ELF_E_SEGMENT = -11,
    TCW_ELF_E_ENTRY = -12
};

#endif
