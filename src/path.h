#pragma once

#include <string>
#include <vector>

namespace reqviz {

class Path {
public:
    Path();
    explicit Path(const std::string& utf8);

    bool empty() const;
    bool is_relative() const;
    std::string u8string() const;

private:
    std::string value_;
};

Path operator/(const Path& base, const Path& child);
Path operator/(const Path& base, const std::string& child);
std::string extension_lower(const Path& path);

bool list_regular_files(const Path& directory, std::vector<Path>& files, std::string& error);
bool create_directories(const Path& directory, std::string& error);
Path weakly_canonical(const Path& path);
bool path_within(const Path& child, const Path& parent);

enum class FileStatus { ok, open_error, io_error };
FileStatus read_binary(const Path& path, std::string& bytes);
FileStatus write_binary(const Path& path, const std::string& bytes);

}  // namespace reqviz
