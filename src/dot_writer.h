#pragma once
#include "graph.h"
#include "path.h"
#include <vector>
namespace reqviz {
class Diagnostics;
class DotWriter {
public:
    static std::vector<Path> write_all(
        const std::vector<Graph>& graphs, const Path& output,
        Diagnostics& diagnostics);
};
}  // namespace reqviz
