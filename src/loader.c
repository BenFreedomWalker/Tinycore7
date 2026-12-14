#include "loader.h"
#include <stdlib.h>
#include <string.h>
#define PT_LOAD 1u
#define PF_X 1u
#define PF_W 2u
#define PF_R 4u
#define ET_DYN 3u
static uint32_t rd32(const unsigned char*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint64_t rd64(const unsigned char*p){return (uint64_t)rd32(p)|((uint64_t)rd32(p+4)<<32);}
static uint64_t align_down(uint64_t v){return v&~((uint64_t)TCW_ELF_PAGE_SIZE-1u);}
static int align_up(uint64_t v,uint64_t*r){uint64_t m=(uint64_t)TCW_ELF_PAGE_SIZE-1u;if(v>UINT64_MAX-m)return 0;*r=(v+m)&~m;return 1;}
static int add_u64(uint64_t a,uint64_t b,uint64_t*r){if(a>UINT64_MAX-b)return 0;*r=a+b;return 1;}
static void get_phdr(const unsigned char*d,const struct tcw_elf_image*e,unsigned i,uint32_t*t,uint32_t*f,uint64_t*o,uint64_t*v,uint64_t*fs,uint64_t*ms){const unsigned char*p=d+(size_t)e->program_header_offset+(size_t)i*e->program_header_entry_size;if(e->elf_class==TCW_ELFCLASS32){*t=rd32(p);*o=rd32(p+4);*v=rd32(p+8);*fs=rd32(p+16);*ms=rd32(p+20);*f=rd32(p+24);}else{*t=rd32(p);*f=rd32(p+4);*o=rd64(p+8);*v=rd64(p+16);*fs=rd64(p+32);*ms=rd64(p+40);}}
static void*default_allocate(size_t n,void*c){(void)c;return calloc(1,n);}
static void default_deallocate(void*p,void*c){(void)c;free(p);}
static void select_ops(const struct tcw_elf_memory_ops*o,struct tcw_elf_memory_ops*s){s->allocate=o&&o->allocate?o->allocate:default_allocate;s->deallocate=o&&o->deallocate?o->deallocate:default_deallocate;s->context=o?o->context:NULL;}
int tcw_elf_load(const void*input,size_t size,uint64_t preferred,const struct tcw_elf_memory_ops*ops,struct tcw_elf_loaded_image*out){const unsigned char*d=(const unsigned char*)input;struct tcw_elf_image elf;struct tcw_elf_memory_ops memops;uint64_t low=UINT64_MAX,high=0,bias=0,span,entry;uint16_t count=0;unsigned i;int rc;if(!input||!out)return TCW_LOAD_E_ARGUMENT;memset(out,0,sizeof(*out));if(ops&&(!!ops->allocate!=!!ops->deallocate))return TCW_LOAD_E_ARGUMENT;select_ops(ops,&memops);rc=tcw_elf_inspect(input,size,&elf);if(rc!=TCW_ELF_OK)return TCW_LOAD_E_FORMAT;
for(i=0;i<elf.program_header_count;i++){uint32_t t,f;uint64_t o,v,fs,ms,end,pageend;get_phdr(d,&elf,i,&t,&f,&o,&v,&fs,&ms);(void)f;(void)o;(void)fs;if(t!=PT_LOAD||!ms)continue;if(!add_u64(v,ms,&end)||!align_up(end,&pageend))return TCW_LOAD_E_RANGE;if(align_down(v)<low)low=align_down(v);if(pageend>high)high=pageend;++count;}
if(!count||low==UINT64_MAX||high<=low)return TCW_LOAD_E_RANGE;if(elf.type==ET_DYN){if(preferred<low)return TCW_LOAD_E_RANGE;bias=preferred-low;}span=high-low;if(span>(uint64_t)SIZE_MAX||elf.entry>UINT64_MAX-bias)return TCW_LOAD_E_RANGE;entry=elf.entry+bias;
out->memory=memops.allocate((size_t)span,memops.context);if(!out->memory)return TCW_LOAD_E_MEMORY;out->segments=(struct tcw_elf_segment*)calloc(count,sizeof(*out->segments));if(!out->segments){memops.deallocate(out->memory,memops.context);memset(out,0,sizeof(*out));return TCW_LOAD_E_METADATA;}out->memory_size=(size_t)span;out->guest_base=low+bias;out->entry=entry;out->load_bias=bias;count=0;
for(i=0;i<elf.program_header_count;i++){uint32_t t,f;uint64_t o,v,fs,ms,ga,off;struct tcw_elf_segment*s;get_phdr(d,&elf,i,&t,&f,&o,&v,&fs,&ms);if(t!=PT_LOAD||!ms)continue;if(!add_u64(v,bias,&ga)||ga<out->guest_base){tcw_elf_unload(&memops,out);return TCW_LOAD_E_RANGE;}off=ga-out->guest_base;if(off>out->memory_size||ms>out->memory_size-(size_t)off){tcw_elf_unload(&memops,out);return TCW_LOAD_E_RANGE;}memcpy((unsigned char*)out->memory+(size_t)off,d+(size_t)o,(size_t)fs);/* calloc provides zero-filled BSS. */s=&out->segments[count++];s->guest_address=ga;s->memory_size=ms;s->file_size=fs;s->flags=((f&PF_R)?TCW_ELF_SEG_READ:0u)|((f&PF_W)?TCW_ELF_SEG_WRITE:0u)|((f&PF_X)?TCW_ELF_SEG_EXEC:0u);}
out->segment_count=count;return TCW_LOAD_OK;}
void tcw_elf_unload(const struct tcw_elf_memory_ops*ops,struct tcw_elf_loaded_image*image){struct tcw_elf_memory_ops m;if(!image)return;select_ops(ops,&m);if(image->memory)m.deallocate(image->memory,m.context);free(image->segments);memset(image,0,sizeof(*image));}
void*tcw_elf_guest_pointer(const struct tcw_elf_loaded_image*i,uint64_t a,size_t n){uint64_t off;if(!i||!i->memory||a<i->guest_base)return NULL;off=a-i->guest_base;if(off>i->memory_size||n>i->memory_size-(size_t)off)return NULL;return(unsigned char*)i->memory+(size_t)off;}
const char*tcw_elf_load_error(int e){switch(e){case TCW_LOAD_OK:return"success";case TCW_LOAD_E_ARGUMENT:return"invalid argument";case TCW_LOAD_E_FORMAT:return"invalid or unsupported ELF image";case TCW_LOAD_E_RANGE:return"guest image address range is invalid";case TCW_LOAD_E_MEMORY:return"unable to allocate guest image backing memory";case TCW_LOAD_E_METADATA:return"unable to allocate segment metadata";default:return"unknown ELF loading error";}}
