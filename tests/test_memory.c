#include "../src/memory.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        ++failures; \
    } \
} while (0)

static void test_mapping_and_access(void)
{
    struct tcw_memory memory;
    const char message[] = "tiny";
    char output[sizeof(message)] = {0};

    CHECK(tcw_memory_init(&memory, 64) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, UINT64_C(0x400000), 4096,
                         TCW_MEM_READ | TCW_MEM_WRITE | TCW_MEM_EXEC) == TCW_MEMORY_OK);
    CHECK(tcw_memory_write(&memory, UINT64_C(0x400100), message,
                           sizeof(message)) == TCW_MEMORY_OK);
    CHECK(tcw_memory_read(&memory, UINT64_C(0x400100), output,
                          sizeof(output)) == TCW_MEMORY_OK);
    CHECK(memcmp(message, output, sizeof(message)) == 0);
    CHECK(tcw_memory_fetch(&memory, UINT64_C(0x400100), output,
                           sizeof(output)) == TCW_MEMORY_OK);
    tcw_memory_destroy(&memory);
}

static void test_permissions(void)
{
    struct tcw_memory memory;
    char byte = 'x';

    CHECK(tcw_memory_init(&memory, 32) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, 0x1000, 256, TCW_MEM_READ) == TCW_MEMORY_OK);
    CHECK(tcw_memory_read(&memory, 0x1000, &byte, 1) == TCW_MEMORY_OK);
    CHECK(tcw_memory_write(&memory, 0x1000, &byte, 1) == TCW_MEMORY_E_PERMISSION);
    CHECK(tcw_memory_fetch(&memory, 0x1000, &byte, 1) == TCW_MEMORY_E_PERMISSION);
    CHECK(tcw_memory_protect(&memory, 0x1000, TCW_MEM_READ | TCW_MEM_EXEC) == TCW_MEMORY_OK);
    CHECK(tcw_memory_fetch(&memory, 0x1000, &byte, 1) == TCW_MEMORY_OK);
    tcw_memory_destroy(&memory);
}

static void test_sparse_regions_and_overlap(void)
{
    struct tcw_memory memory;

    CHECK(tcw_memory_init(&memory, 64) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, 0x900000, 4096, TCW_MEM_READ) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, 0x1000, 4096, TCW_MEM_READ) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, 0x1800, 4096, TCW_MEM_READ) == TCW_MEMORY_E_OVERLAP);
    CHECK(tcw_memory_read(&memory, 0x1000, &(char){0}, 1) == TCW_MEMORY_OK);
    CHECK(tcw_memory_read(&memory, 0x8fffff, &(char){0}, 1) == TCW_MEMORY_E_NOT_MAPPED);
    tcw_memory_destroy(&memory);
}

static void test_bounds_and_unmap(void)
{
    struct tcw_memory memory;
    char bytes[2];

    CHECK(tcw_memory_init(&memory, 32) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, 0xfffff000u, 4096, TCW_MEM_READ) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, UINT64_C(0x100000000), 1, TCW_MEM_READ) == TCW_MEMORY_E_RANGE);
    CHECK(tcw_memory_read(&memory, 0xffffffffu, bytes, 2) == TCW_MEMORY_E_RANGE);
    CHECK(tcw_memory_unmap(&memory, 0xfffff000u) == TCW_MEMORY_OK);
    CHECK(tcw_memory_unmap(&memory, 0xfffff000u) == TCW_MEMORY_E_NOT_MAPPED);
    tcw_memory_destroy(&memory);
}

static void test_access_across_adjacent_regions(void)
{
    struct tcw_memory memory;
    const unsigned char input[4] = {0x12, 0x34, 0x56, 0x78};
    unsigned char output[4] = {0};

    CHECK(tcw_memory_init(&memory, 32) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, 0x1000, 2,
                         TCW_MEM_READ | TCW_MEM_WRITE | TCW_MEM_EXEC) == TCW_MEMORY_OK);
    CHECK(tcw_memory_map(&memory, 0x1002, 2,
                         TCW_MEM_READ | TCW_MEM_WRITE | TCW_MEM_EXEC) == TCW_MEMORY_OK);
    CHECK(tcw_memory_write(&memory, 0x1000, input, sizeof(input)) == TCW_MEMORY_OK);
    CHECK(tcw_memory_read(&memory, 0x1000, output, sizeof(output)) == TCW_MEMORY_OK);
    CHECK(memcmp(input, output, sizeof(input)) == 0);
    memset(output, 0, sizeof(output));
    CHECK(tcw_memory_fetch(&memory, 0x1000, output, sizeof(output)) == TCW_MEMORY_OK);
    CHECK(memcmp(input, output, sizeof(input)) == 0);

    CHECK(tcw_memory_protect(&memory, 0x1002,
                             TCW_MEM_READ) == TCW_MEMORY_OK);
    CHECK(tcw_memory_fetch(&memory, 0x1000, output, sizeof(output)) ==
          TCW_MEMORY_E_PERMISSION);
    memset(output, 0xA5, sizeof(output));
    CHECK(tcw_memory_write(&memory, 0x1000, output, sizeof(output)) ==
          TCW_MEMORY_E_PERMISSION);
    memset(output, 0, sizeof(output));
    CHECK(tcw_memory_read(&memory, 0x1000, output, sizeof(output)) ==
          TCW_MEMORY_OK);
    CHECK(output[0] == input[0] && output[1] == input[1] &&
          output[2] == input[2] && output[3] == input[3]);
    tcw_memory_destroy(&memory);
}

int main(void)
{
    test_mapping_and_access();
    test_permissions();
    test_sparse_regions_and_overlap();
    test_bounds_and_unmap();
    test_access_across_adjacent_regions();

    if (failures) {
        fprintf(stderr, "%d memory test(s) failed\n", failures);
        return 1;
    }
    puts("5 memory test groups passed");
    return 0;
}
