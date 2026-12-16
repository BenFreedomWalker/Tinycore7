#include "hostfs_win32.h"

#include <stdlib.h>
#include <stdio.h>
#include <limits.h>
#include <string.h>

#define O_WRONLY 1u
#define O_CREAT  0x40u
#define O_EXCL   0x80u
#define O_TRUNC  0x200u
#define O_APPEND 0x400u
#define O_DIRECTORY 0x10000u
#define O_NONBLOCK 0x800u
#define O_CLOEXEC 0x80000u

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__, #expression); \
        exit(1); \
    } \
} while (0)

int main(void)
{
    struct tcw_hostfs_win32 fs;
    struct tcw_syscall_host host;
    char temp_path[MAX_PATH], root[MAX_PATH], file_path[MAX_PATH];
    char data[8] = {0}, cwd[64];
    int fd, duplicate, append_fd, pipefd[2];

    CHECK(GetTempPathA(MAX_PATH, temp_path) != 0);
    CHECK(GetTempFileNameA(temp_path, "tcw", 0, root) != 0);
    CHECK(DeleteFileA(root));
    CHECK(CreateDirectoryA(root, NULL));

    CHECK(tcw_hostfs_win32_init(&fs, root) == 0);
    memset(&host, 0, sizeof(host));
    tcw_hostfs_win32_bind(&fs, &host);

    CHECK(host.read(INT_MAX, data, sizeof(data), host.context) == -9);
    CHECK(host.write(INT_MAX, data, sizeof(data), host.context) == -9);

    fd = host.open("/exclusive", O_CREAT | O_EXCL | O_WRONLY, 0600,
                   host.context);
    CHECK(fd >= 3);
    CHECK(host.close(fd, host.context) == 0);
    CHECK(host.access("/exclusive", 0, host.context) == 0);
    CHECK(host.access("/exclusive", 4, host.context) == 0);
    CHECK(host.access("/exclusive", 2, host.context) == 0);
    CHECK(host.access("/exclusive", 1, host.context) == -13);
    CHECK(host.access("/exclusive", 8, host.context) == -22);
    CHECK(host.open("/exclusive", O_CREAT | O_EXCL | O_WRONLY, 0600,
                     host.context) == -17);
    CHECK(snprintf(file_path, sizeof(file_path), "%s\\existing-dir", root) <
           (int)sizeof(file_path));
    CHECK(CreateDirectoryA(file_path, NULL));
    CHECK(host.open("/existing-dir", O_CREAT | O_EXCL | O_WRONLY, 0600,
                     host.context) == -17);
    CHECK(host.mkdir("/existing-dir", 0700, host.context) == -17);
    CHECK(host.unlink("/existing-dir", host.context) == -21);
    CHECK(host.rmdir("/exclusive", host.context) == -20);
    fd = host.open("/existing-dir", O_DIRECTORY, 0, host.context);
    CHECK(fd >= 3);
    CHECK(host.dup(fd, fd, host.context) == fd);
    CHECK(host.close(fd, host.context) == 0);
    CHECK(host.open("/exclusive", O_DIRECTORY, 0, host.context) == -20);
    CHECK(host.open("/existing-dir", O_WRONLY, 0, host.context) == -13);
    CHECK(host.chdir("/existing-dir", host.context) == 0);
    CHECK(host.getcwd(cwd, sizeof(cwd), host.context) == 14);
    CHECK(strcmp(cwd, "/existing-dir") == 0);
    CHECK(host.getcwd(cwd, 2, host.context) == -34);
    CHECK(host.chdir("/exclusive", host.context) == -20);
    fd = host.open("../exclusive", 0, 0, host.context);
    CHECK(fd >= 3);
    CHECK(host.close(fd, host.context) == 0);
    fd = host.open("relative-file", O_CREAT | O_EXCL | O_WRONLY, 0600,
                   host.context);
    CHECK(fd >= 3);
    CHECK(host.close(fd, host.context) == 0);
    CHECK(host.unlink("relative-file", host.context) == 0);
    CHECK(host.chdir("/", host.context) == 0);
    CHECK(host.getcwd(cwd, sizeof(cwd), host.context) == 2);
    CHECK(strcmp(cwd, "/") == 0);
    CHECK(host.chdir("existing-dir", host.context) == 0);
    CHECK(host.chdir("..", host.context) == 0);
    CHECK(host.chdir("../../..", host.context) == 0);
    CHECK(host.getcwd(cwd, sizeof(cwd), host.context) == 2);
    CHECK(strcmp(cwd, "/") == 0);
    CHECK(host.unlink("/missing", host.context) == -2);
    CHECK(host.rmdir("/missing", host.context) == -2);
    CHECK(host.mkdir("/nonempty-dir", 0700, host.context) == 0);
    fd = host.open("/nonempty-dir/child", O_CREAT | O_EXCL | O_WRONLY,
                   0600, host.context);
    CHECK(fd >= 3);
    CHECK(host.close(fd, host.context) == 0);
    CHECK(host.rmdir("/nonempty-dir", host.context) == -39);
    CHECK(host.unlink("/nonempty-dir/child", host.context) == 0);
    CHECK(host.rmdir("/nonempty-dir", host.context) == 0);

    append_fd = host.open("/append", O_CREAT | O_EXCL | O_WRONLY,
                           0600, host.context);
    CHECK(append_fd >= 3);
    CHECK(host.write(append_fd, "abc", 3, host.context) == 3);
    CHECK(host.seek(append_fd, 0, 0, host.context) == 0);
    CHECK(host.fcntl(append_fd, 4, 0x400u, host.context) == 0);
    CHECK(host.seek(append_fd, 0, 0, host.context) == 0);
    CHECK(host.write(append_fd, "Z", 1, host.context) == 1);
    CHECK(host.close(append_fd, host.context) == 0);
    append_fd = host.open("/append", O_WRONLY | O_APPEND, 0, host.context);
    CHECK(append_fd >= 3);
    CHECK(host.seek(append_fd, 0, 0, host.context) == 0);
    CHECK(host.write(append_fd, "Y", 1, host.context) == 1);
    CHECK(host.close(append_fd, host.context) == 0);
    append_fd = host.open("/append", 0, 0, host.context);
    CHECK(append_fd >= 3);
    memset(data, 0, sizeof(data));
    CHECK(host.read(append_fd, data, sizeof(data), host.context) == 5);
    CHECK(memcmp(data, "abcZY", 5) == 0);
    CHECK(host.close(append_fd, host.context) == 0);

    CHECK(host.pipe(pipefd, host.context) == 0);
    CHECK(pipefd[0] >= 3 && pipefd[1] >= 3);
    CHECK(host.fcntl(pipefd[0], 4, O_NONBLOCK, host.context) == 0);
    duplicate = host.dup(pipefd[0], -1, host.context);
    CHECK(duplicate >= 3);
    CHECK(host.fcntl(duplicate, 3, 0, host.context) == O_NONBLOCK);
    CHECK(host.read(duplicate, data, sizeof(data), host.context) == -11);
    CHECK(host.read(pipefd[0], data, sizeof(data), host.context) == -11);
    CHECK(host.write(pipefd[1], "pipe", 4, host.context) == 4);
    CHECK(host.read(pipefd[0], data, sizeof(data), host.context) == 4);
    CHECK(memcmp(data, "pipe", 4) == 0);
    CHECK(host.read(pipefd[1], data, 1, host.context) == -9);
    CHECK(host.write(pipefd[0], "x", 1, host.context) == -9);
    CHECK(host.close(duplicate, host.context) == 0);
    CHECK(host.close(pipefd[0], host.context) == 0);
    CHECK(host.close(pipefd[1], host.context) == 0);

    CHECK(host.pipe2(pipefd, O_NONBLOCK | O_CLOEXEC, host.context) == 0);
    CHECK(host.fcntl(pipefd[0], 1, 0, host.context) == 1);
    CHECK(host.fcntl(pipefd[1], 1, 0, host.context) == 1);
    CHECK(host.fcntl(pipefd[0], 3, 0, host.context) == O_NONBLOCK);
    CHECK(host.fcntl(pipefd[1], 3, 0, host.context) == O_NONBLOCK);
    CHECK(host.read(pipefd[0], data, sizeof(data), host.context) == -11);
    CHECK(host.write(pipefd[1], "nb", 2, host.context) == 2);
    CHECK(host.read(pipefd[0], data, sizeof(data), host.context) == 2);
    CHECK(memcmp(data, "nb", 2) == 0);
    CHECK(host.close(pipefd[0], host.context) == 0);
    CHECK(host.close(pipefd[1], host.context) == 0);

    tcw_hostfs_win32_destroy(&fs);
    CHECK(snprintf(file_path, sizeof(file_path), "%s\\exclusive", root) <
           (int)sizeof(file_path));
    CHECK(DeleteFileA(file_path));
    CHECK(snprintf(file_path, sizeof(file_path), "%s\\append", root) <
           (int)sizeof(file_path));
    CHECK(DeleteFileA(file_path));
    CHECK(snprintf(file_path, sizeof(file_path), "%s\\existing-dir", root) <
           (int)sizeof(file_path));
    CHECK(RemoveDirectoryA(file_path));
    CHECK(RemoveDirectoryA(root));
    puts("hostfs-win32: PASS");
    return 0;
}
