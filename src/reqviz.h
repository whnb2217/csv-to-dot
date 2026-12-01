#ifndef REQVIZ_H
#define REQVIZ_H

#include <stdbool.h>
#include <stddef.h>

#define RV_VECTOR(Name, Type) typedef struct { Type *data; size_t len, cap; } Name
#define RV_PUSH(vec, value) do { \
    if ((vec).len == (vec).cap) \
        (vec).data = rv_grow((vec).data, &(vec).cap, sizeof *(vec).data); \
    (vec).data[(vec).len++] = (value); \
} while (0)

RV_VECTOR(StrVec, const char *);
RV_VECTOR(IntVec, int);
typedef struct { char *data; size_t len, cap; } String;
typedef struct { const char *file; size_t line, record, column; } SourceLocation;
typedef struct { const char *name; size_t line, column; } FieldLocation;
RV_VECTOR(FieldVec, FieldLocation);
typedef struct { SourceLocation source; FieldVec fields; } SourceRecord;
typedef struct { const char *code; SourceLocation location; const char *message; } Diagnostic;
RV_VECTOR(Diagnostics, Diagnostic);

typedef struct { SourceRecord record; const char *code, *name, *meaning; } Subsystem;
typedef struct { SourceRecord record; const char *code, *name; } FunctionModule;
typedef struct {
    SourceRecord record;
    int id;
    const char *name, *meaning, *arr, *dtype, *note;
} Variable;
typedef struct {
    SourceRecord record;
    int id;
    const char *name, *meaning, *arr, *dtype, *def, *note;
} Parameter;
typedef struct {
    SourceRecord record;
    int id;
    const char *tx, *rx, *var, *meaning, *note;
} Interface;
typedef struct {
    StrVec variables, condition_variables;
    IntVec parameters, requirements;
} RequirementReferences;
typedef struct {
    SourceRecord record;
    int id;
    const char *sys, *name, *mod, *expr, *text, *note;
    RequirementReferences references;
} Requirement;
RV_VECTOR(SubsystemVec, Subsystem);
RV_VECTOR(FunctionVec, FunctionModule);
RV_VECTOR(VariableVec, Variable);
RV_VECTOR(ParameterVec, Parameter);
RV_VECTOR(ParameterIndex, const Parameter *);
RV_VECTOR(InterfaceVec, Interface);
RV_VECTOR(RequirementVec, Requirement);
typedef struct {
    SubsystemVec subsystems;
    FunctionVec functions;
    VariableVec variables;
    ParameterVec parameters;
    ParameterIndex parameters_by_name;
    InterfaceVec interfaces;
    RequirementVec requirements;
    const char *spec_path;
} Model;

typedef enum { NODE_SUBSYSTEM, NODE_REQUIREMENT, NODE_PARAMETER, NODE_VARIABLE } NodeKind;
typedef enum { EDGE_INTERFACE, EDGE_PARAMETER, EDGE_VARIABLE, EDGE_REQUIREMENT } EdgeKind;
typedef struct {
    const char *id;
    NodeKind kind;
    const char *name, *meaning, *expression, *note, *default_value, *group;
    bool context;
} GraphNode;
typedef struct { const char *meaning, *note; } GraphInformation;
RV_VECTOR(InfoVec, GraphInformation);
typedef struct {
    const char *from, *to;
    EdgeKind kind;
    bool condition;
    InfoVec information;
} GraphEdge;
typedef struct { const char *code, *name; } GraphGroup;
RV_VECTOR(NodeVec, GraphNode);
RV_VECTOR(EdgeVec, GraphEdge);
RV_VECTOR(GroupVec, GraphGroup);
typedef struct {
    const char *id, *title;
    bool overview;
    NodeVec nodes;
    GroupVec groups;
    EdgeVec edges;
} Graph;
RV_VECTOR(GraphVec, Graph);

/* All allocated data belongs to this CLI invocation. Individual buffers may
   be released early; rv_cleanup releases any remaining buffers on exit. */
void *rv_alloc(size_t size);
void *rv_resize(void *pointer, size_t size);
void *rv_grow(void *pointer, size_t *capacity, size_t element_size);
void rv_free(void *pointer);
void rv_cleanup(void);
const char *rv_text(const char *text);
char *rv_dup(const char *text);
char *rv_ndup(const char *text, size_t size);
char *rv_fmt(const char *format, ...);
char *rv_trim(const char *text);
bool rv_positive(const char *text, int *result);
void rv_append(String *text, const char *suffix);
void rv_appendn(String *text, const char *suffix, size_t size);
void rv_char(String *text, char suffix);
const char *rv_string(const String *text);
bool rv_add_str(StrVec *values, const char *value);
void rv_add_int(IntVec *values, int value);
bool rv_has_str(const StrVec *values, const char *value);
void rv_diag(Diagnostics *diagnostics, const char *code, SourceLocation location,
             const char *format, ...);
SourceLocation rv_field(const SourceRecord *record, const char *field);
void rv_sort_model(Model *model);
const Subsystem *rv_subsystem(const Model *model, const char *code);
const FunctionModule *rv_function(const Model *model, const char *code);
const Variable *rv_variable(const Model *model, const char *name);
const Parameter *rv_parameter(const Model *model, int id);
const Parameter *rv_parameter_name(const Model *model, const char *name);
const Requirement *rv_requirement(const Model *model, int id);
void rv_put_node(Graph *graph, GraphNode node);
bool rv_has_node(const Graph *graph, const char *id);
void rv_put_group(Graph *graph, GraphGroup group);

typedef enum { FILE_OK, FILE_OPEN_ERROR, FILE_IO_ERROR } FileStatus;
#ifdef _WIN32
char *rv_utf8_from_wide(const wchar_t *text, const char **error);
#endif
char *rv_join(const char *directory, const char *child);
bool rv_relative(const char *path);
const char *rv_extension(const char *path);
bool rv_list_files(const char *directory, StrVec *files, const char **error);
bool rv_mkdirs(const char *directory, const char **error);
const char *rv_canonical(const char *path, const char **error);
bool rv_path_within(const char *child, const char *parent);
FileStatus rv_read_file(const char *path, char **data, size_t *length);
FileStatus rv_write_file(const char *path, const char *data, size_t length);

bool rv_load(const char *directory, const char *spec, const char *encoding,
             Model *model, Diagnostics *diagnostics);
bool rv_identifier(const char *text);
bool rv_reserved(const char *text);
RequirementReferences rv_scan(const char *expression, const Model *model,
                              SourceLocation source, Diagnostics *diagnostics);
void rv_collect_references(Model *model, Diagnostics *diagnostics);
void rv_validate(const Model *model, Diagnostics *diagnostics);
Graph rv_build_system_graph(const Model *model);
void rv_append_requirement_graphs(const Model *model, GraphVec *graphs);
StrVec rv_write_graphs(const GraphVec *graphs, const char *directory, Diagnostics *diagnostics);

#endif
