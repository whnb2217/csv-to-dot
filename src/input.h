#pragma once

#include "model.h"
#include "path.h"

#include <cstddef>
#include <string>
#include <vector>

namespace reqviz {

struct Diagnostic {
    std::string code;
    SourceLocation location;
    std::string message;
};

class Diagnostics {
public:
    void add(std::string code, SourceLocation location, std::string message);

    bool has_errors() const noexcept;
    std::size_t error_count() const noexcept;
    const std::vector<Diagnostic>& entries() const noexcept;

private:
    std::vector<Diagnostic> entries_;
};

std::string format_diagnostic(const Diagnostic& diagnostic);

struct LoadOptions {
    Path spec;
    std::string encoding;
};
class DataLoader {
public:
    static bool load(const Path& directory, Model& model,
                     Diagnostics& diagnostics, const LoadOptions& options = LoadOptions());
};

bool parse_positive_int(const std::string& value, int& result);

}  // namespace reqviz
