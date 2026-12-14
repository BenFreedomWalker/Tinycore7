#include "../src/loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void p16(unsigned char*p,unsigned v){p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);}
static void p32(unsigned char*p,unsigned long v){p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);p[2]=(unsigned char)(v>>16);p[3]=(unsigned char)(v>>24);}
static void p64(unsigned char*p,unsigned long long v){p32(p,(unsigned long)v);p32(p+4,(unsigned long)(v>>32));}
static void fixture(unsigned char*d,int dyn){unsigned char*h;memset(d,0,0x104);memcpy(d,"\177ELF",4);d[4]=TCW_ELFCLASS64;d[5]=1;d[6]=1;p16(d+16,dyn?3:2);p16(d+18,TCW_EM_X86_64);p32(d+20,1);p64(d+24,dyn?0x100:0x400100);p64(d+32,64);p16(d+52,64);p16(d+54,56);p16(d+56,1);h=d+64;p32(h,1);p32(h+4,5);p64(h+8,0x100);p64(h+16,dyn?0x100:0x400100);p64(h+32,4);p64(h+40,16);p64(h+48,0x1000);memcpy(d+0x100,"TCW!",4);}
static int ck(int ok,const char*n){printf("%s %s\n",ok?"PASS":"FAIL",n);return !ok;}
int main(void){unsigned char d[0x104],*p;struct tcw_elf_loaded_image im;int fail=0;fixture(d,0);fail+=ck(tcw_elf_load(d,sizeof(d),0,NULL,&im)==TCW_LOAD_OK,"load ET_EXEC");if(im.memory){p=tcw_elf_guest_pointer(&im,im.entry,4);fail+=ck(p&&!memcmp(p,"TCW!",4),"copy PT_LOAD bytes");p=tcw_elf_guest_pointer(&im,im.entry+4,12);fail+=ck(p&&!p[0]&&!p[11],"zero-fill BSS");fail+=ck(im.entry==0x400100&&im.segment_count==1,"preserve ET_EXEC addresses");fail+=ck(!tcw_elf_guest_pointer(&im,im.guest_base+im.memory_size,1),"reject out-of-range guest pointer");tcw_elf_unload(NULL,&im);}fixture(d,1);fail+=ck(tcw_elf_load(d,sizeof(d),0x10000000,NULL,&im)==TCW_LOAD_OK,"load ET_DYN");if(im.memory){fail+=ck(im.entry==0x10000100&&im.guest_base==0x10000000,"apply ET_DYN load bias");tcw_elf_unload(NULL,&im);}fail+=ck(tcw_elf_load(d,sizeof(d),0,NULL,NULL)==TCW_LOAD_E_ARGUMENT,"reject null output");return fail?EXIT_FAILURE:EXIT_SUCCESS;}
