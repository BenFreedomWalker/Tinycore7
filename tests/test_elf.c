#include "../src/elf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int condition, const char *name)
{
    if (condition)
        printf("PASS %s\n", name);
    else {
        printf("FAIL %s\n", name);
        ++failures;
    }
}

static unsigned char *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    unsigned char *data;
    long length;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    length = ftell(f);
    if (length < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    data = (unsigned char *)malloc((size_t)length);
    if (!data) { fclose(f); return NULL; }
    if (fread(data, 1, (size_t)length, f) != (size_t)length) {
        free(data); fclose(f); return NULL;
    }
    fclose(f);
    *size = (size_t)length;
    return data;
}

int main(int argc, char **argv)
{
    struct tcw_elf_image image;
    unsigned char bad[64];
    unsigned char *data;
    size_t size = 0;
    int rc;

    check(tcw_elf_inspect(NULL, 0, &image) == TCW_ELF_E_ARGUMENT,
          "reject null input");
    memset(bad, 0, sizeof(bad));
    check(tcw_elf_inspect(bad, sizeof(bad), &image) == TCW_ELF_E_MAGIC,
          "reject invalid ELF magic");
    memcpy(bad, "\177ELF", 4);
    bad[4] = 3;
    bad[5] = 1;
    bad[6] = 1;
    check(tcw_elf_inspect(bad, sizeof(bad), &image) == TCW_ELF_E_CLASS,
          "reject unknown ELF class");

    if (argc > 1) {
        data = read_file(argv[1], &size);
        check(data != NULL, "read supplied ELF fixture");
        if (data) {
            rc = tcw_elf_inspect(data, size, &image);
            if (rc == TCW_ELF_OK) {
                printf("INFO class=%u machine=%u entry=0x%llx load_segments=%u\n",
                       (unsigned)image.elf_class, (unsigned)image.machine,
                       (unsigned long long)image.entry,
                       (unsigned)image.load_segment_count);
            } else {
                printf("INFO parser: %s (%d)\n", tcw_elf_error(rc), rc);
            }
            check(rc == TCW_ELF_OK, "inspect real ELF executable");
            free(data);
        }
    } else {
        printf("SKIP real ELF fixture (pass an ELF path)\n");
    }

    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
