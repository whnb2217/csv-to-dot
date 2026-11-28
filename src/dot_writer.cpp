#include "dot_writer.h"
#include "input.h"
#include <sstream>

namespace reqviz {
namespace {
std::string quoted(const std::string& text) {
    std::string out="\"";
    for (char c:text) {
        if (c=='\\' || c=='"') { out+='\\'; out+=c; }
        else if (c=='\n') out+="\\n";
        else if (c!='\r') out+=c;
    }
    return out+'"';
}
std::string html(const std::string& text, std::size_t width) {
    std::string out;
    std::size_t column=0;
    for (std::size_t i=0; i<text.size();) {
        const auto c=static_cast<unsigned char>(text[i]);
        if (c=='\r') { ++i; continue; }
        if (c=='\n') { out+="<BR ALIGN=\"LEFT\"/>"; column=0; ++i; continue; }
        std::size_t bytes=c<0x80?1:((c&0xE0U)==0xC0U?2:((c&0xF0U)==0xE0U?3:4));
        std::size_t cells=c<0x80?1:2;
        // Keep ordinary ASCII words/identifiers together instead of splitting BASIC_OK, etc.
        const auto word=[](unsigned char ch) {
            return (ch>='a' && ch<='z') || (ch>='A' && ch<='Z') ||
                   (ch>='0' && ch<='9') || ch=='_';
        };
        if (word(c)) {
            while (i+bytes<text.size() && word(static_cast<unsigned char>(text[i+bytes]))) ++bytes;
            cells=bytes;
        }
        if (column!=0 && column+cells>width) { out+="<BR ALIGN=\"LEFT\"/>"; column=0; }
        if (c=='&') out+="&amp;";
        else if (c=='<') out+="&lt;";
        else if (c=='>') out+="&gt;";
        else if (c=='"') out+="&quot;";
        else out+=text.substr(i,bytes);
        i+=bytes; column+=cells;
    }
    return out;
}
void row(std::ostream& out, const std::string& text, const std::string& background,
         int size, std::size_t width, bool bold=false) {
    if (text.empty()) return;
    out<<"<TR><TD ALIGN=\"LEFT\" BGCOLOR=\""<<background<<"\"><FONT POINT-SIZE=\""<<size<<"\">";
    if (bold) out<<"<B>";
    out<<html(text,width);
    if (bold) out<<"</B>";
    out<<"</FONT></TD></TR>";
}
void node(std::ostream& out, const GraphNode& n) {
    const bool requirement=n.kind==NodeKind::requirement;
    const std::string fill=requirement?"#EDF5FC":(n.kind==NodeKind::parameter?"#FFF5D9":"#EDF8F0");
    const std::string border=requirement?"#39769F":(n.kind==NodeKind::parameter?"#B59540":"#62967A");
    const std::size_t width=requirement?84:40;
    out<<"  "<<quoted(n.id)<<" [id="<<quoted(n.id)<<", color="<<quoted(border);
    if (n.context) out<<", style=\"rounded,dashed\"";
    out<<", label=<<TABLE BORDER=\"0\" CELLBORDER=\"0\" CELLSPACING=\"0\" CELLPADDING=\"5\">";
    std::string title=n.name;
    if (!n.default_value.empty()) title+=" ("+n.default_value+")";
    row(out,title,fill,14,width,true);
    row(out,n.meaning,"white",12,width);
    row(out,n.expression,"white",11,width);
    row(out,n.note,"#F8FAFC",10,width);
    out<<"</TABLE>>];\n";
}
void header(std::ostream& out, const Graph& graph) {
    out<<"digraph "<<quoted(graph.id)<<" {\n"
       <<"  graph [charset=\"UTF-8\", fontname=\"Microsoft YaHei\", fontsize=22, labelloc=t, label="
       <<quoted(graph.title)<<", rankdir=LR, newrank=true, compound=true, bgcolor=white, "
       <<"pad=0.3, nodesep=0.3, ranksep=1.2, splines=polyline, outputorder=edgesfirst];\n"
       <<"  node [fontname=\"Microsoft YaHei\", shape=box, style=\"rounded,filled\", fillcolor=white, margin=0.08];\n"
       <<"  edge [fontname=\"Microsoft YaHei\", fontsize=12, arrowsize=0.75, penwidth=1.1];\n";
}
void rank(std::ostream& out, const Graph& graph, NodeKind kind, const std::string& anchor) {
    out<<"  "<<quoted(anchor)<<" [shape=point, width=0, height=0, style=invis];\n";
    out<<"  {rank=same; "<<quoted(anchor);
    for (const auto& entry:graph.nodes) if (entry.second.kind==kind) out<<"; "<<quoted(entry.first);
    out<<";}\n";
}
std::string serialize(const Graph& graph) {
    std::ostringstream out;
    header(out,graph);
    if (graph.overview) {
        for (const auto& entry:graph.nodes) node(out,entry.second);
    } else {
        for (const auto& kind:{NodeKind::parameter,NodeKind::variable}) {
            const std::string label=kind==NodeKind::parameter?"参数":"变量";
            out<<"  subgraph "<<quoted("cluster:"+label)<<" {label="<<quoted(label)
               <<"; color=\"#CBD5E1\"; style=rounded;\n";
            for (const auto& entry:graph.nodes) if (entry.second.kind==kind) node(out,entry.second);
            out<<"  }\n";
        }
        for (const auto& group:graph.groups) {
            out<<"  subgraph "<<quoted("cluster:module:"+group.first)<<" {label="<<quoted(group.second.name)
               <<"; color=\"#BDD1E1\"; style=rounded; fontsize=18;\n";
            for (const auto& entry:graph.nodes)
                if (entry.second.kind==NodeKind::requirement && entry.second.group==group.first) node(out,entry.second);
            out<<"  }\n";
        }
        for (const auto& entry:graph.nodes) if (entry.second.context) node(out,entry.second);
        rank(out,graph,NodeKind::parameter,"layout:parameters");
        rank(out,graph,NodeKind::requirement,"layout:requirements");
        rank(out,graph,NodeKind::variable,"layout:variables");
        out<<"  \"layout:parameters\" -> \"layout:requirements\" -> \"layout:variables\" [style=invis, weight=100];\n";
    }
    for (const auto& edge:graph.edges) {
        out<<"  "<<quoted(edge.from)<<" -> "<<quoted(edge.to)<<" [";
        if (edge.kind==EdgeKind::interface_information) {
            std::string label;
            for (const auto& info:edge.information) {
                if (!label.empty()) label+='\n';
                label+=info.meaning;
                if (!info.note.empty()) label+='\n'+info.note;
            }
            out<<"label="<<quoted(label)<<", color=\"#607D8B\"";
        } else {
            out<<"constraint=false, color="<<quoted(edge.kind==EdgeKind::parameter_reference?"#B59540":
                (edge.condition?"#B48663":"#62967A"));
            if (edge.condition || edge.kind==EdgeKind::requirement_dependency) out<<", style=dashed";
        }
        out<<"];\n";
    }
    out<<"}\n";
    return out.str();
}
}  // namespace
std::vector<Path> DotWriter::write_all(const std::vector<Graph>& graphs,
        const Path& directory, Diagnostics& diagnostics) {
    std::vector<Path> files;
    std::string error;
    if (!create_directories(directory,error)) {
        diagnostics.add("DOT001",{directory.u8string(),0,0,0},"不能创建输出目录："+error);
        return files;
    }
    for (const auto& graph:graphs) {
        const auto path=directory/(graph.id+".dot");
        if (write_binary(path,serialize(graph))!=FileStatus::ok)
            diagnostics.add("DOT002",{path.u8string(),0,0,0},"不能完整写入 DOT");
        else files.push_back(path);
    }
    return files;
}
}  // namespace reqviz
