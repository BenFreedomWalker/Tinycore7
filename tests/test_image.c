#include "../src/image.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

static void test_map_segments_and_permissions(void)
{
    unsigned char backing[32];
    struct tcw_elf_segment segments[2];
    struct tcw_elf_loaded_image image;
    struct tcw_memory memory;
    unsigned char bytes[8];

    memset(backing, 0, sizeof(backing));
    memcpy(backing, "TEXT", 4);
    memcpy(backing + 16, "DATA", 4);
    memset(segments, 0, sizeof(segments));
    segments[0].guest_address = 0x400000;
    segments[0].memory_size = 8;
    segments[0].file_size = 4;
    segments[0].flags = TCW_ELF_SEG_READ | TCW_ELF_SEG_EXEC;
    segments[1].guest_address = 0x400010;
    segments[1].memory_size = 8;
    segments[1].file_size = 4;
    segments[1].flags = TCW_ELF_SEG_READ | TCW_ELF_SEG_WRITE;
    memset(&image, 0, sizeof(image));
    image.memory = backing;
    image.memory_size = sizeof(backing);
    image.guest_base = 0x400000;
    image.segment_count = 2;
    image.segments = segments;

    CHECK(tcw_memory_init(&memory, 32) == TCW_MEMORY_OK);
    CHECK(tcw_elf_map_image(&image, &memory) == TCW_IMAGE_OK);
    CHECK(tcw_memory_fetch(&memory, 0x400000, bytes, 4) == TCW_MEMORY_OK);
    CHECK(memcmp(bytes, "TEXT", 4) == 0);
    CHECK(tcw_memory_read(&memory, 0x400004, bytes, 4) == TCW_MEMORY_OK);
    CHECK(bytes[0] == 0 && bytes[3] == 0);
    CHECK(tcw_memory_write(&memory, 0x400000, "FAIL", 4) == TCW_MEMORY_E_PERMISSION);
    CHECK(tcw_memory_write(&memory, 0x400010, "OK!!", 4) == TCW_MEMORY_OK);
    CHECK(tcw_memory_fetch(&memory, 0x400010, bytes, 1) == TCW_MEMORY_E_PERMISSION);
    tcw_memory_destroy(&memory);
}

static void test_rollback_on_overlap(void)
{
    unsigned char backing[16] = {0};
    struct tcw_elf_segment segments[2];
    struct tcw_elf_loaded_image image;
    struct tcw_memory memory;

    memset(segments, 0, sizeof(segments));
    segments[0].guest_address = 0x1000;
    segments[0].memory_size = 16;
    segments[0].flags = TCW_ELF_SEG_READ;
    segments[1].guest_address = 0x1008;
    segments[1].memory_size = 16;
    segments[1].flags = TCW_ELF_SEG_READ;
    memset(&image, 0, sizeof(image));
    image.memory = backing;
    image.memory_size = sizeof(backing);
    image.guest_base = 0x1000;
    image.segment_count = 2;
    image.segments = segments;

    CHECK(tcw_memory_init(&memory, 32) == TCW_MEMORY_OK);
    CHECK(tcw_elf_map_image(&image, &memory) == TCW_IMAGE_E_MAP);
    CHECK(memory.count == 0);
    tcw_memory_destroy(&memory);
}

int main(void)
{
    test_map_segments_and_permissions();
    test_rollback_on_overlap();
    if (failures) {
        fprintf(stderr, "%d image mapping test(s) failed\n", failures);
        return 1;
    }
    puts("2 image mapping test groups passed");
    return 0;
}
