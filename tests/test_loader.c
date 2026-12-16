#include "../src/loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put16(unsigned char *p, unsigned value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
}

static void put32(unsigned char *p, unsigned long value)
{
    p[0] = (unsigned char)value;
    p[1] = (unsigned char)(value >> 8);
    p[2] = (unsigned char)(value >> 16);
    p[3] = (unsigned char)(value >> 24);
}

static void put64(unsigned char *p, unsigned long long value)
{
    put32(p, (unsigned long)value);
    put32(p + 4, (unsigned long)(value >> 32));
}

static void make_elf64(unsigned char *data, int dynamic)
{
    unsigned char *ph;
    memset(data, 0, 0x104);
    memcpy(data, "\177ELF", 4);
    data[4] = TCW_ELFCLASS64;
    data[5] = 1;
    data[6] = 1;
    put16(data + 16, dynamic ? 3 : 2);
    put16(data + 18, TCW_EM_X86_64);
    put32(data + 20, 1);
    put64(data + 24, dynamic ? 0x100 : 0x400100);
    put64(data + 32, 64);
    put16(data + 52, 64);
    put16(data + 54, 56);
    put16(data + 56, 1);
    ph = data + 64;
    put32(ph, 1);
    put32(ph + 4, 5);
    put64(ph + 8, 0x100);
    put64(ph + 16, dynamic ? 0x100 : 0x400100);
    put64(ph + 32, 4);
    put64(ph + 40, 16);
    put64(ph + 48, 0x1000);
    memcpy(data + 0x100, "TCW!", 4);
}

static void make_elf32(unsigned char *data)
{
    unsigned char *ph;
    memset(data, 0, 0x84);
    memcpy(data, "\177ELF", 4);
    data[4] = TCW_ELFCLASS32;
    data[5] = 1;
    data[6] = 1;
    put16(data + 16, 2);
    put16(data + 18, TCW_EM_386);
    put32(data + 20, 1);
    put32(data + 24, 0x8048080);
    put32(data + 28, 52);
    put16(data + 40, 52);
    put16(data + 42, 32);
    put16(data + 44, 1);
    ph = data + 52;
    put32(ph, 1);
    put32(ph + 4, 0x80);
    put32(ph + 8, 0x8048080);
    put32(ph + 16, 4);
    put32(ph + 20, 8);
    put32(ph + 24, 5);
    put32(ph + 28, 0x1000);
    memcpy(data + 0x80, "X86!", 4);
}

static int check(int condition, const char *name)
{
    printf("%s %s\n", condition ? "PASS" : "FAIL", name);
    return condition ? 0 : 1;
}

int main(void)
{
    unsigned char fixture64[0x104];
    unsigned char fixture32[0x84];
    struct tcw_elf_loaded_image image;
    unsigned char *entry;
    int failures = 0;

    make_elf64(fixture64, 0);
    failures += check(tcw_elf_load(fixture64, sizeof(fixture64), 0,
                                   NULL, &image) == TCW_LOAD_OK,
                      "load ELF64 ET_EXEC");
    if (image.memory) {
        entry = (unsigned char *)tcw_elf_guest_pointer(&image, image.entry, 4);
        failures += check(entry && memcmp(entry, "TCW!", 4) == 0,
                          "copy ELF64 PT_LOAD bytes");
        entry = (unsigned char *)tcw_elf_guest_pointer(&image, image.entry + 4, 12);
        failures += check(entry && entry[0] == 0 && entry[11] == 0,
                          "zero-fill ELF64 BSS");
        failures += check(image.entry == 0x400100 && image.segment_count == 1,
                          "preserve ELF64 ET_EXEC addresses");
        failures += check(tcw_elf_guest_pointer(&image,
                          image.guest_base + image.memory_size, 1) == NULL,
                          "reject out-of-range guest pointer");
        tcw_elf_unload(NULL, &image);
    }

    make_elf64(fixture64, 1);
    failures += check(tcw_elf_load(fixture64, sizeof(fixture64), 0x10000000,
                                   NULL, &image) == TCW_LOAD_OK,
                      "load ELF64 ET_DYN");
    if (image.memory) {
        failures += check(image.entry == 0x10000100 &&
                          image.guest_base == 0x10000000,
                          "apply ELF64 ET_DYN load bias");
        tcw_elf_unload(NULL, &image);
    }

    make_elf32(fixture32);
    failures += check(tcw_elf_load(fixture32, sizeof(fixture32), 0,
                                   NULL, &image) == TCW_LOAD_OK,
                      "load ELF32 ET_EXEC");
    if (image.memory) {
        entry = (unsigned char *)tcw_elf_guest_pointer(&image, image.entry, 4);
        failures += check(entry && memcmp(entry, "X86!", 4) == 0,
                          "copy ELF32 PT_LOAD bytes");
        failures += check(image.entry == 0x8048080,
                          "preserve ELF32 guest entry");
        tcw_elf_unload(NULL, &image);
    }

    make_elf64(fixture64, 0);
    put32(fixture64 + 20, 0);
    failures += check(tcw_elf_load(fixture64, sizeof(fixture64), 0,
                                   NULL, &image) == TCW_LOAD_E_FORMAT,
                      "reject invalid ELF64 header version");

    make_elf32(fixture32);
    put32(fixture32 + 20, 2);
    failures += check(tcw_elf_load(fixture32, sizeof(fixture32), 0,
                                   NULL, &image) == TCW_LOAD_E_FORMAT,
                      "reject invalid ELF32 header version");

    make_elf32(fixture32);
    put32(fixture32 + 52 + 20, 0x80000000u);
    failures += check(tcw_elf_load(fixture32, sizeof(fixture32), 0,
                                   NULL, &image) == TCW_LOAD_E_FORMAT,
                      "reject ELF32 segment beyond 4 GiB");

    make_elf32(fixture32);
    put16(fixture32 + 16, 3);
    failures += check(tcw_elf_load(fixture32, sizeof(fixture32),
                                   UINT64_C(0x100000000), NULL, &image) ==
                      TCW_LOAD_E_RANGE,
                      "reject ELF32 load bias beyond 4 GiB");

    failures += check(tcw_elf_load(fixture64, sizeof(fixture64), 0,
                                   NULL, NULL) == TCW_LOAD_E_ARGUMENT,
                      "reject null output");
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
