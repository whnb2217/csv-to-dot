#include "reqviz.h"

#include <string.h>

static void write_quoted(String *output, const char *text) {
    rv_char(output, '"');
    for (const char *current = rv_text(text); *current; ++current) {
        switch (*current) {
        case '\\':
        case '"':
            rv_char(output, '\\');
            rv_char(output, *current);
            break;
        case '\n':
            rv_append(output, "\\n");
            break;
        case '\r':
            break;
        default:
            rv_char(output, *current);
            break;
        }
    }
    rv_char(output, '"');
}

static bool ascii_word(unsigned char byte) {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
           (byte >= '0' && byte <= '9') || byte == '_';
}

static void write_html(String *output, const char *text, size_t width) {
    size_t column = 0;
    for (size_t index = 0; text[index];) {
        const unsigned char lead = (unsigned char)text[index];
        if (lead == '\r') {
            ++index;
            continue;
        }
        if (lead == '\n') {
            rv_append(output, "<BR ALIGN=\"LEFT\"/>");
            column = 0;
            ++index;
            continue;
        }
        size_t bytes = 1;
        size_t cells = 1;
        /* Keep ordinary ASCII identifiers together when wrapping labels. */
        if (ascii_word(lead)) {
            while (ascii_word((unsigned char)text[index + bytes]))
                ++bytes;
            cells = bytes;
        } else if (lead >= 0x80U) {
            while (((unsigned char)text[index + bytes] & 0xC0U) == 0x80U)
                ++bytes;
            cells = 2;
        }
        if (column != 0 && column + cells > width) {
            rv_append(output, "<BR ALIGN=\"LEFT\"/>");
            column = 0;
        }
        switch (lead) {
        case '&':
            rv_append(output, "&amp;");
            break;
        case '<':
            rv_append(output, "&lt;");
            break;
        case '>':
            rv_append(output, "&gt;");
            break;
        case '"':
            rv_append(output, "&quot;");
            break;
        default:
            rv_appendn(output, text + index, bytes);
            break;
        }
        index += bytes;
        column += cells;
    }
}

static void write_row(String *output, const char *text, const char *background,
                      const char *size, size_t width, bool bold) {
    if (!*rv_text(text)) {
        return;
    }
    rv_append(output, "<TR><TD ALIGN=\"LEFT\" BGCOLOR=\"");
    rv_append(output, background);
    rv_append(output, "\"><FONT POINT-SIZE=\"");
    rv_append(output, size);
    rv_append(output, bold ? "\"><B>" : "\">");
    write_html(output, text, width);
    rv_append(output, bold ? "</B></FONT></TD></TR>" : "</FONT></TD></TR>");
}

static void write_node(String *output, const GraphNode *node) {
    const bool requirement = node->kind == NODE_REQUIREMENT;
    const bool parameter = node->kind == NODE_PARAMETER;
    const char *fill = requirement ? "#EDF5FC" : (parameter ? "#FFF5D9" : "#EDF8F0");
    const char *border = requirement ? "#39769F" : (parameter ? "#B59540" : "#62967A");
    const size_t width = requirement ? 84 : 40;

    rv_append(output, "  ");
    write_quoted(output, node->id);
    rv_append(output, " [id=");
    write_quoted(output, node->id);
    rv_append(output, ", color=");
    write_quoted(output, border);
    if (node->context) {
        rv_append(output, ", style=\"rounded,dashed\"");
    }
    rv_append(output, ", label=<<TABLE BORDER=\"0\" CELLBORDER=\"0\" CELLSPACING=\"0\" CELLPADDING=\"5\">");

    if (*rv_text(node->default_value)) {
        char *title = rv_fmt("%s (%s)", rv_text(node->name), node->default_value);
        write_row(output, title, fill, "14", width, true);
        rv_free(title);
    } else {
        write_row(output, node->name, fill, "14", width, true);
    }
    write_row(output, node->meaning, "white", "12", width, false);
    write_row(output, node->expression, "white", "11", width, false);
    write_row(output, node->note, "#F8FAFC", "10", width, false);
    rv_append(output, "</TABLE>>];\n");
}

static void write_header(String *output, const Graph *graph) {
    rv_append(output, "digraph ");
    write_quoted(output, graph->id);
    rv_append(output, " {\n"
        "  graph [charset=\"UTF-8\", fontname=\"Microsoft YaHei\", fontsize=22, labelloc=t, label=");
    write_quoted(output, graph->title);
    rv_append(output, ", rankdir=LR, newrank=true, compound=true, bgcolor=white, "
        "pad=0.3, nodesep=0.3, ranksep=1.2, splines=polyline, outputorder=edgesfirst];\n"
        "  node [fontname=\"Microsoft YaHei\", shape=box, style=\"rounded,filled\", fillcolor=white, margin=0.08];\n"
        "  edge [fontname=\"Microsoft YaHei\", fontsize=12, arrowsize=0.75, penwidth=1.1];\n");
}

static void write_rank(String *output, const Graph *graph, NodeKind kind, const char *anchor) {
    rv_append(output, "  ");
    write_quoted(output, anchor);
    rv_append(output, " [shape=point, width=0, height=0, style=invis];\n"
        "  {rank=same; ");
    write_quoted(output, anchor);
    for (size_t index = 0; index < graph->nodes.len; ++index) {
        const GraphNode *node = &graph->nodes.data[index];
        if (node->kind == kind) {
            rv_append(output, "; ");
            write_quoted(output, node->id);
        }
    }
    rv_append(output, ";}\n");
}

static void write_reference_cluster(String *output, const Graph *graph, NodeKind kind,
                                    const char *id, const char *label) {
    rv_append(output, "  subgraph ");
    write_quoted(output, id);
    rv_append(output, " {label=");
    write_quoted(output, label);
    rv_append(output, "; color=\"#CBD5E1\"; style=rounded;\n");
    for (size_t index = 0; index < graph->nodes.len; ++index) {
        const GraphNode *node = &graph->nodes.data[index];
        if (node->kind == kind) {
            write_node(output, node);
        }
    }
    rv_append(output, "  }\n");
}

static void write_requirement_layout(String *output, const Graph *graph) {
    write_reference_cluster(output, graph, NODE_PARAMETER, "cluster:参数", "参数");
    write_reference_cluster(output, graph, NODE_VARIABLE, "cluster:变量", "变量");
    for (size_t group_index = 0; group_index < graph->groups.len; ++group_index) {
        const GraphGroup *group = &graph->groups.data[group_index];
        char *cluster_id = rv_fmt("cluster:module:%s", group->code);
        rv_append(output, "  subgraph ");
        write_quoted(output, cluster_id);
        rv_free(cluster_id);
        rv_append(output, " {label=");
        write_quoted(output, group->name);
        rv_append(output, "; color=\"#BDD1E1\"; style=rounded; fontsize=18;\n");
        for (size_t node_index = 0; node_index < graph->nodes.len; ++node_index) {
            const GraphNode *node = &graph->nodes.data[node_index];
            if (node->kind == NODE_REQUIREMENT && strcmp(rv_text(node->group), group->code) == 0) {
                write_node(output, node);
            }
        }
        rv_append(output, "  }\n");
    }
    for (size_t index = 0; index < graph->nodes.len; ++index) {
        const GraphNode *node = &graph->nodes.data[index];
        if (node->context) {
            write_node(output, node);
        }
    }
    write_rank(output, graph, NODE_PARAMETER, "layout:parameters");
    write_rank(output, graph, NODE_REQUIREMENT, "layout:requirements");
    write_rank(output, graph, NODE_VARIABLE, "layout:variables");
    rv_append(output, "  \"layout:parameters\" -> \"layout:requirements\" -> \"layout:variables\" "
        "[style=invis, weight=100];\n");
}

static void write_interface_attributes(String *output, const InfoVec *information) {
    String label = {0};
    for (size_t index = 0; index < information->len; ++index) {
        const GraphInformation *entry = &information->data[index];
        if (label.len != 0) {
            rv_char(&label, '\n');
        }
        rv_append(&label, entry->meaning);
        if (*rv_text(entry->note)) {
            rv_char(&label, '\n');
            rv_append(&label, entry->note);
        }
    }
    rv_append(output, "label=");
    write_quoted(output, rv_string(&label));
    rv_append(output, ", color=\"#607D8B\"");
    rv_free(label.data);
}

static void write_edge(String *output, const GraphEdge *edge) {
    rv_append(output, "  ");
    write_quoted(output, edge->from);
    rv_append(output, " -> ");
    write_quoted(output, edge->to);
    rv_append(output, " [");
    if (edge->kind == EDGE_INTERFACE) {
        write_interface_attributes(output, &edge->information);
    } else {
        rv_append(output, "constraint=false, color=");
        write_quoted(output, edge->kind == EDGE_PARAMETER ? "#B59540" :
            (edge->condition ? "#B48663" : "#62967A"));
        if (edge->condition || edge->kind == EDGE_REQUIREMENT) {
            rv_append(output, ", style=dashed");
        }
    }
    rv_append(output, "];\n");
}

static String serialize(const Graph *graph) {
    String output = {0};
    write_header(&output, graph);
    if (graph->overview) {
        for (size_t index = 0; index < graph->nodes.len; ++index) {
            write_node(&output, &graph->nodes.data[index]);
        }
    } else {
        write_requirement_layout(&output, graph);
    }
    for (size_t index = 0; index < graph->edges.len; ++index) {
        write_edge(&output, &graph->edges.data[index]);
    }
    rv_append(&output, "}\n");
    return output;
}

StrVec rv_write_graphs(const GraphVec *graphs, const char *directory, Diagnostics *diagnostics) {
    StrVec files = {0};
    const char *error = NULL;
    if (!rv_mkdirs(directory, &error)) {
        rv_diag(diagnostics, "DOT001", (SourceLocation){.file = directory},
                "不能创建输出目录：%s", rv_text(error));
        return files;
    }
    for (size_t index = 0; index < graphs->len; ++index) {
        const Graph *graph = &graphs->data[index];
        char *leaf = rv_fmt("%s.dot", graph->id);
        char *path = rv_join(directory, leaf);
        rv_free(leaf);
        String output = serialize(graph);
        if (rv_write_file(path, rv_string(&output), output.len) == FILE_OK) {
            RV_PUSH(files, path);
        } else {
            rv_diag(diagnostics, "DOT002", (SourceLocation){.file = path}, "不能完整写入 DOT");
        }
        rv_free(output.data);
    }
    return files;
}
