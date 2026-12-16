#include "hostfs_win32.h"

#ifdef _WIN32

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LINUX_O_ACCMODE 3u
#define LINUX_O_RDONLY  0u
#define LINUX_O_WRONLY  1u
#define LINUX_O_RDWR    2u
#define LINUX_O_CREAT   0x40u
#define LINUX_O_EXCL    0x80u
#define LINUX_O_TRUNC   0x200u
#define LINUX_O_APPEND  0x400u
#define LINUX_O_NONBLOCK 0x800u
#define LINUX_O_NOCTTY  0x100u
#define LINUX_O_LARGEFILE 0x8000u
#define LINUX_O_DIRECTORY 0x10000u
#define LINUX_O_NOFOLLOW 0x20000u
#define LINUX_O_CLOEXEC  0x80000u
#define LINUX_EBADF 9
#define LINUX_EMFILE 24
#define LINUX_EACCES 13
#define LINUX_ENOENT 2
#define LINUX_EINVAL 22
#define LINUX_EIO 5
#define LINUX_EAGAIN 11
#define LINUX_ESPIPE 29
#define LINUX_ENOTDIR 20
#define LINUX_EISDIR 21
#define LINUX_ENAMETOOLONG 36

static int win_error(DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return -LINUX_ENOENT;
    case ERROR_INVALID_HANDLE: return -LINUX_EBADF;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION: return -LINUX_EACCES;
    case ERROR_TOO_MANY_OPEN_FILES: return -LINUX_EMFILE;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY: return -12; /* ENOMEM */
    case ERROR_DISK_FULL: return -28; /* ENOSPC */
    case ERROR_WRITE_PROTECT: return -30; /* EROFS */
    case ERROR_FILENAME_EXCED_RANGE: return -36; /* ENAMETOOLONG */
    case ERROR_NOT_SAME_DEVICE: return -18; /* EXDEV */
    case ERROR_INVALID_PARAMETER: return -LINUX_EINVAL;
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS: return -17; /* EEXIST */
    case ERROR_DIR_NOT_EMPTY: return -39; /* ENOTEMPTY */
    case ERROR_DIRECTORY: return -LINUX_ENOTDIR;
    default: return -LINUX_EIO;
    }
}


static int normalize_guest_path(struct tcw_hostfs_win32 *fs,
                                const char *guest, char *normalized,
                                size_t capacity)
{
    char combined[MAX_PATH], work[MAX_PATH];
    size_t used = 1, i = 0;
    if (!guest || !*guest) return 0;
    if (guest[0] == '/') {
        if (strlen(guest) >= sizeof(work)) return 0;
        strcpy(work, guest);
    } else {
        if (snprintf(work, sizeof(work), "%s/%s", fs->cwd_guest,
                     guest) >= (int)sizeof(work))
            return 0;
    }
    combined[0] = '/';
    combined[1] = '\0';
    while (work[i]) {
        size_t start, length;
        while (work[i] == '/') ++i;
        if (!work[i]) break;
        start = i;
        while (work[i] && work[i] != '/') {
            if (work[i] == '\\' || work[i] == ':' ||
                (unsigned char)work[i] < 32)
                return 0;
            ++i;
        }
        length = i - start;
        if (length == 1 && work[start] == '.') continue;
        if (length == 2 && work[start] == '.' && work[start + 1] == '.') {
            if (used > 1) {
                while (used > 1 && combined[used - 1] != '/') --used;
                if (used > 1) --used;
                combined[used] = '\0';
            }
            continue;
        }
        if (used > 1) {
            if (used + 1 >= sizeof(combined)) return 0;
            combined[used++] = '/';
        }
        if (used + length >= sizeof(combined)) return 0;
        memcpy(combined + used, work + start, length);
        used += length;
        combined[used] = '\0';
    }
    if (used + 1 > capacity) return 0;
    strcpy(normalized, combined);
    return 1;
}

static int path_is_safe(struct tcw_hostfs_win32 *fs, const char *guest,
                        char *full, size_t capacity)
{
    char relative[MAX_PATH];
    char normalized[MAX_PATH];
    char candidate[MAX_PATH];
    DWORD n, attrs;
    size_t i, root_len, full_len;

    if (!normalize_guest_path(fs, guest, normalized,
                              sizeof(normalized)))
        return 0;
    guest = normalized + 1;
    for (i = 0; guest[i]; ++i)
        relative[i] = guest[i] == '/' ? '\\' : guest[i];
    relative[i] = '\0';

    if (snprintf(candidate, sizeof(candidate), "%s\\%s",
                 fs->root, relative) >= (int)sizeof(candidate))
        return 0;
    n = GetFullPathNameA(candidate, (DWORD)capacity, full, NULL);
    if (!n || n >= capacity)
        return 0;
    root_len = strlen(fs->root);
    full_len = strlen(full);
    if (full_len < root_len ||
        _strnicmp(full, fs->root, root_len) != 0 ||
        (fs->root[root_len - 1u] != '\\' &&
         full[root_len] != '\\' && full[root_len] != '\0'))
        return 0;

    /* Reject reparse points in existing path components. This blocks
       ordinary symlink/junction traversal; callers must keep the root
       directory private to avoid concurrent path-replacement races. */
    for (i = root_len; i <= full_len; ++i) {
        if (full[i] == '\\' || full[i] == '\0') {
            char saved = full[i];
            full[i] = '\0';
            attrs = GetFileAttributesA(full);
            full[i] = saved;
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
                return 0;
            if (saved == '\0')
                break;
        }
    }
    return 1;
}

static int host_open(const char *path, uint32_t flags, uint32_t mode,
                     void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char full[MAX_PATH];
    DWORD access, creation, attrs;
    HANDLE handle;
    size_t i;
    (void)mode;

    if (!path_is_safe(fs, path, full, sizeof(full)))
        return -LINUX_EACCES;
    if (flags & ~(LINUX_O_ACCMODE | LINUX_O_CREAT | LINUX_O_EXCL |
                  LINUX_O_TRUNC | LINUX_O_APPEND | LINUX_O_NONBLOCK |
                  LINUX_O_NOCTTY | LINUX_O_LARGEFILE | LINUX_O_DIRECTORY |
                  LINUX_O_NOFOLLOW | LINUX_O_CLOEXEC))
        return -LINUX_EINVAL;
    switch (flags & LINUX_O_ACCMODE) {
    case LINUX_O_RDONLY: access = GENERIC_READ; break;
    case LINUX_O_WRONLY: access = GENERIC_WRITE; break;
    case LINUX_O_RDWR: access = GENERIC_READ | GENERIC_WRITE; break;
    default: return -LINUX_EINVAL;
    }
    if ((flags & LINUX_O_ACCMODE) != LINUX_O_RDONLY)
        access |= FILE_APPEND_DATA;
    if (flags & LINUX_O_CREAT)
        creation = (flags & LINUX_O_EXCL) ? CREATE_NEW :
                   ((flags & LINUX_O_TRUNC) ? CREATE_ALWAYS : OPEN_ALWAYS);
    else
        creation = (flags & LINUX_O_TRUNC) ? TRUNCATE_EXISTING : OPEN_EXISTING;

    attrs = GetFileAttributesA(full);
    if ((flags & LINUX_O_DIRECTORY) &&
        (attrs == INVALID_FILE_ATTRIBUTES ||
         !(attrs & FILE_ATTRIBUTE_DIRECTORY)))
        return attrs == INVALID_FILE_ATTRIBUTES ?
               win_error(GetLastError()) : -LINUX_ENOTDIR;
    if (attrs != INVALID_FILE_ATTRIBUTES &&
        (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        if ((flags & (LINUX_O_CREAT | LINUX_O_EXCL)) ==
            (LINUX_O_CREAT | LINUX_O_EXCL))
            return -17; /* EEXIST */
        if ((flags & LINUX_O_ACCMODE) != LINUX_O_RDONLY ||
            (flags & (LINUX_O_CREAT | LINUX_O_EXCL | LINUX_O_TRUNC |
                      LINUX_O_APPEND)))
            return -LINUX_EACCES;
        handle = CreateFileA(full, GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, NULL);
    } else {
        handle = CreateFileA(full, access, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL, creation, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (handle == INVALID_HANDLE_VALUE)
        return win_error(GetLastError());

    for (i = 0; i < TCW_HOSTFS_MAX_FILES; ++i)
        if (!fs->handles[i]) {
            fs->handles[i] = handle;
            if (attrs != INVALID_FILE_ATTRIBUTES &&
                (attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                fs->directory_flags[i] = 1;
                strcpy(fs->directory_paths[i], full);
            } else {
                fs->directory_flags[i] = 0;
                fs->directory_paths[i][0] = '\0';
            }
            fs->search_states[i] = 0;
            fs->directory_offsets[i] = 0;
            fs->searches[i] = NULL;
            fs->pipe_read_end[i] = 0;
            {
                uint32_t description_id = ++fs->next_file_description_id;
                if (description_id == 0)
                    description_id = ++fs->next_file_description_id;
                fs->file_description_ids[i] = description_id;
            }
            fs->status_flags[i] = flags & (LINUX_O_ACCMODE | LINUX_O_APPEND | LINUX_O_NONBLOCK | LINUX_O_LARGEFILE | LINUX_O_DIRECTORY);
            fs->descriptor_flags[i] = (flags & LINUX_O_CLOEXEC) ? 1u : 0u;
            return (int)i + 3;
        }
    CloseHandle(handle);
    return -LINUX_EMFILE;
}

static HANDLE get_handle(struct tcw_hostfs_win32 *fs, int fd)
{
    if (fd < 3 || fd >= (int)(TCW_HOSTFS_MAX_FILES + 3u))
        return INVALID_HANDLE_VALUE;
    if (!fs->handles[fd - 3])
        return INVALID_HANDLE_VALUE;
    return (HANDLE)fs->handles[fd - 3];
}

static int host_dup(int old_fd, int new_fd, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE source, duplicate;
    size_t source_slot, target_slot;
    if (old_fd < 3 || old_fd >= (int)(TCW_HOSTFS_MAX_FILES + 3u))
        return -LINUX_EBADF;
    source_slot = (size_t)(old_fd - 3);
    source = get_handle(fs, old_fd);
    if (source == INVALID_HANDLE_VALUE)
        return -LINUX_EBADF;
    if (new_fd == old_fd)
        return new_fd;
    if (fs->directory_flags[source_slot])
        return -LINUX_EINVAL;
    if (new_fd < 0) {
        for (target_slot = 0; target_slot < TCW_HOSTFS_MAX_FILES; ++target_slot)
            if (!fs->handles[target_slot]) break;
        if (target_slot == TCW_HOSTFS_MAX_FILES)
            return -LINUX_EMFILE;
        new_fd = (int)target_slot + 3;
    } else {
        if (new_fd < 3 || new_fd >= (int)(TCW_HOSTFS_MAX_FILES + 3u))
            return -LINUX_EBADF;
        target_slot = (size_t)(new_fd - 3);
    }
    if (!DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(),
                         &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS))
        return win_error(GetLastError());
    if (fs->handles[target_slot]) {
        if (fs->searches[target_slot])
            FindClose((HANDLE)fs->searches[target_slot]);
        CloseHandle((HANDLE)fs->handles[target_slot]);
    }
    fs->handles[target_slot] = duplicate;
    fs->directory_flags[target_slot] = 0;
    fs->directory_paths[target_slot][0] = '\0';
    fs->search_states[target_slot] = 0;
    fs->searches[target_slot] = NULL;
    fs->directory_offsets[target_slot] = 0;
    fs->status_flags[target_slot] = fs->status_flags[source_slot];
    fs->pipe_read_end[target_slot] = fs->pipe_read_end[source_slot];
    fs->file_description_ids[target_slot] = fs->file_description_ids[source_slot];
    fs->descriptor_flags[target_slot] = 0;
    return new_fd;
}

static int64_t host_read(int fd, void *buffer, size_t count, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE h;
    DWORD amount, request = count > MAXDWORD ? MAXDWORD : (DWORD)count;
    if (fd == 0)
        h = GetStdHandle(STD_INPUT_HANDLE);
    else
        h = get_handle(fs, fd);
    if (fd >= (int)(TCW_HOSTFS_MAX_FILES + 3u))
        return -LINUX_EBADF;
    if (!h || h == INVALID_HANDLE_VALUE) return -LINUX_EBADF;
    if (fd >= 3 &&
        (fs->status_flags[fd - 3] & LINUX_O_ACCMODE) == LINUX_O_WRONLY)
        return -LINUX_EBADF;
    if (fd >= 3 && fd < (int)(TCW_HOSTFS_MAX_FILES + 3u) &&
        GetFileType(h) == FILE_TYPE_PIPE &&
        !fs->pipe_read_end[fd - 3])
        return -LINUX_EBADF;
    if (count == 0) return 0;
    if (fd >= 3 && fd < (int)(TCW_HOSTFS_MAX_FILES + 3u) &&
        GetFileType(h) == FILE_TYPE_PIPE) {
        DWORD available = 0;
        int nonblocking =
            (fs->status_flags[fd - 3] & LINUX_O_NONBLOCK) != 0;
        for (;;) {
            if (!PeekNamedPipe(h, NULL, 0, NULL, &available, NULL)) {
                DWORD error = GetLastError();
                if (error == ERROR_BROKEN_PIPE) return 0;
                return win_error(error);
            }
            if (available != 0) break;
            if (nonblocking) return -LINUX_EAGAIN;
            Sleep(1);
        }
        if (request > available) request = available;
    }
    if (!ReadFile(h, buffer, request, &amount, NULL)) {
        DWORD error = GetLastError();
        if (error == ERROR_BROKEN_PIPE) return 0;
        if (error == ERROR_NO_DATA || error == ERROR_PIPE_LISTENING)
            return -LINUX_EAGAIN;
        return win_error(error);
    }
    return amount;
}

static int64_t host_write(int fd, const void *buffer, size_t count,
                          void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE h;
    DWORD amount, request = count > MAXDWORD ? MAXDWORD : (DWORD)count;
    if (fd == 1)
        h = GetStdHandle(STD_OUTPUT_HANDLE);
    else if (fd == 2)
        h = GetStdHandle(STD_ERROR_HANDLE);
    else
        h = get_handle(fs, fd);
    if (fd >= (int)(TCW_HOSTFS_MAX_FILES + 3u))
        return -LINUX_EBADF;
    if (!h || h == INVALID_HANDLE_VALUE) return -LINUX_EBADF;
    if (fd >= 3 &&
        (fs->status_flags[fd - 3] & LINUX_O_ACCMODE) == LINUX_O_RDONLY)
        return -LINUX_EBADF;
    if (fd >= 3 && fd < (int)(TCW_HOSTFS_MAX_FILES + 3u) &&
        GetFileType(h) == FILE_TYPE_PIPE &&
        fs->pipe_read_end[fd - 3])
        return -LINUX_EBADF;
    if (count == 0) return 0;
    if (fd >= 3 && fd < (int)(TCW_HOSTFS_MAX_FILES + 3u) &&
        GetFileType(h) == FILE_TYPE_DISK &&
        (fs->status_flags[fd - 3] & LINUX_O_APPEND)) {
        OVERLAPPED append;
        memset(&append, 0, sizeof(append));
        append.Offset = MAXDWORD;
        append.OffsetHigh = MAXDWORD;
        if (!WriteFile(h, buffer, request, &amount, &append)) {
            DWORD error = GetLastError();
            if (error == ERROR_NO_DATA || error == ERROR_PIPE_LISTENING)
                return -LINUX_EAGAIN;
            return win_error(error);
        }
        return amount;
    }
    if (!WriteFile(h, buffer, request, &amount, NULL)) {
        DWORD error = GetLastError();
        if (error == ERROR_NO_DATA || error == ERROR_PIPE_LISTENING)
            return -LINUX_EAGAIN;
        if (error == ERROR_BROKEN_PIPE) return -32; /* EPIPE */
        return win_error(error);
    }
    return amount;
}

static int host_close(int fd, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE h = get_handle(fs, fd);
    if (h == INVALID_HANDLE_VALUE) return -LINUX_EBADF;
    {
        size_t slot = (size_t)(fd - 3);
        if (fs->searches[slot]) {
            FindClose((HANDLE)fs->searches[slot]);
            fs->searches[slot] = NULL;
        }
        fs->search_states[slot] = 0;
        fs->directory_flags[slot] = 0;
        fs->directory_paths[slot][0] = '\0';
        fs->status_flags[slot] = 0;
        fs->pipe_read_end[slot] = 0;
        fs->file_description_ids[slot] = 0;
        fs->descriptor_flags[slot] = 0;
    }
    fs->handles[fd - 3] = NULL;
    return CloseHandle(h) ? 0 : -LINUX_EIO;
}

static int host_pipe(int descriptors[2], void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    SECURITY_ATTRIBUTES security;
    HANDLE read_handle, write_handle;
    char pipe_name[96];
    static LONG pipe_serial;
    LONG serial;
    size_t slots[2], found = 0, i;
    security.nLength = sizeof(security);
    security.lpSecurityDescriptor = NULL;
    security.bInheritHandle = FALSE;
    for (i = 0; i < TCW_HOSTFS_MAX_FILES && found < 2; ++i) {
        if (!fs->handles[i])
            slots[found++] = i;
    }
    if (found != 2)
        return -LINUX_EMFILE;
    serial = InterlockedIncrement(&pipe_serial);
    if (snprintf(pipe_name, sizeof(pipe_name),
                 "\\\\.\\pipe\\tinycore7-%lu-%ld",
                 (unsigned long)GetCurrentProcessId(), (long)serial) >=
        (int)sizeof(pipe_name))
        return -LINUX_EIO;
    read_handle = CreateNamedPipeA(
        pipe_name, PIPE_ACCESS_INBOUND,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT,
        1, 65536, 65536, 0, &security);
    if (read_handle == INVALID_HANDLE_VALUE)
        return win_error(GetLastError());
    write_handle = CreateFileA(pipe_name, GENERIC_WRITE, 0, &security,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (write_handle == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        CloseHandle(read_handle);
        return win_error(error);
    }
    if (!ConnectNamedPipe(read_handle, NULL) &&
        GetLastError() != ERROR_PIPE_CONNECTED) {
        DWORD error = GetLastError();
        CloseHandle(write_handle);
        CloseHandle(read_handle);
        return win_error(error);
    }
    fs->handles[slots[0]] = read_handle;
    fs->handles[slots[1]] = write_handle;
    for (i = 0; i < 2; ++i) {
        fs->directory_flags[slots[i]] = 0;
        fs->directory_paths[slots[i]][0] = '\0';
        fs->search_states[slots[i]] = 0;
        fs->searches[slots[i]] = NULL;
        fs->directory_offsets[slots[i]] = 0;
        fs->status_flags[slots[i]] = 0;
        fs->pipe_read_end[slots[i]] = (unsigned char)(i == 0);
        fs->descriptor_flags[slots[i]] = 0;
    }
    {
        uint32_t read_id = ++fs->next_file_description_id;
        uint32_t write_id;
        if (read_id == 0)
            read_id = ++fs->next_file_description_id;
        write_id = ++fs->next_file_description_id;
        if (write_id == 0)
            write_id = ++fs->next_file_description_id;
        fs->file_description_ids[slots[0]] = read_id;
        fs->file_description_ids[slots[1]] = write_id;
    }
    descriptors[0] = (int)slots[0] + 3;
    descriptors[1] = (int)slots[1] + 3;
    return 0;
}

static int host_pipe2(int descriptors[2], uint32_t flags,
                        void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    const uint32_t supported = LINUX_O_NONBLOCK | LINUX_O_CLOEXEC;
    DWORD mode;
    size_t i;
    int result;
    if (flags & ~supported)
        return -LINUX_EINVAL;
    result = host_pipe(descriptors, context);
    if (result < 0)
        return result;
    mode = (flags & LINUX_O_NONBLOCK) ? PIPE_NOWAIT : PIPE_WAIT;
    if (!SetNamedPipeHandleState(get_handle(fs, descriptors[1]),
                                 &mode, NULL, NULL)) {
        DWORD error = GetLastError();
        host_close(descriptors[0], context);
        host_close(descriptors[1], context);
        return win_error(error);
    }
    for (i = 0; i < 2; ++i) {
        size_t slot = (size_t)(descriptors[i] - 3);
        fs->status_flags[slot] = flags & LINUX_O_NONBLOCK;
        fs->descriptor_flags[slot] =
            (flags & LINUX_O_CLOEXEC) ? 1u : 0u;
    }
    return 0;
}


static int host_truncate(int fd, uint32_t length, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE handle = get_handle(fs, fd);
    LARGE_INTEGER current, target;
    BY_HANDLE_FILE_INFORMATION information;
    if (handle == INVALID_HANDLE_VALUE)
        return -LINUX_EBADF;
    if (GetFileType(handle) != FILE_TYPE_DISK)
        return -LINUX_EINVAL;
    if ((fs->status_flags[fd - 3] & LINUX_O_ACCMODE) == LINUX_O_RDONLY)
        return -LINUX_EBADF;
    if (!GetFileInformationByHandle(handle, &information))
        return win_error(GetLastError());
    if (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        return -LINUX_EISDIR;
    target.QuadPart = 0;
    if (!SetFilePointerEx(handle, target, &current, FILE_CURRENT))
        return win_error(GetLastError());
    target.QuadPart = (LONGLONG)length;
    if (!SetFilePointerEx(handle, target, NULL, FILE_BEGIN))
        return win_error(GetLastError());
    if (!SetEndOfFile(handle)) {
        DWORD error = GetLastError();
        SetFilePointerEx(handle, current, NULL, FILE_BEGIN);
        return win_error(error);
    }
    if (!SetFilePointerEx(handle, current, NULL, FILE_BEGIN))
        return win_error(GetLastError());
    return 0;
}

static int host_fcntl(int fd, uint32_t command, uint32_t argument,
                      void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE source;
    size_t slot, target;
    uint32_t mutable_flags = LINUX_O_APPEND | LINUX_O_NONBLOCK;
    if (fd < 3 || fd >= (int)(TCW_HOSTFS_MAX_FILES + 3u))
        return -LINUX_EBADF;
    slot = (size_t)(fd - 3);
    source = get_handle(fs, fd);
    if (source == INVALID_HANDLE_VALUE)
        return -LINUX_EBADF;
    switch (command) {
    case 0:  /* F_DUPFD */
    case 1030: /* F_DUPFD_CLOEXEC */
        if (argument < 3u)
            argument = 3u;
        if (argument >= TCW_HOSTFS_MAX_FILES + 3u)
            return -LINUX_EINVAL;
        for (target = (size_t)(argument - 3u);
             target < TCW_HOSTFS_MAX_FILES; ++target)
            if (!fs->handles[target])
                break;
        if (target == TCW_HOSTFS_MAX_FILES)
            return -LINUX_EMFILE;
        {
            int result = host_dup(fd, (int)target + 3, context);
            if (result < 0)
                return result;
            fs->descriptor_flags[target] =
                command == 1030 ? 1u : 0u;
            return result;
        }
    case 1: /* F_GETFD */
        return (int)fs->descriptor_flags[slot];
    case 2: /* F_SETFD */
        if (argument & ~1u)
            return -LINUX_EINVAL;
        fs->descriptor_flags[slot] = argument & 1u;
        return 0;
    case 3: /* F_GETFL */
        return (int)fs->status_flags[slot];
    case 4: /* F_SETFL */
        if (GetFileType(source) == FILE_TYPE_PIPE &&
            !fs->pipe_read_end[slot]) {
            DWORD mode = (argument & LINUX_O_NONBLOCK) ?
                         PIPE_NOWAIT : PIPE_WAIT;
            if (!SetNamedPipeHandleState(source, &mode, NULL, NULL))
                return win_error(GetLastError());
        }
        {
            uint32_t updated =
                (fs->status_flags[slot] & ~mutable_flags) |
                (argument & (LINUX_O_APPEND | LINUX_O_NONBLOCK));
            uint32_t pipe_id = fs->file_description_ids[slot];
            size_t i;
            if (pipe_id != 0) {
                for (i = 0; i < TCW_HOSTFS_MAX_FILES; ++i) {
                    if (fs->handles[i] && fs->file_description_ids[i] == pipe_id)
                        fs->status_flags[i] = updated;
                }
            } else {
                fs->status_flags[slot] = updated;
            }
        }
        return 0;
    default:
        return -LINUX_EINVAL;
    }
}

static int host_sync(int fd, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE handle = get_handle(fs, fd);
    if (handle == INVALID_HANDLE_VALUE)
        return -LINUX_EBADF;
    if (GetFileType(handle) == FILE_TYPE_PIPE)
        return -LINUX_EINVAL;
    if ((fs->status_flags[fd - 3] & LINUX_O_ACCMODE) == LINUX_O_RDONLY)
        return -LINUX_EBADF;
    if (!FlushFileBuffers(handle))
        return win_error(GetLastError());
    return 0;
}

static int64_t host_seek(int fd, int32_t offset, uint32_t whence,
                         void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE h = get_handle(fs, fd);
    LARGE_INTEGER distance, position;
    DWORD method;
    if (h == INVALID_HANDLE_VALUE) return -LINUX_EBADF;
    if (GetFileType(h) == FILE_TYPE_PIPE) return -LINUX_ESPIPE;
    switch (whence) {
    case 0: method = FILE_BEGIN; break;
    case 1: method = FILE_CURRENT; break;
    case 2: method = FILE_END; break;
    default: return -LINUX_EINVAL;
    }
    distance.QuadPart = offset;
    if (!SetFilePointerEx(h, distance, &position, method))
        return win_error(GetLastError());
    return position.QuadPart;
}



static void store_u32(unsigned char *buffer, size_t offset, uint32_t value)
{
    memcpy(buffer + offset, &value, sizeof(value));
}

static void store_u64(unsigned char *buffer, size_t offset, uint64_t value)
{
    memcpy(buffer + offset, &value, sizeof(value));
}



static void store_u16(unsigned char *buffer, size_t offset, uint16_t value)
{
    memcpy(buffer + offset, &value, sizeof(value));
}

static int64_t host_getdents64(int fd, void *buffer, size_t count,
                               void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    size_t slot, used = 0;
    unsigned char *out = (unsigned char *)buffer;
    char pattern[MAX_PATH];

    if (fd < 3 || fd >= (int)(TCW_HOSTFS_MAX_FILES + 3u))
        return -LINUX_EBADF;
    slot = (size_t)(fd - 3);
    if (!fs->handles[slot])
        return -LINUX_EBADF;
    if (!fs->directory_flags[slot])
        return -LINUX_ENOTDIR;

    if (fs->search_states[slot] == 0) {
        HANDLE search;
        if (snprintf(pattern, sizeof(pattern), "%s\\*", 
                     fs->directory_paths[slot]) >= (int)sizeof(pattern))
            return -LINUX_ENAMETOOLONG;
        search = FindFirstFileA(pattern, &fs->find_data[slot]);
        if (search == INVALID_HANDLE_VALUE) {
            DWORD error = GetLastError();
            if (error == ERROR_FILE_NOT_FOUND) {
                fs->search_states[slot] = 2;
                return 0;
            }
            return win_error(error);
        }
        fs->searches[slot] = search;
        fs->search_states[slot] = 1;
    }

    while (fs->search_states[slot] == 1) {
        WIN32_FIND_DATAA *entry = &fs->find_data[slot];
        size_t name_length, record_length;
        uint8_t type;
        if (strcmp(entry->cFileName, ".") == 0 ||
            strcmp(entry->cFileName, "..") == 0) {
            if (!FindNextFileA((HANDLE)fs->searches[slot], entry)) {
                DWORD error = GetLastError();
                FindClose((HANDLE)fs->searches[slot]);
                fs->searches[slot] = NULL;
                fs->search_states[slot] = 2;
                if (error != ERROR_NO_MORE_FILES)
                    return used ? (int64_t)used : win_error(error);
            }
            continue;
        }
        name_length = strlen(entry->cFileName);
        record_length = (19u + name_length + 1u + 7u) & ~(size_t)7u;
        if (record_length > count - used) {
            if (used == 0)
                return -LINUX_EINVAL;
            break;
        }
        memset(out + used, 0, record_length);
        store_u64(out + used, 0, 0);
        store_u64(out + used, 8, ++fs->directory_offsets[slot]);
        store_u16(out + used, 16, (uint16_t)record_length);
        type = (entry->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 4u : 8u;
        out[used + 18] = type;
        memcpy(out + used + 19, entry->cFileName, name_length + 1u);
        used += record_length;
        if (!FindNextFileA((HANDLE)fs->searches[slot], entry)) {
            DWORD error = GetLastError();
            FindClose((HANDLE)fs->searches[slot]);
            fs->searches[slot] = NULL;
            fs->search_states[slot] = 2;
            if (error != ERROR_NO_MORE_FILES)
                return (int64_t)used;
        }
    }
    return (int64_t)used;
}

static int host_fstat64(int fd, void *buffer, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    HANDLE h = get_handle(fs, fd);
    BY_HANDLE_FILE_INFORMATION info;
    unsigned char *out = (unsigned char *)buffer;
    uint64_t size;
    uint32_t mode;
    if (h == INVALID_HANDLE_VALUE)
        return -LINUX_EBADF;
    if (!GetFileInformationByHandle(h, &info))
        return win_error(GetLastError());
    memset(out, 0, 96);
    size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    mode = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ?
           0040000u : 0100000u;
    mode |= 0444u;
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_READONLY))
        mode |= 0222u;
    store_u32(out, 16, mode);
    store_u32(out, 20, info.nNumberOfLinks);
    store_u32(out, 24, 0u);
    store_u32(out, 28, 0u);
    store_u64(out, 44, size);
    store_u32(out, 52, 4096u);
    store_u64(out, 56, (size + 511u) / 512u);
    store_u64(out, 88, ((uint64_t)info.nFileIndexHigh << 32) |
                       info.nFileIndexLow);
    return 0;
}

static int host_stat64(const char *path, void *buffer, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char full[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA data;
    unsigned char *out = (unsigned char *)buffer;
    uint64_t size;
    uint32_t mode;
    if (!path_is_safe(fs, path, full, sizeof(full)))
        return -LINUX_EACCES;
    if (!GetFileAttributesExA(full, GetFileExInfoStandard, &data))
        return win_error(GetLastError());
    memset(out, 0, 96);
    size = ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow;
    mode = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ?
           0040000u : 0100000u;
    mode |= 0444u;
    if (!(data.dwFileAttributes & FILE_ATTRIBUTE_READONLY))
        mode |= 0222u;
    store_u32(out, 16, mode);
    store_u32(out, 20, 1u);
    store_u32(out, 24, 0u);
    store_u32(out, 28, 0u);
    store_u64(out, 44, size);
    store_u32(out, 52, 4096u);
    store_u64(out, 56, (size + 511u) / 512u);
    /* Timestamps and inode identity are unavailable in this minimal backend. */
    store_u64(out, 88, 0u);
    return 0;
}


static int host_rename(const char *old_path, const char *new_path,
                         void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char old_full[MAX_PATH], new_full[MAX_PATH];
    if (!path_is_safe(fs, old_path, old_full, sizeof(old_full)) ||
        !path_is_safe(fs, new_path, new_full, sizeof(new_full)))
        return -LINUX_EACCES;
    if (!MoveFileExA(old_full, new_full, MOVEFILE_REPLACE_EXISTING))
        return win_error(GetLastError());
    return 0;
}

static int host_unlink(const char *path, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char full[MAX_PATH];
    DWORD attrs;
    if (!path_is_safe(fs, path, full, sizeof(full)))
        return -LINUX_EACCES;
    attrs = GetFileAttributesA(full);
    if (attrs == INVALID_FILE_ATTRIBUTES) return win_error(GetLastError());
    if (attrs & FILE_ATTRIBUTE_DIRECTORY) return -LINUX_EISDIR;
    if (!DeleteFileA(full)) return win_error(GetLastError());
    return 0;
}

static int host_mkdir(const char *path, uint32_t mode, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char full[MAX_PATH];
    (void)mode;
    if (!path_is_safe(fs, path, full, sizeof(full)))
        return -LINUX_EACCES;
    if (!CreateDirectoryA(full, NULL)) return win_error(GetLastError());
    return 0;
}

static int host_rmdir(const char *path, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char full[MAX_PATH];
    DWORD attrs;
    if (!path_is_safe(fs, path, full, sizeof(full)))
        return -LINUX_EACCES;
    attrs = GetFileAttributesA(full);
    if (attrs == INVALID_FILE_ATTRIBUTES) return win_error(GetLastError());
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) return -LINUX_ENOTDIR;
    if (!RemoveDirectoryA(full)) return win_error(GetLastError());
    return 0;
}

static int host_chdir(const char *path, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char normalized[MAX_PATH], full[MAX_PATH];
    DWORD attrs;
    if (!normalize_guest_path(fs, path, normalized, sizeof(normalized)) ||
        !path_is_safe(fs, normalized, full, sizeof(full)))
        return -LINUX_EACCES;
    attrs = GetFileAttributesA(full);
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return win_error(GetLastError());
    if (!(attrs & FILE_ATTRIBUTE_DIRECTORY))
        return -LINUX_ENOTDIR;
    strcpy(fs->cwd_guest, normalized);
    return 0;
}

static int64_t host_getcwd(char *buffer, size_t size, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    size_t length = strlen(fs->cwd_guest) + 1u;
    if (length > size) return -LINUX_ERANGE;
    memcpy(buffer, fs->cwd_guest, length);
    return (int64_t)length;
}

static int host_access(const char *path, uint32_t mode, void *context)
{
    struct tcw_hostfs_win32 *fs = (struct tcw_hostfs_win32 *)context;
    char full[MAX_PATH];
    DWORD attrs;
    if (mode & ~7u)
        return -LINUX_EINVAL;
    if (!path_is_safe(fs, path, full, sizeof(full)))
        return -LINUX_EACCES;
    attrs = GetFileAttributesA(full);
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return win_error(GetLastError());
    if ((mode & 1u) != 0)
        return -LINUX_EACCES; /* Windows backend has no executable-bit model. */
    if (mode & (2u | 4u)) {
        DWORD desired_access = 0;
        HANDLE handle;
        if (mode & 2u) {
            if (attrs & FILE_ATTRIBUTE_READONLY)
                return -LINUX_EACCES;
            desired_access |= GENERIC_WRITE;
        }
        if (mode & 4u)
            desired_access |= GENERIC_READ;
        handle = CreateFileA(full, desired_access,
                             FILE_SHARE_READ | FILE_SHARE_WRITE |
                             FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (handle == INVALID_HANDLE_VALUE)
            return win_error(GetLastError());
        if (!CloseHandle(handle))
            return win_error(GetLastError());
    }
    return 0;
}

int tcw_hostfs_win32_init(struct tcw_hostfs_win32 *fs, const char *root)
{
    DWORD n;
    size_t length;
    if (!fs || !root) return -1;
    memset(fs, 0, sizeof(*fs));
    n = GetFullPathNameA(root, MAX_PATH, fs->root, NULL);
    if (!n || n >= MAX_PATH) return -1;
    {
        DWORD attrs = GetFileAttributesA(fs->root);
        if (attrs == INVALID_FILE_ATTRIBUTES ||
            !(attrs & FILE_ATTRIBUTE_DIRECTORY) ||
            (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
            return -1;
    }
    strcpy(fs->cwd_guest, "/");
    length = strlen(fs->root);
    while (length > 3 && fs->root[length - 1] == '\\')
        fs->root[--length] = '\0';
    return 0;
}

void tcw_hostfs_win32_destroy(struct tcw_hostfs_win32 *fs)
{
    size_t i;
    if (!fs) return;
    for (i = 0; i < TCW_HOSTFS_MAX_FILES; ++i) {
        if (fs->handles[i]) {
            if (fs->searches[i])
                FindClose((HANDLE)fs->searches[i]);
            fs->searches[i] = NULL;
            CloseHandle((HANDLE)fs->handles[i]);
            fs->handles[i] = NULL;
        }
    }
}

void tcw_hostfs_win32_bind(struct tcw_hostfs_win32 *fs,
                           struct tcw_syscall_host *host)
{
    if (!fs || !host) return;
    memset(host, 0, sizeof(*host));
    host->read = host_read;
    host->write = host_write;
    host->open = host_open;
    host->close = host_close;
    host->dup = host_dup;
    host->sync = host_sync;
    host->pipe = host_pipe;
    host->pipe2 = host_pipe2;
    host->truncate = host_truncate;
    host->fcntl = host_fcntl;
    host->seek = host_seek;
    host->access = host_access;
    host->stat64 = host_stat64;
    host->fstat64 = host_fstat64;
    host->getdents64 = host_getdents64;
    host->chdir = host_chdir;
    host->getcwd = host_getcwd;
    host->unlink = host_unlink;
    host->mkdir = host_mkdir;
    host->rmdir = host_rmdir;
    host->rename = host_rename;
    host->context = fs;
}

#endif
