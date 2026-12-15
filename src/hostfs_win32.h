#ifndef TCW_HOSTFS_WIN32_H
#define TCW_HOSTFS_WIN32_H

#include "syscall.h"

#ifdef _WIN32
#include <windows.h>
#define TCW_HOSTFS_MAX_FILES 64u

struct tcw_hostfs_win32 {
    char root[MAX_PATH];
    char cwd_guest[MAX_PATH];
    void *handles[TCW_HOSTFS_MAX_FILES];
    void *searches[TCW_HOSTFS_MAX_FILES];
    WIN32_FIND_DATAA find_data[TCW_HOSTFS_MAX_FILES];
    char directory_paths[TCW_HOSTFS_MAX_FILES][MAX_PATH];
    unsigned char directory_flags[TCW_HOSTFS_MAX_FILES];
    unsigned char search_states[TCW_HOSTFS_MAX_FILES];
    uint64_t directory_offsets[TCW_HOSTFS_MAX_FILES];
    uint32_t status_flags[TCW_HOSTFS_MAX_FILES];
    uint32_t descriptor_flags[TCW_HOSTFS_MAX_FILES];
    unsigned char pipe_read_end[TCW_HOSTFS_MAX_FILES];
    uint32_t file_description_ids[TCW_HOSTFS_MAX_FILES];
    uint32_t next_file_description_id;
};

/* root is the host directory exposed as guest /. */
int tcw_hostfs_win32_init(struct tcw_hostfs_win32 *fs, const char *root);
void tcw_hostfs_win32_destroy(struct tcw_hostfs_win32 *fs);
void tcw_hostfs_win32_bind(struct tcw_hostfs_win32 *fs,
                           struct tcw_syscall_host *host);
#endif

#endif
