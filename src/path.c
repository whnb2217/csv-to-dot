#ifndef _WIN32
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#endif

#include "reqviz.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <limits.h>
#include <windows.h>
#include <wchar.h>

typedef struct {
    size_t name_length, length;
    bool has_directory;
} WindowsRoot;

static const char *windows_error(const char *operation, const char *path, DWORD code)
{
    if (path)
        return rv_fmt("%s %s (Windows error %lu)", operation, path, (unsigned long)code);
    return rv_fmt("%s (Windows error %lu)", operation, (unsigned long)code);
}

static wchar_t *widen(const char *path, const char **error)
{
    const int capacity = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (capacity == 0) {
        if (error) *error = windows_error("无效的 UTF-8 路径", NULL, GetLastError());
        return NULL;
    }
    wchar_t *result = rv_alloc((size_t)capacity * sizeof(*result));
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, result, capacity)) {
        if (error) *error = windows_error("UTF-8 转 UTF-16 失败", NULL, GetLastError());
        rv_free(result);
        return NULL;
    }
    for (wchar_t *current = result; *current; ++current)
        if (*current == L'/') *current = L'\\';
    return result;
}

char *rv_utf8_from_wide(const wchar_t *path, const char **error)
{
    const int capacity = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path,
                                             -1, NULL, 0, NULL, NULL);
    if (capacity == 0) {
        if (error) *error = windows_error("无效的 UTF-16 路径", NULL, GetLastError());
        return NULL;
    }
    char *result = rv_alloc((size_t)capacity);
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path,
                            -1, result, capacity, NULL, NULL)) {
        if (error) *error = windows_error("UTF-16 转 UTF-8 失败", NULL, GetLastError());
        rv_free(result);
        return NULL;
    }
    return result;
}

static wchar_t lower_ascii(wchar_t character)
{
    return character >= L'A' && character <= L'Z' ? character + (L'a' - L'A') : character;
}

static bool wide_prefix(const wchar_t *path, const wchar_t *prefix)
{
    while (*prefix)
        if (lower_ascii(*path++) != lower_ascii(*prefix++)) return false;
    return true;
}

static void normalize_extended_prefix(wchar_t *path)
{
    if (wide_prefix(path, L"\\\\?\\UNC\\")) {
        wmemmove(path + 2, path + 8, wcslen(path + 8) + 1);
    } else if (wide_prefix(path, L"\\\\?\\") && wcslen(path) >= 6 &&
               path[5] == L':' && lower_ascii(path[4]) >= L'a' && lower_ascii(path[4]) <= L'z') {
        wmemmove(path, path + 4, wcslen(path + 4) + 1);
    }
}

static WindowsRoot windows_root(const wchar_t *path)
{
    const bool extended_unc = wide_prefix(path, L"\\\\?\\UNC\\");
    const bool extended = wide_prefix(path, L"\\\\?\\");
    const bool device = wide_prefix(path, L"\\\\.\\");
    if (extended_unc || (wide_prefix(path, L"\\\\") && !extended && !device)) {
        const wchar_t *server = path + (extended_unc ? 8 : 2);
        const wchar_t *server_end = wcschr(server, L'\\');
        if (server_end && server_end != server && server_end[1] && server_end[1] != L'\\') {
            const wchar_t *share_end = wcschr(server_end + 1, L'\\');
            const size_t name_length = share_end ? (size_t)(share_end - path) : wcslen(path);
            return (WindowsRoot){name_length, name_length + (share_end != NULL), true};
        }
        return (WindowsRoot){0};
    }
    const size_t length = wcslen(path);
    size_t drive_length = length >= 2 && path[1] == L':' ? 2 : 0;
    if (extended && length >= 6 && path[5] == L':') drive_length = 6;
    if (drive_length != 0) {
        const bool has_directory = path[drive_length] == L'\\';
        return (WindowsRoot){drive_length, drive_length + has_directory, has_directory};
    }
    if (extended || device) {
        const wchar_t *end = wcschr(path + 4, L'\\');
        const size_t name_length = end ? (size_t)(end - path) : length;
        return (WindowsRoot){name_length, name_length + (end != NULL), end != NULL};
    }
    const bool has_directory = path[0] == L'\\';
    return (WindowsRoot){0, has_directory, has_directory};
}

static bool windows_equal(const wchar_t *left, size_t left_length,
                          const wchar_t *right, size_t right_length)
{
    if (left_length != right_length || left_length > INT_MAX) return false;
    return left_length == 0 ||
        CompareStringOrdinal(left, (int)left_length, right, (int)right_length, TRUE) == CSTR_EQUAL;
}

static wchar_t *wide_join(const wchar_t *base, size_t base_length, const wchar_t *suffix,
                          bool separator)
{
    const size_t suffix_length = wcslen(suffix);
    wchar_t *result = rv_alloc((base_length + separator + suffix_length + 1) * sizeof(*result));
    wmemcpy(result, base, base_length);
    if (separator) result[base_length++] = L'\\';
    wmemcpy(result + base_length, suffix, suffix_length + 1);
    return result;
}

bool rv_relative(const char *path)
{
    wchar_t *wide = widen(path, NULL);
    if (!wide) return true;
    const WindowsRoot root = windows_root(wide);
    rv_free(wide);
    return !root.name_length || !root.has_directory;
}

char *rv_join(const char *directory, const char *child)
{
    if (!*directory) return rv_dup(child);
    if (!*child) return rv_dup(directory);
    wchar_t *left = widen(directory, NULL);
    wchar_t *right = widen(child, NULL);
    char *result = NULL;
    if (left && right) {
        const WindowsRoot left_root = windows_root(left);
        const WindowsRoot right_root = windows_root(right);
        wchar_t *joined;
        if (right_root.name_length &&
            (right_root.has_directory ||
             !windows_equal(left, left_root.name_length, right, right_root.name_length))) {
            joined = wide_join(right, wcslen(right), L"", false);
        } else if (right_root.has_directory) {
            joined = wide_join(left, left_root.name_length, right, false);
        } else {
            const size_t left_length = wcslen(left);
            const wchar_t *suffix = right + right_root.name_length;
            joined = wide_join(left, left_length, suffix, *suffix && left[left_length - 1] != L'\\');
        }
        normalize_extended_prefix(joined);
        result = rv_utf8_from_wide(joined, NULL);
        rv_free(joined);
    }
    rv_free(left);
    rv_free(right);
    return result ? result : rv_fmt("%s\\%s", directory, child);
}

static wchar_t *absolute_windows(const wchar_t *path, const char **error)
{
    DWORD capacity = 256;
    wchar_t *buffer = NULL;
    for (;;) {
        buffer = rv_resize(buffer, (size_t)capacity * sizeof(*buffer));
        const DWORD written = GetFullPathNameW(path, capacity, buffer, NULL);
        if (written == 0) {
            *error = windows_error("无法取得绝对路径", NULL, GetLastError());
            rv_free(buffer);
            return NULL;
        }
        if (written < capacity) return buffer;
        capacity = written + 1;
    }
}

static HANDLE open_existing(const wchar_t *path)
{
    return CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
}

static wchar_t *final_path_windows(HANDLE handle, const char **error)
{
    const DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
    DWORD capacity = 256;
    wchar_t *buffer = NULL;
    for (;;) {
        buffer = rv_resize(buffer, (size_t)capacity * sizeof(*buffer));
        const DWORD written = GetFinalPathNameByHandleW(handle, buffer, capacity, flags);
        if (written == 0) {
            *error = windows_error("无法解析规范路径", NULL, GetLastError());
            rv_free(buffer);
            return NULL;
        }
        if (written < capacity) return buffer;
        capacity = written + 1;
    }
}

static char *canonical_windows_result(wchar_t *prefix, const wchar_t *suffix, const char **error)
{
    normalize_extended_prefix(prefix);
    wchar_t *full = wide_join(prefix, wcslen(prefix), suffix, false);
    const WindowsRoot root = windows_root(full);
    size_t length = root.length;
    const wchar_t *read = full + length;
    while (*read) {
        while (*read == L'\\') ++read;
        if (!*read) break;
        const wchar_t *next = wcschr(read, L'\\');
        const size_t component_length = next ? (size_t)(next - read) : wcslen(read);
        if (component_length == 2 && read[0] == L'.' && read[1] == L'.') {
            while (length > root.length && full[length - 1] != L'\\') --length;
            if (length > root.length) --length;
        } else if (component_length != 1 || *read != L'.') {
            if (length && full[length - 1] != L'\\' && full[length - 1] != L':')
                full[length++] = L'\\';
            wmemmove(full + length, read, component_length);
            length += component_length;
        }
        read += component_length;
    }
    full[length] = L'\0';
    char *result = rv_utf8_from_wide(full, error);
    rv_free(full);
    return result;
}

const char *rv_canonical(const char *path, const char **error)
{
    *error = NULL;
    if (!*path) return "";
    wchar_t *wide = widen(path, error);
    if (!wide) return NULL;
    wchar_t *full = absolute_windows(wide, error);
    rv_free(wide);
    if (!full) return NULL;

    const WindowsRoot root = windows_root(full);
    size_t end = wcslen(full);
    while (end > root.length && full[end - 1] == L'\\') --end;
    DWORD code = ERROR_PATH_NOT_FOUND;
    const char *result = NULL;
    while (end) {
        const wchar_t saved = full[end];
        full[end] = L'\0';
        const HANDLE handle = open_existing(full);
        if (handle != INVALID_HANDLE_VALUE) {
            full[end] = saved;
            wchar_t *prefix = final_path_windows(handle, error);
            CloseHandle(handle);
            if (prefix) {
                result = canonical_windows_result(prefix, full + end, error);
                rv_free(prefix);
            }
            break;
        }
        code = GetLastError();
        if (code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION ||
            code == ERROR_LOCK_VIOLATION) {
            char *candidate = rv_utf8_from_wide(full, NULL);
            *error = windows_error("无法访问规范路径前缀", candidate, code);
            rv_free(candidate);
            break;
        }
        full[end] = saved;
        if (end <= root.length) break;
        while (end > root.length && full[end - 1] != L'\\') --end;
        if (end > root.length) --end;
    }
    if (!result && !*error)
        *error = windows_error("无法解析任何已存在路径前缀", path, code);
    rv_free(full);
    return result;
}

bool rv_path_within(const char *child, const char *parent)
{
    wchar_t *child_wide = widen(child, NULL);
    wchar_t *parent_wide = widen(parent, NULL);
    bool within = false;
    if (child_wide && parent_wide) {
        /* rv_canonical has already normalized both paths. */
        const size_t child_length = wcslen(child_wide);
        size_t parent_length = wcslen(parent_wide);
        while (parent_length && parent_wide[parent_length - 1] == L'\\') --parent_length;
        within = parent_length != 0 && parent_length <= child_length &&
            windows_equal(child_wide, parent_length, parent_wide, parent_length) &&
            (child_wide[parent_length] == L'\0' || child_wide[parent_length] == L'\\');
    }
    rv_free(child_wide);
    rv_free(parent_wide);
    return within;
}

static bool regular_windows_file(const wchar_t *path, DWORD attributes, DWORD *error)
{
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
    const HANDLE handle = open_existing(path);
    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) *error = code;
        return false;
    }
    BY_HANDLE_FILE_INFORMATION attributes_by_handle;
    const BOOL found = GetFileInformationByHandle(handle, &attributes_by_handle);
    if (!found) *error = GetLastError();
    CloseHandle(handle);
    return found && !(attributes_by_handle.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool rv_list_files(const char *directory, StrVec *files, const char **error)
{
    files->len = 0;
    *error = NULL;
    wchar_t *native = widen(directory, error);
    if (!native) return false;
    const DWORD attributes = GetFileAttributesW(native);
    if (attributes == INVALID_FILE_ATTRIBUTES)
        *error = windows_error("无法访问目录", directory, GetLastError());
    else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
        *error = rv_fmt("不是目录: %s", directory);
    if (*error) {
        rv_free(native);
        return false;
    }

    const size_t length = wcslen(native);
    const bool separator = length == 0 || native[length - 1] != L'\\';
    wchar_t *pattern = wide_join(native, length, L"*", separator);
    WIN32_FIND_DATAW data;
    const HANDLE search = FindFirstFileW(pattern, &data);
    if (search == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND) *error = windows_error("无法列举目录", directory, code);
    } else {
        for (;;) {
            if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                DWORD code = ERROR_SUCCESS;
                wchar_t *path = wide_join(native, length, data.cFileName, separator);
                const bool regular = regular_windows_file(path, data.dwFileAttributes, &code);
                if (regular || code != ERROR_SUCCESS) {
                    normalize_extended_prefix(path);
                    char *name = rv_utf8_from_wide(path, error);
                    if (name && regular) {
                        RV_PUSH(*files, name);
                    } else if (name) {
                        *error = windows_error("无法检查文件", name, code);
                        rv_free(name);
                    }
                }
                rv_free(path);
                if (*error) break;
            }
            if (!FindNextFileW(search, &data)) {
                const DWORD code = GetLastError();
                if (code != ERROR_NO_MORE_FILES) *error = windows_error("无法列举目录", directory, code);
                break;
            }
        }
        FindClose(search);
    }
    rv_free(pattern);
    rv_free(native);
    if (*error) files->len = 0;
    return *error == NULL;
}

bool rv_mkdirs(const char *directory, const char **error)
{
    *error = NULL;
    if (!*directory) {
        *error = "目录路径为空";
        return false;
    }
    wchar_t *native = widen(directory, error);
    if (!native) return false;
    const WindowsRoot root = windows_root(native);
    size_t length = wcslen(native);
    while (length > root.length && native[length - 1] == L'\\') native[--length] = L'\0';
    wchar_t *component = native + root.length;
    while (*component) {
        while (*component == L'\\') ++component;
        if (!*component) break;
        wchar_t *end = component + wcscspn(component, L"\\");
        const wchar_t saved = *end;
        *end = L'\0';
        if (!CreateDirectoryW(native, NULL)) {
            const DWORD code = GetLastError();
            const DWORD attributes = code == ERROR_ALREADY_EXISTS
                ? GetFileAttributesW(native) : INVALID_FILE_ATTRIBUTES;
            if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
                char *name = rv_utf8_from_wide(native, NULL);
                *error = windows_error("无法创建目录", name, code);
                rv_free(name);
                break;
            }
        }
        *end = saved;
        component = end;
    }
    if (!*error) {
        const DWORD attributes = GetFileAttributesW(native);
        if (attributes == INVALID_FILE_ATTRIBUTES)
            *error = windows_error("无法访问目录", directory, GetLastError());
        else if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
            *error = rv_fmt("路径不是目录: %s", directory);
    }
    rv_free(native);
    return *error == NULL;
}

static FILE *open_stream(const char *path, bool write)
{
    wchar_t *native = widen(path, NULL);
    if (!native) return NULL;
    FILE *file = _wfopen(native, write ? L"wb" : L"rb");
    rv_free(native);
    return file;
}

#else

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

bool rv_relative(const char *path)
{
    return *path != '/';
}

char *rv_join(const char *directory, const char *child)
{
    if (!*directory || *child == '/') return rv_dup(child);
    if (!*child) return rv_dup(directory);
    return rv_fmt("%s%s%s", directory, directory[strlen(directory) - 1] == '/' ? "" : "/", child);
}

static const char *posix_error(const char *operation, const char *path, int code)
{
    return rv_fmt("%s %s (%s)", operation, path, strerror(code));
}

static char *absolute_posix(const char *path, const char **error)
{
    if (*path == '/') return rv_dup(path);
    size_t capacity = 256;
    char *directory = NULL;
    for (;;) {
        directory = rv_resize(directory, capacity);
        if (getcwd(directory, capacity)) break;
        const int code = errno;
        if (code != ERANGE) {
            *error = posix_error("无法取得绝对路径", path, code);
            rv_free(directory);
            return NULL;
        }
        capacity *= 2;
    }
    char *result = rv_join(directory, path);
    rv_free(directory);
    return result;
}

static void normalize_absolute_posix(char *path)
{
    char *write = path + 1;
    const char *read = write;
    while (*read) {
        while (*read == '/') ++read;
        if (!*read) break;
        const size_t length = strcspn(read, "/");
        if (length == 2 && read[0] == '.' && read[1] == '.') {
            while (write > path + 1 && write[-1] != '/') --write;
            if (write > path + 1) --write;
        } else if (length != 1 || *read != '.') {
            if (write > path + 1) *write++ = '/';
            memmove(write, read, length);
            write += length;
        }
        read += length;
    }
    *write = '\0';
}

static char *canonical_prefix_posix(char *absolute, const char **error)
{
    size_t end = strlen(absolute);
    while (end > 1 && absolute[end - 1] == '/') --end;
    for (;;) {
        const char saved = absolute[end];
        absolute[end] = '\0';
        char *prefix = realpath(absolute, NULL);
        const int code = errno;
        if (prefix) {
            absolute[end] = saved;
            char *result = rv_fmt("%s%s", prefix, absolute + end);
            free(prefix);
            normalize_absolute_posix(result);
            return result;
        }
        if (end <= 1 || (code != ENOENT && code != ENOTDIR)) {
            *error = posix_error("无法解析规范路径前缀", absolute, code);
            absolute[end] = saved;
            return NULL;
        }
        absolute[end] = saved;
        while (end > 1 && absolute[end - 1] != '/') --end;
        if (end > 1) --end;
    }
}

const char *rv_canonical(const char *path, const char **error)
{
    *error = NULL;
    if (!*path) return "";
    char *absolute = absolute_posix(path, error);
    if (!absolute) return NULL;
    char *result = canonical_prefix_posix(absolute, error);
    rv_free(absolute);
    if (!result) return NULL;

    /* A missing prefix followed by ".." can expose an existing symlink. */
    char *resolved = canonical_prefix_posix(result, error);
    rv_free(result);
    return resolved;
}

bool rv_path_within(const char *child, const char *parent)
{
    size_t length = strlen(parent);
    while (length > 1 && parent[length - 1] == '/') --length;
    if (length == 1 && parent[0] == '/') return *child == '/';
    return strncmp(child, parent, length) == 0 && (child[length] == '\0' || child[length] == '/');
}

bool rv_list_files(const char *directory, StrVec *files, const char **error)
{
    files->len = 0;
    *error = NULL;
    DIR *stream = opendir(directory);
    if (!stream) {
        const int code = errno;
        *error = code == ENOTDIR ? rv_fmt("不是目录: %s", directory) :
            posix_error("无法访问目录", directory, code);
        return false;
    }
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(stream);
        if (!entry) {
            if (errno) *error = posix_error("无法列举目录", directory, errno);
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        char *file = rv_join(directory, entry->d_name);
        struct stat status;
        if (stat(file, &status) == 0) {
            if (S_ISREG(status.st_mode)) {
                RV_PUSH(*files, file);
                continue;
            }
        } else {
            const int code = errno;
            if (code != ENOENT && code != ENOTDIR) *error = posix_error("无法检查文件", file, code);
        }
        rv_free(file);
        if (*error) break;
    }
    if (closedir(stream) != 0 && !*error)
        *error = posix_error("无法列举目录", directory, errno);
    if (*error) files->len = 0;
    return *error == NULL;
}

bool rv_mkdirs(const char *directory, const char **error)
{
    *error = NULL;
    if (!*directory) {
        *error = "目录路径为空";
        return false;
    }
    char *native = rv_dup(directory);
    char *component = native;
    while (*component) {
        while (*component == '/') ++component;
        if (!*component) break;
        char *end = component + strcspn(component, "/");
        const char saved = *end;
        *end = '\0';
        if (mkdir(native, 0777) != 0) {
            const int code = errno;
            struct stat status;
            if (code != EEXIST || stat(native, &status) != 0 || !S_ISDIR(status.st_mode)) {
                *error = posix_error("无法创建目录", native, code);
                break;
            }
        }
        *end = saved;
        component = end;
    }
    rv_free(native);
    return *error == NULL;
}

static FILE *open_stream(const char *path, bool write)
{
    if (!write) return fopen(path, "rb");
    const int descriptor = open(path, O_WRONLY | O_CREAT | O_NOFOLLOW | O_NONBLOCK, 0666);
    if (descriptor < 0) return NULL;

    /* An old output file must not alias one of the input files. */
    struct stat status;
    if (fstat(descriptor, &status) != 0 || !S_ISREG(status.st_mode) || status.st_nlink != 1) {
        close(descriptor);
        return NULL;
    }
    FILE *file = fdopen(descriptor, "wb");
    if (!file) {
        close(descriptor);
        return NULL;
    }
    if (ftruncate(descriptor, 0) != 0) {
        fclose(file);
        return NULL;
    }
    return file;
}

#endif

const char *rv_extension(const char *path)
{
    const char *filename = path;
    for (const char *current = path; *current; ++current) {
        if (*current == '/'
#ifdef _WIN32
            || *current == '\\'
#endif
        ) filename = current + 1;
    }
    const char *dot = strrchr(filename, '.');
    if (!dot || dot == filename || strcmp(filename, "..") == 0) return "";
    char *extension = rv_dup(dot);
    for (char *current = extension; *current; ++current)
        if (*current >= 'A' && *current <= 'Z') *current += 'a' - 'A';
    return extension;
}

FileStatus rv_read_file(const char *path, char **data, size_t *length)
{
    *data = NULL;
    *length = 0;
    FILE *file = open_stream(path, false);
    if (!file) return FILE_OPEN_ERROR;

    String bytes = {0};
    char buffer[8192];
    size_t count;
    do {
        count = fread(buffer, 1, sizeof(buffer), file);
        rv_appendn(&bytes, buffer, count);
    } while (count == sizeof(buffer));
    bool failed = ferror(file) || !feof(file);
    if (fclose(file) != 0) failed = true;
    if (failed) {
        rv_free(bytes.data);
        return FILE_IO_ERROR;
    }
    *data = bytes.data ? bytes.data : rv_dup("");
    *length = bytes.len;
    return FILE_OK;
}

FileStatus rv_write_file(const char *path, const char *data, size_t length)
{
    FILE *file = open_stream(path, true);
    if (!file) return FILE_OPEN_ERROR;

    bool failed = length != 0 && fwrite(data, 1, length, file) != length;
    if (fclose(file) != 0) failed = true;
    return failed ? FILE_IO_ERROR : FILE_OK;
}
