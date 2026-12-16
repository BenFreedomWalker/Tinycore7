#include "elf.h"

#include <string.h>

#define EI_NIDENT 16u
#define ET_EXEC 2u
#define ET_DYN 3u
#define PT_LOAD 1u
#define PF_X 1u

static uint16_t rd16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const unsigned char *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static int range_ok(size_t size, uint64_t offset, uint64_t length)
{
    return offset <= (uint64_t)size && length <= (uint64_t)size - offset;
}

static int power_of_two_or_small(uint64_t value)
{
    return value <= 1 || (value & (value - 1)) == 0;
}

int tcw_elf_inspect(const void *data, size_t size, struct tcw_elf_image *out)
{
    const unsigned char *p = (const unsigned char *)data;
    uint8_t cls;
    uint16_t type, machine, ehsize, phentsize, phnum;
    uint64_t phoff, entry;
    uint16_t loads = 0;
    int entry_executable = 0;
    unsigned i;

    if (!data || !out)
        return TCW_ELF_E_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (size < EI_NIDENT)
        return TCW_ELF_E_TRUNCATED;
    if (p[0] != 0x7f || p[1] != 'E' || p[2] != 'L' || p[3] != 'F')
        return TCW_ELF_E_MAGIC;
    cls = p[4];
    if (cls != TCW_ELFCLASS32 && cls != TCW_ELFCLASS64)
        return TCW_ELF_E_CLASS;
    if (p[5] != 1)
        return TCW_ELF_E_ENDIAN;
    if (p[6] != 1)
        return TCW_ELF_E_VERSION;
    if (size >= 24 && rd32(p + 20) != 1)
        return TCW_ELF_E_VERSION;

    if (cls == TCW_ELFCLASS32) {
        if (size < 52)
            return TCW_ELF_E_TRUNCATED;
        type = rd16(p + 16);
        machine = rd16(p + 18);
        entry = rd32(p + 24);
        phoff = rd32(p + 28);
        ehsize = rd16(p + 40);
        phentsize = rd16(p + 42);
        phnum = rd16(p + 44);
        if (ehsize < 52 || ehsize > size)
            return TCW_ELF_E_HEADER;
        if (phnum && phentsize < 32)
            return TCW_ELF_E_PROGRAM_HEADERS;
    } else {
        if (size < 64)
            return TCW_ELF_E_TRUNCATED;
        type = rd16(p + 16);
        machine = rd16(p + 18);
        entry = rd64(p + 24);
        phoff = rd64(p + 32);
        ehsize = rd16(p + 52);
        phentsize = rd16(p + 54);
        phnum = rd16(p + 56);
        if (ehsize < 64 || ehsize > size)
            return TCW_ELF_E_HEADER;
        if (phnum && phentsize < 56)
            return TCW_ELF_E_PROGRAM_HEADERS;
    }

    if (machine != TCW_EM_386 && machine != TCW_EM_X86_64)
        return TCW_ELF_E_MACHINE;
    if ((cls == TCW_ELFCLASS32 && machine != TCW_EM_386) ||
        (cls == TCW_ELFCLASS64 && machine != TCW_EM_X86_64))
        return TCW_ELF_E_MACHINE;
    if (type != ET_EXEC && type != ET_DYN)
        return TCW_ELF_E_TYPE;
    if (phnum && (!phoff || !range_ok(size, phoff, (uint64_t)phentsize * phnum)))
        return TCW_ELF_E_PROGRAM_HEADERS;

    for (i = 0; i < phnum; ++i) {
        const unsigned char *h = p + (size_t)phoff + (size_t)i * phentsize;
        uint32_t ptype, flags;
        uint64_t offset, vaddr, filesz, memsz, align;

        if (cls == TCW_ELFCLASS32) {
            ptype = rd32(h);
            offset = rd32(h + 4);
            vaddr = rd32(h + 8);
            filesz = rd32(h + 16);
            memsz = rd32(h + 20);
            flags = rd32(h + 24);
            align = rd32(h + 28);
        } else {
            ptype = rd32(h);
            flags = rd32(h + 4);
            offset = rd64(h + 8);
            vaddr = rd64(h + 16);
            filesz = rd64(h + 32);
            memsz = rd64(h + 40);
            align = rd64(h + 48);
        }
        if (ptype != PT_LOAD)
            continue;
        if (filesz > memsz || !range_ok(size, offset, filesz) ||
            !power_of_two_or_small(align) ||
            (align > 1 && (vaddr % align) != (offset % align)) ||
            vaddr > UINT64_MAX - memsz ||
            (cls == TCW_ELFCLASS32 &&
             memsz > UINT64_C(0x100000000) - vaddr))
            return TCW_ELF_E_SEGMENT;
        ++loads;
        if ((flags & PF_X) && entry >= vaddr && entry < vaddr + memsz)
            entry_executable = 1;
    }

    if (loads == 0)
        return TCW_ELF_E_SEGMENT;
    if (!entry_executable)
        return TCW_ELF_E_ENTRY;

    out->elf_class = cls;
    out->machine = machine;
    out->type = type;
    out->entry = entry;
    out->program_header_offset = phoff;
    out->program_header_entry_size = phentsize;
    out->program_header_count = phnum;
    out->load_segment_count = loads;
    return TCW_ELF_OK;
}

const char *tcw_elf_error(int error)
{
    switch (error) {
    case TCW_ELF_OK: return "success";
    case TCW_ELF_E_ARGUMENT: return "invalid argument";
    case TCW_ELF_E_TRUNCATED: return "truncated ELF file";
    case TCW_ELF_E_MAGIC: return "not an ELF file";
    case TCW_ELF_E_CLASS: return "unsupported ELF class";
    case TCW_ELF_E_ENDIAN: return "only little-endian ELF is supported";
    case TCW_ELF_E_VERSION: return "unsupported ELF version";
    case TCW_ELF_E_MACHINE: return "unsupported or mismatched CPU architecture";
    case TCW_ELF_E_TYPE: return "unsupported ELF object type";
    case TCW_ELF_E_HEADER: return "invalid ELF header size";
    case TCW_ELF_E_PROGRAM_HEADERS: return "invalid program-header table";
    case TCW_ELF_E_SEGMENT: return "invalid loadable segment";
    case TCW_ELF_E_ENTRY: return "entry point is not inside an executable segment";
    default: return "unknown ELF error";
    }
}
