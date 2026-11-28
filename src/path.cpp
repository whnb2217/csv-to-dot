#include "path.h"

#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <windows.h>
#include <cwchar>

namespace reqviz {
namespace {

bool has_embedded_nul(const std::string& value) {
    return value.find('\0') != std::string::npos;
}

struct WindowsRoot {
    std::size_t name_length;
    std::size_t length;
    bool has_directory;

    WindowsRoot() : name_length(0), length(0), has_directory(false) {}
};

std::string windows_error(const std::string& operation, DWORD error) {
    return operation + " (Windows error " +
           std::to_string(static_cast<unsigned long>(error)) + ")";
}

std::runtime_error windows_exception(const std::string& operation, DWORD error) {
    return std::runtime_error(windows_error(operation, error));
}

std::wstring widen(const std::string& value) {
    if (has_embedded_nul(value)) throw std::runtime_error("路径包含 NUL 字符");
    if (value.empty()) return std::wstring();
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::runtime_error("UTF-8 路径过长");
    const int input_size = static_cast<int>(value.size());
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                        value.data(), input_size, nullptr, 0);
    if (size == 0) throw windows_exception("无效的 UTF-8 路径", GetLastError());
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), input_size,
                           &result[0], size) == 0)
        throw windows_exception("UTF-8 转 UTF-16 失败", GetLastError());
    return result;
}

std::string narrow(const std::wstring& value) {
    if (value.empty()) return std::string();
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::runtime_error("UTF-16 路径过长");
    const int input_size = static_cast<int>(value.size());
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                        value.data(), input_size, nullptr, 0,
                                        nullptr, nullptr);
    if (size == 0) throw windows_exception("无效的 UTF-16 路径", GetLastError());
    std::string result(static_cast<std::size_t>(size), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), input_size,
                            &result[0], size, nullptr, nullptr) == 0)
        throw windows_exception("UTF-16 转 UTF-8 失败", GetLastError());
    return result;
}

wchar_t ascii_lower(wchar_t value) {
    return value >= L'A' && value <= L'Z' ? value + (L'a' - L'A') : value;
}

bool starts_with_insensitive(const std::wstring& value, const wchar_t* prefix) {
    const std::size_t length = std::char_traits<wchar_t>::length(prefix);
    if (value.size() < length) return false;
    for (std::size_t i = 0; i < length; ++i) {
        if (ascii_lower(value[i]) != ascii_lower(prefix[i])) return false;
    }
    return true;
}

std::wstring normalize_separators(std::wstring value) {
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == L'/') value[i] = L'\\';
    }
    return value;
}

std::wstring normalize_extended_prefix(const std::wstring& value) {
    if (starts_with_insensitive(value, L"\\\\?\\UNC\\"))
        return L"\\\\" + value.substr(8);
    if (value.size() >= 6 && starts_with_insensitive(value, L"\\\\?\\") &&
        value[5] == L':' && ((value[4] >= L'A' && value[4] <= L'Z') ||
                            (value[4] >= L'a' && value[4] <= L'z')))
        return value.substr(4);
    return value;
}

WindowsRoot windows_root(const std::wstring& value) {
    WindowsRoot root;
    std::size_t server_start = 0;
    bool unc = false;

    if (starts_with_insensitive(value, L"\\\\?\\UNC\\")) {
        server_start = 8;
        unc = true;
    } else if (value.size() >= 2 && value[0] == L'\\' && value[1] == L'\\' &&
               !starts_with_insensitive(value, L"\\\\?\\") &&
               !starts_with_insensitive(value, L"\\\\.\\")) {
        server_start = 2;
        unc = true;
    }

    if (unc) {
        const std::size_t server_end = value.find(L'\\', server_start);
        if (server_end == std::wstring::npos || server_end == server_start) return root;
        const std::size_t share_start = server_end + 1;
        const std::size_t share_end = value.find(L'\\', share_start);
        if (share_end == share_start) return root;
        if (share_end == std::wstring::npos) {
            root.name_length = value.size();
            root.length = value.size();
        } else {
            root.name_length = share_end;
            root.has_directory = true;
            root.length = share_end + 1;
        }
        return root;
    }

    std::size_t drive_name = 0;
    if (value.size() >= 2 && value[1] == L':') drive_name = 2;
    if (value.size() >= 6 && starts_with_insensitive(value, L"\\\\?\\") &&
        value[5] == L':') drive_name = 6;
    if (drive_name != 0) {
        root.name_length = drive_name;
        root.length = drive_name;
        if (value.size() > drive_name && value[drive_name] == L'\\') {
            root.has_directory = true;
            root.length = drive_name + 1;
        }
        return root;
    }

    if (starts_with_insensitive(value, L"\\\\?\\") ||
        starts_with_insensitive(value, L"\\\\.\\")) {
        const std::size_t end = value.find(L'\\', 4);
        if (end == std::wstring::npos) {
            root.name_length = value.size();
            root.length = value.size();
        } else {
            root.name_length = end;
            root.has_directory = true;
            root.length = end + 1;
        }
        return root;
    }

    if (!value.empty() && value[0] == L'\\') {
        root.has_directory = true;
        root.length = 1;
    }
    return root;
}

bool windows_absolute(const std::wstring& value) {
    const WindowsRoot root = windows_root(value);
    return root.name_length != 0 && root.has_directory;
}

bool windows_equal(const std::wstring& left, const std::wstring& right) {
    if (left.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        right.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::runtime_error("路径分量过长");
    const int result = CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
                                            right.data(), static_cast<int>(right.size()), TRUE);
    if (result == 0) throw windows_exception("路径大小写比较失败", GetLastError());
    return result == CSTR_EQUAL;
}

std::wstring lexical_normal_windows(const std::wstring& input) {
    const std::wstring value = normalize_separators(input);
    if (value.empty()) return std::wstring();
    const WindowsRoot root = windows_root(value);
    std::vector<std::wstring> components;
    std::size_t position = root.length;
    while (position < value.size()) {
        while (position < value.size() && value[position] == L'\\') ++position;
        if (position == value.size()) break;
        const std::size_t end = value.find(L'\\', position);
        const std::wstring component = value.substr(position, end - position);
        position = end == std::wstring::npos ? value.size() : end;
        if (component == L".") continue;
        if (component == L"..") {
            if (!components.empty() && components.back() != L"..") {
                components.pop_back();
            } else if (!root.has_directory) {
                components.push_back(component);
            }
        } else {
            components.push_back(component);
        }
    }

    std::wstring result = value.substr(0, root.name_length);
    if (root.has_directory) result += L'\\';
    for (std::size_t i = 0; i < components.size(); ++i) {
        if (!result.empty() && result[result.size() - 1] != L'\\' &&
            result[result.size() - 1] != L':') result += L'\\';
        result += components[i];
    }
    if (result.empty()) return L".";
    return result;
}

std::wstring absolute_windows(const std::wstring& path) {
    std::vector<wchar_t> buffer(256);
    for (;;) {
        const DWORD result = GetFullPathNameW(path.c_str(),
                                              static_cast<DWORD>(buffer.size()),
                                              &buffer[0], nullptr);
        if (result == 0) throw windows_exception("无法取得绝对路径", GetLastError());
        if (result < buffer.size()) {
            return normalize_separators(std::wstring(&buffer[0], result));
        }
        buffer.resize(static_cast<std::size_t>(result) + 1);
    }
}

class HandleGuard {
public:
    explicit HandleGuard(HANDLE handle) : handle_(handle) {}
    ~HandleGuard() { CloseHandle(handle_); }
private:
    HANDLE handle_;
};

std::wstring final_path_windows(HANDLE handle) {
    const DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_DOS;
    DWORD size = GetFinalPathNameByHandleW(handle, nullptr, 0, flags);
    if (size == 0) throw windows_exception("无法解析规范路径", GetLastError());
    std::vector<wchar_t> buffer(static_cast<std::size_t>(size) + 1);
    for (;;) {
        const DWORD result = GetFinalPathNameByHandleW(handle, &buffer[0],
                                                       static_cast<DWORD>(buffer.size()), flags);
        if (result == 0) throw windows_exception("无法解析规范路径", GetLastError());
        if (result < buffer.size()) return std::wstring(&buffer[0], result);
        buffer.resize(static_cast<std::size_t>(result) + 1);
    }
}

std::vector<std::wstring> windows_components(const std::wstring& input) {
    const std::wstring value = normalize_separators(normalize_extended_prefix(input));
    const WindowsRoot root = windows_root(value);
    std::vector<std::wstring> result;
    if (root.name_length != 0) result.push_back(value.substr(0, root.name_length));
    if (root.has_directory) result.push_back(L"\\");
    std::size_t position = root.length;
    while (position < value.size()) {
        while (position < value.size() && value[position] == L'\\') ++position;
        if (position == value.size()) break;
        const std::size_t end = value.find(L'\\', position);
        result.push_back(value.substr(position, end - position));
        position = end == std::wstring::npos ? value.size() : end;
    }
    return result;
}

FILE* open_windows(const Path& path, const wchar_t* mode) {
    try {
        const std::wstring native = widen(path.u8string());
        return _wfopen(native.c_str(), mode);
    } catch (const std::runtime_error&) {
        return nullptr;
    }
}

FileStatus read_stream(FILE* file, std::string& bytes) {
    char buffer[8192];
    bool failed = false;
    for (;;) {
        const std::size_t count = std::fread(buffer, 1, sizeof(buffer), file);
        if (count != 0) bytes.append(buffer, count);
        if (count != sizeof(buffer)) {
            failed = std::ferror(file) != 0 || std::feof(file) == 0;
            break;
        }
    }
    if (std::fclose(file) != 0) failed = true;
    if (failed) {
        bytes.clear();
        return FileStatus::io_error;
    }
    return FileStatus::ok;
}

FileStatus write_stream(FILE* file, const std::string& bytes) {
    std::size_t position = 0;
    bool failed = false;
    while (position < bytes.size()) {
        const std::size_t count = std::fwrite(bytes.data() + position, 1,
                                              bytes.size() - position, file);
        if (count == 0 || std::ferror(file)) {
            failed = true;
            break;
        }
        position += count;
    }
    if (std::fclose(file) != 0) failed = true;
    return failed ? FileStatus::io_error : FileStatus::ok;
}

}  // namespace

Path::Path() = default;
Path::Path(const std::string& utf8) : value_(utf8) {}

bool Path::empty() const {
    return value_.empty();
}

bool Path::is_relative() const {
    return !windows_absolute(normalize_separators(widen(value_)));
}

std::string Path::u8string() const {
    return value_;
}

Path operator/(const Path& base, const Path& child) {
    return base / child.u8string();
}

Path operator/(const Path& base, const std::string& child) {
    if (base.empty()) return Path(child);
    if (child.empty()) return base;
    const std::wstring left = normalize_separators(widen(base.u8string()));
    const std::wstring right = normalize_separators(widen(child));
    const WindowsRoot left_root = windows_root(left);
    const WindowsRoot right_root = windows_root(right);
    if (right_root.name_length != 0 &&
        (right_root.has_directory || left_root.name_length == 0 ||
         !windows_equal(left.substr(0, left_root.name_length),
                        right.substr(0, right_root.name_length))))
        return Path(narrow(normalize_extended_prefix(right)));

    if (right_root.has_directory)
        return Path(narrow(normalize_extended_prefix(
            left.substr(0, left_root.name_length) + right)));

    std::wstring result = left;
    const std::wstring relative = right.substr(right_root.name_length);
    if (relative.empty()) return Path(narrow(normalize_extended_prefix(result)));
    if (result.back() != L'\\') result += L'\\';
    result += relative;
    return Path(narrow(normalize_extended_prefix(result)));
}

std::string extension_lower(const Path& path) {
    const std::string value = path.u8string();
    std::size_t filename = 0;
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '/' || value[i] == '\\') filename = i + 1;
    }
    const std::string name = value.substr(filename);
    if (name == "." || name == "..") return std::string();
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0) return std::string();
    std::string result = name.substr(dot);
    for (std::size_t i = 0; i < result.size(); ++i) {
        if (result[i] >= 'A' && result[i] <= 'Z') result[i] += 'a' - 'A';
    }
    return result;
}

bool list_regular_files(const Path& directory, std::vector<Path>& files, std::string& error) {
    files.clear();
    error.clear();
    try {
        const std::wstring native = widen(directory.u8string());
        const DWORD attributes = GetFileAttributesW(native.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            error = windows_error("无法访问目录 " + directory.u8string(), GetLastError());
            return false;
        }
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            error = "不是目录: " + directory.u8string();
            return false;
        }

        std::wstring pattern = native;
        if (pattern.empty() || pattern[pattern.size() - 1] != L'\\') pattern += L'\\';
        pattern += L'*';
        WIN32_FIND_DATAW data;
        HANDLE handle = FindFirstFileW(pattern.c_str(), &data);
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD code = GetLastError();
            if (code == ERROR_FILE_NOT_FOUND) return true;
            error = windows_error("无法列举目录 " + directory.u8string(), code);
            return false;
        }
        struct FindGuard {
            explicit FindGuard(HANDLE value) : handle(value) {}
            ~FindGuard() { FindClose(handle); }
            HANDLE handle;
        } guard(handle);
        for (;;) {
            const std::wstring name(data.cFileName);
            if (name != L"." && name != L".." &&
                (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                const Path path = directory / narrow(name);
                bool regular = true;
                if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
                    const DWORD target = GetFileAttributesW(widen(path.u8string()).c_str());
                    if (target == INVALID_FILE_ATTRIBUTES) {
                        const DWORD code = GetLastError();
                        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
                            files.clear();
                            error = windows_error("无法检查文件 " + path.u8string(), code);
                            return false;
                        }
                        regular = false;
                    } else if ((target & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                        regular = false;
                    }
                }
                if (regular) files.push_back(path);
            }
            if (!FindNextFileW(handle, &data)) {
                const DWORD code = GetLastError();
                if (code != ERROR_NO_MORE_FILES) {
                    files.clear();
                    error = windows_error("无法列举目录 " + directory.u8string(), code);
                    return false;
                }
                break;
            }
        }
        return true;
    } catch (const std::runtime_error& exception) {
        files.clear();
        error = exception.what();
        return false;
    }
}

bool create_directories(const Path& directory, std::string& error) {
    error.clear();
    if (directory.empty()) {
        error = "目录路径为空";
        return false;
    }
    try {
        std::wstring native = normalize_separators(widen(directory.u8string()));
        const WindowsRoot root = windows_root(native);
        while (native.size() > root.length && native[native.size() - 1] == L'\\')
            native.erase(native.size() - 1);

        std::size_t position = root.length;
        while (position < native.size()) {
            while (position < native.size() && native[position] == L'\\') ++position;
            if (position == native.size()) break;
            const std::size_t end = native.find(L'\\', position);
            const std::wstring current = native.substr(0, end);
            if (!CreateDirectoryW(current.c_str(), nullptr)) {
                const DWORD code = GetLastError();
                const DWORD attributes = code == ERROR_ALREADY_EXISTS
                    ? GetFileAttributesW(current.c_str()) : INVALID_FILE_ATTRIBUTES;
                if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                    error = windows_error("无法创建目录 " + narrow(current), code);
                    return false;
                }
            }
            position = end == std::wstring::npos ? native.size() : end;
        }

        const DWORD attributes = GetFileAttributesW(native.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            error = windows_error("无法访问目录 " + directory.u8string(), GetLastError());
            return false;
        }
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            error = "路径不是目录: " + directory.u8string();
            return false;
        }
        return true;
    } catch (const std::runtime_error& exception) {
        error = exception.what();
        return false;
    }
}

Path weakly_canonical(const Path& path) {
    if (path.empty()) return Path();
    const std::wstring full = absolute_windows(widen(path.u8string()));
    const WindowsRoot root = windows_root(full);
    std::size_t end = full.size();
    while (end > root.length && full[end - 1] == L'\\') --end;
    DWORD last_error = ERROR_PATH_NOT_FOUND;

    while (end != 0) {
        const std::wstring candidate = full.substr(0, end);
        HANDLE raw = CreateFileW(candidate.c_str(), 0,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (raw != INVALID_HANDLE_VALUE) {
            HandleGuard handle(raw);
            const std::wstring canonical = final_path_windows(raw);
            const std::wstring result = lexical_normal_windows(canonical + full.substr(end));
            return Path(narrow(normalize_extended_prefix(result)));
        }

        last_error = GetLastError();
        if (last_error == ERROR_ACCESS_DENIED || last_error == ERROR_SHARING_VIOLATION ||
            last_error == ERROR_LOCK_VIOLATION)
            throw windows_exception("无法访问规范路径前缀 " + narrow(candidate), last_error);
        if (end <= root.length) break;
        const std::size_t separator = full.rfind(L'\\', end - 1);
        if (separator == std::wstring::npos || separator < root.length) end = root.length;
        else end = separator;
    }
    throw windows_exception("无法解析任何已存在路径前缀 " + path.u8string(), last_error);
}

bool path_within(const Path& child, const Path& parent) {
    const std::vector<std::wstring> child_parts = windows_components(widen(child.u8string()));
    const std::vector<std::wstring> parent_parts = windows_components(widen(parent.u8string()));
    if (parent_parts.size() > child_parts.size()) return false;
    for (std::size_t i = 0; i < parent_parts.size(); ++i) {
        if (!windows_equal(child_parts[i], parent_parts[i])) return false;
    }
    return true;
}

FileStatus read_binary(const Path& path, std::string& bytes) {
    bytes.clear();
    FILE* file = open_windows(path, L"rb");
    if (file == nullptr) return FileStatus::open_error;
    return read_stream(file, bytes);
}

FileStatus write_binary(const Path& path, const std::string& bytes) {
    FILE* file = open_windows(path, L"wb");
    if (file == nullptr) return FileStatus::open_error;
    return write_stream(file, bytes);
}

}  // namespace reqviz
