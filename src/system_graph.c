#include "reqviz.h"

#include <stdlib.h>
#include <string.h>

static int compare_interfaces(const void *left, const void *right) {
    const Interface *a = *(const Interface *const *)left;
    const Interface *b = *(const Interface *const *)right;
    int route_order = strcmp(a->tx, b->tx);
    if (route_order == 0) {
        route_order = strcmp(a->rx, b->rx);
    }
    if (route_order != 0) {
        return route_order;
    }
    return (a->id > b->id) - (a->id < b->id);
}

Graph rv_build_system_graph(const Model *model) {
    Graph graph = {
        .id = "system_connections",
        .title = "子系统交联总图",
        .overview = true,
    };
    for (size_t index = 0; index < model->subsystems.len; ++index) {
        const Subsystem *subsystem = &model->subsystems.data[index];
        GraphNode node = {
            .id = rv_fmt("system:%s", subsystem->code),
            .kind = NODE_SUBSYSTEM,
            .name = subsystem->name,
            .meaning = subsystem->meaning,
        };
        rv_put_node(&graph, node);
    }

    const size_t count = model->interfaces.len;
    if (count == 0) {
        return graph;
    }
    const Interface **routes = rv_alloc(count * sizeof(*routes));
    for (size_t index = 0; index < count; ++index) {
        routes[index] = &model->interfaces.data[index];
    }
    qsort(routes, count, sizeof(*routes), compare_interfaces);

    const Interface *previous = NULL;
    for (size_t index = 0; index < count; ++index) {
        const Interface *entry = routes[index];
        if (!previous || strcmp(previous->tx, entry->tx) != 0 ||
                strcmp(previous->rx, entry->rx) != 0) {
            GraphEdge edge = {
                .from = rv_fmt("system:%s", entry->tx),
                .to = rv_fmt("system:%s", entry->rx),
                .kind = EDGE_INTERFACE,
            };
            RV_PUSH(graph.edges, edge);
        }
        GraphEdge *edge = &graph.edges.data[graph.edges.len - 1];
        GraphInformation information = {
            .meaning = entry->meaning,
            .note = entry->note,
        };
        RV_PUSH(edge->information, information);
        previous = entry;
    }
    rv_free(routes);
    return graph;
}
