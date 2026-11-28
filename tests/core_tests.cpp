#include "graph.h"
#include "input.h"
#include <iostream>
#include <stdexcept>

namespace {
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    using namespace reqviz;
    try {
        Model model;
        Subsystem a; a.code="alpha"; a.name="ALPHA"; a.meaning="source"; model.subsystems[a.code]=a;
        Subsystem b; b.code="beta"; b.name="BETA"; b.meaning="sink"; model.subsystems[b.code]=b;
        FunctionModule f; f.code="control"; f.name="Control"; model.functions[f.code]=f;
        Variable v; v.id=1; v.name="signal"; v.dtype="double"; model.variables[v.name]=v;
        Parameter p; p.id=1; p.name="ceiling"; p.dtype="double"; model.parameters[p.id]=p; model.parameter_names[p.name]=p.id;
        Requirement r; r.id=1; r.name="Bound"; r.mod=f.code; r.expr="signal<=ceiling";
        Diagnostics diagnostics;
        r.references=ReferenceScanner::scan(r.expr,model,{"example.csv",2,2,6},diagnostics);
        check(!diagnostics.has_errors(),"reference scan");
        check(r.references.variables.count(v.name)==1 && r.references.parameters.count(p.id)==1,"named references");
        model.requirements[r.id]=r;

        Interface i; i.id=1; i.tx=a.code; i.rx=b.code; i.var=v.name; i.meaning="signal";
        model.interfaces[i.id]=i;
        auto second=i; second.id=2; model.interfaces[second.id]=second;
        std::vector<Graph> graphs;
        graphs.push_back(build_system_graph(model));
        append_requirement_graphs(model, graphs);
        check(graphs.size()==2,"graph count");
        check(graphs[0].nodes.size()==2 && graphs[0].edges.size()==1,"route aggregation");
        check(graphs[0].edges[0].information.size()==2,"retain interface records");
        check(graphs[1].nodes.size()==3 && graphs[1].edges.size()==2,"requirement graph");
        check(graphs[1].edges[0].from=="parameter:1" && graphs[1].edges[0].to=="requirement:1" &&
              graphs[1].edges[1].from=="variable:1" && graphs[1].edges[1].to=="requirement:1","edge direction");
        std::cout<<"Core tests passed: named references, interface aggregation, requirement edge direction.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
