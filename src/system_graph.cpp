#include "graph.h"
#include "model.h"

namespace reqviz {
Graph build_system_graph(const Model& model) {
    Graph overview;
    overview.id="system_connections"; overview.title="子系统交联总图"; overview.overview=true;
    for (const auto& entry:model.subsystems) {
        const auto& s=entry.second;
        GraphNode n;
        n.id="system:"+s.code; n.kind=NodeKind::subsystem;
        n.name=s.name; n.meaning=s.meaning;
        overview.nodes.emplace(n.id,n);
    }
    using Route=std::pair<std::string,std::string>;
    std::map<Route,GraphEdge> routes;
    for (const auto& entry:model.interfaces) {
        const auto& i=entry.second;
        auto& edge=routes[{i.tx,i.rx}];
        edge.from="system:"+i.tx; edge.to="system:"+i.rx; edge.kind=EdgeKind::interface_information;
        edge.information.push_back({i.meaning,i.note});
    }
    for (const auto& route:routes) overview.edges.push_back(route.second);
    return overview;
}
}  // namespace reqviz
