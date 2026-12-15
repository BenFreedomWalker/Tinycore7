#include "hostfs_win32.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define O_WRONLY 1u
#define O_CREAT  0x40u
#define O_EXCL   0x80u
#define O_NONBLOCK 0x800u

int main(void)
{
    struct tcw_hostfs_win32 fs;
    struct tcw_syscall_host host;
    char temp_path[MAX_PATH], root[MAX_PATH], file_path[MAX_PATH];
    char data[8] = {0};
    int fd, duplicate, pipefd[2];

    assert(GetTempPathA(MAX_PATH, temp_path) != 0);
    assert(GetTempFileNameA(temp_path, "tcw", 0, root) != 0);
    assert(DeleteFileA(root));
    assert(CreateDirectoryA(root, NULL));

    assert(tcw_hostfs_win32_init(&fs, root) == 0);
    memset(&host, 0, sizeof(host));
    tcw_hostfs_win32_bind(&fs, &host);

    fd = host.open("/exclusive", O_CREAT | O_EXCL | O_WRONLY, 0600,
                   host.context);
    assert(fd >= 3);
    assert(host.close(fd, host.context) == 0);
    assert(host.open("/exclusive", O_CREAT | O_EXCL | O_WRONLY, 0600,
                     host.context) == -17);
    assert(snprintf(file_path, sizeof(file_path), "%s\\existing-dir", root) <
           (int)sizeof(file_path));
    assert(CreateDirectoryA(file_path, NULL));
    assert(host.open("/existing-dir", O_CREAT | O_EXCL | O_WRONLY, 0600,
                     host.context) == -17);

    assert(host.pipe(pipefd, host.context) == 0);
    assert(pipefd[0] >= 3 && pipefd[1] >= 3);
    assert(host.fcntl(pipefd[0], 4, O_NONBLOCK, host.context) == 0);
    duplicate = host.dup(pipefd[0], -1, host.context);
    assert(duplicate >= 3);
    assert(host.fcntl(duplicate, 3, 0, host.context) == O_NONBLOCK);
    assert(host.read(duplicate, data, sizeof(data), host.context) == -11);
    assert(host.read(pipefd[0], data, sizeof(data), host.context) == -11);
    assert(host.write(pipefd[1], "pipe", 4, host.context) == 4);
    assert(host.read(pipefd[0], data, sizeof(data), host.context) == 4);
    assert(memcmp(data, "pipe", 4) == 0);
    assert(host.read(pipefd[1], data, 1, host.context) == -9);
    assert(host.write(pipefd[0], "x", 1, host.context) == -9);
    assert(host.close(duplicate, host.context) == 0);
    assert(host.close(pipefd[0], host.context) == 0);
    assert(host.close(pipefd[1], host.context) == 0);

    tcw_hostfs_win32_destroy(&fs);
    assert(snprintf(file_path, sizeof(file_path), "%s\\exclusive", root) <
           (int)sizeof(file_path));
    assert(DeleteFileA(file_path));
    assert(snprintf(file_path, sizeof(file_path), "%s\\existing-dir", root) <
           (int)sizeof(file_path));
    assert(RemoveDirectoryA(file_path));
    assert(RemoveDirectoryA(root));
    puts("hostfs-win32: PASS");
    return 0;
}
