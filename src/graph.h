#pragma once
#include <map>
#include <string>
#include <vector>

namespace reqviz {
struct Model;
struct RequirementReferences;
struct SourceLocation;
class Diagnostics;
enum class NodeKind { subsystem, requirement, parameter, variable };
enum class EdgeKind { interface_information, parameter_reference, variable_reference, requirement_dependency };
struct GraphNode {
    std::string id;
    NodeKind kind=NodeKind::requirement;
    std::string name, meaning, expression, note, default_value, group;
    bool context=false;
};
struct GraphInformation {
    std::string meaning, note;
};
struct GraphEdge {
    std::string from, to;
    EdgeKind kind=EdgeKind::variable_reference;
    bool condition=false;
    std::vector<GraphInformation> information;
};
struct GraphGroup { std::string name; };
struct Graph {
    std::string id, title;
    bool overview=false;
    std::map<std::string,GraphNode> nodes;
    std::map<std::string,GraphGroup> groups;
    std::vector<GraphEdge> edges;
};

// The caller must validate the model before building graphs.
Graph build_system_graph(const Model& model);
void append_requirement_graphs(const Model& model, std::vector<Graph>& result);

void collect_requirement_references(Model& model, Diagnostics& diagnostics);
class ReferenceScanner {
public:
    static RequirementReferences scan(const std::string& expression, const Model& model,
                                     SourceLocation source, Diagnostics& diagnostics);
};
bool identifier(const std::string& text);
bool reserved_identifier(const std::string& text);
}  // namespace reqviz
