#include "reqviz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check(bool condition, const char *message)
{
    if (!condition) {
        fprintf(stderr, "%s\n", message);
        exit(EXIT_FAILURE);
    }
}

int main(void)
{
    if (atexit(rv_cleanup) != 0) return EXIT_FAILURE;
    Model model = {0};
    const Subsystem a = {.code="alpha", .name="ALPHA", .meaning="source"};
    const Subsystem b = {.code="beta", .name="BETA", .meaning="sink"};
    const FunctionModule f = {.code="control", .name="Control"};
    const Variable v = {.id=1, .name="signal", .dtype="double"};
    const Parameter p = {.id=1, .name="ceiling", .dtype="double"};
    RV_PUSH(model.subsystems, a);
    RV_PUSH(model.subsystems, b);
    RV_PUSH(model.functions, f);
    RV_PUSH(model.variables, v);
    RV_PUSH(model.parameters, p);
    rv_sort_model(&model);

    Requirement r = {.id=1, .name="Bound", .mod=f.code, .expr="signal<=ceiling"};
    Diagnostics diagnostics = {0};
    r.references = rv_scan(r.expr, &model, (SourceLocation){"example.csv", 2, 2, 6}, &diagnostics);
    check(!diagnostics.len, "reference scan");
    check(rv_has_str(&r.references.variables, v.name) &&
          r.references.parameters.len == 1 && r.references.parameters.data[0] == p.id,
          "named references");
    RV_PUSH(model.requirements, r);

    Interface first = {.id=1, .tx=a.code, .rx=b.code, .var=v.name, .meaning="signal"};
    RV_PUSH(model.interfaces, first);
    first.id = 2;
    RV_PUSH(model.interfaces, first);
    GraphVec graphs = {0};
    const Graph overview = rv_build_system_graph(&model);
    RV_PUSH(graphs, overview);
    rv_append_requirement_graphs(&model, &graphs);
    check(graphs.len == 2, "graph count");
    check(graphs.data[0].nodes.len == 2 && graphs.data[0].edges.len == 1, "route aggregation");
    check(graphs.data[0].edges.data[0].information.len == 2, "retain interface records");
    const Graph *requirements = &graphs.data[1];
    check(requirements->nodes.len == 3 && requirements->edges.len == 2, "requirement graph");
    check(strcmp(requirements->edges.data[0].from, "parameter:1") == 0 &&
          strcmp(requirements->edges.data[0].to, "requirement:1") == 0 &&
          strcmp(requirements->edges.data[1].from, "variable:1") == 0 &&
          strcmp(requirements->edges.data[1].to, "requirement:1") == 0, "edge direction");
    puts("Core tests passed: named references, interface aggregation, requirement edge direction.");
    return 0;
}
