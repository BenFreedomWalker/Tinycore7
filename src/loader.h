#ifndef TCW_LOADER_H
#define TCW_LOADER_H
#include "elf.h"
#include <stddef.h>
#include <stdint.h>
#define TCW_ELF_PAGE_SIZE 4096u
enum tcw_elf_segment_flags { TCW_ELF_SEG_EXEC=1u, TCW_ELF_SEG_WRITE=2u, TCW_ELF_SEG_READ=4u };
struct tcw_elf_segment { uint64_t guest_address, memory_size, file_size; uint32_t flags; };
struct tcw_elf_memory_ops { void *(*allocate)(size_t,void *); void (*deallocate)(void *,void *); void *context; };
struct tcw_elf_loaded_image { void *memory; size_t memory_size; uint64_t guest_base,entry,load_bias; uint16_t segment_count; struct tcw_elf_segment *segments; };
enum { TCW_LOAD_OK=0, TCW_LOAD_E_ARGUMENT=-20, TCW_LOAD_E_FORMAT=-21, TCW_LOAD_E_RANGE=-22, TCW_LOAD_E_MEMORY=-23, TCW_LOAD_E_METADATA=-24 };
/* Loads PT_LOAD bytes into a host backing buffer. Does not execute code, apply relocations, load PT_INTERP, or enforce page protections. ET_DYN is based at preferred_base; ET_EXEC addresses are preserved. Custom allocation callbacks must be a pair and reused for unload. */
int tcw_elf_load(const void *,size_t,uint64_t,const struct tcw_elf_memory_ops *,struct tcw_elf_loaded_image *);
void tcw_elf_unload(const struct tcw_elf_memory_ops *,struct tcw_elf_loaded_image *);
void *tcw_elf_guest_pointer(const struct tcw_elf_loaded_image *,uint64_t,size_t);
const char *tcw_elf_load_error(int);
#endif
