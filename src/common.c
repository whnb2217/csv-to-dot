#include "reqviz.h"

#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef union Block Block;
union Block {
    max_align_t alignment;
    struct { Block *previous, *next; } links;
};

static Block *blocks;

static void out_of_memory(void)
{
    fputs("[MEM001] 内存不足或超过支持的输入大小\n", stderr);
    exit(EXIT_FAILURE);
}

void *rv_alloc(size_t size)
{
    if (size > SIZE_MAX - sizeof(Block)) out_of_memory();
    Block *block = calloc(1, sizeof(Block) + (size ? size : 1));
    if (!block) out_of_memory();
    block->links.previous = NULL;
    block->links.next = blocks;
    if (blocks) blocks->links.previous = block;
    blocks = block;
    return block + 1;
}

void *rv_resize(void *pointer, size_t size)
{
    if (!pointer) return rv_alloc(size);
    if (size > SIZE_MAX - sizeof(Block)) out_of_memory();
    Block *block = (Block *)pointer - 1;
    Block *previous = block->links.previous;
    Block *next = block->links.next;
    block = realloc(block, sizeof(Block) + (size ? size : 1));
    if (!block) out_of_memory();
    if (previous) previous->links.next = block;
    else blocks = block;
    if (next) next->links.previous = block;
    return block + 1;
}

void rv_free(void *pointer)
{
    if (!pointer) return;
    Block *block = (Block *)pointer - 1;
    if (block->links.previous) block->links.previous->links.next = block->links.next;
    else blocks = block->links.next;
    if (block->links.next) block->links.next->links.previous = block->links.previous;
    free(block);
}

void rv_cleanup(void)
{
    while (blocks) rv_free(blocks + 1);
}

void *rv_grow(void *pointer, size_t *capacity, size_t element_size)
{
    if (*capacity > SIZE_MAX / 2) out_of_memory();
    const size_t next = *capacity ? *capacity * 2 : 8;
    if (next > SIZE_MAX / element_size) out_of_memory();
    *capacity = next;
    return rv_resize(pointer, next * element_size);
}

const char *rv_text(const char *text)
{
    return text ? text : "";
}

char *rv_ndup(const char *text, size_t size)
{
    if (size == SIZE_MAX) out_of_memory();
    char *copy = rv_alloc(size + 1);
    if (size) memcpy(copy, text, size);
    return copy;
}

char *rv_dup(const char *text)
{
    return rv_ndup(rv_text(text), strlen(rv_text(text)));
}

static char *vformat(const char *format, va_list arguments)
{
    va_list copy;
    va_copy(copy, arguments);
    const int length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (length < 0) return rv_dup("文本格式化失败");
    char *result = rv_alloc((size_t)length + 1);
    (void)vsnprintf(result, (size_t)length + 1, format, arguments);
    return result;
}

char *rv_fmt(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    char *result = vformat(format, arguments);
    va_end(arguments);
    return result;
}

char *rv_trim(const char *text)
{
    text = rv_text(text);
    text += strspn(text, " \t\r\n");
    size_t length = strlen(text);
    while (length && strchr(" \t\r\n", text[length - 1])) --length;
    return rv_ndup(text, length);
}

bool rv_positive(const char *text, int *result)
{
    text = rv_text(text);
    text += strspn(text, " \t\r\n");
    int value = 0;
    while (*text >= '0' && *text <= '9') {
        const int digit = *text++ - '0';
        if (value > (INT_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    if (!value || text[strspn(text, " \t\r\n")]) return false;
    *result = value;
    return true;
}

void rv_appendn(String *text, const char *suffix, size_t size)
{
    if (!size) return;
    if (size > SIZE_MAX - text->len - 1) out_of_memory();
    const size_t needed = text->len + size + 1;
    if (text->cap < needed) {
        size_t capacity = text->cap ? text->cap : 64;
        while (capacity < needed && capacity <= SIZE_MAX / 2) capacity *= 2;
        text->cap = capacity < needed ? needed : capacity;
        text->data = rv_resize(text->data, text->cap);
    }
    memcpy(text->data + text->len, suffix, size);
    text->len += size;
    text->data[text->len] = '\0';
}

void rv_append(String *text, const char *suffix)
{
    if (suffix) rv_appendn(text, suffix, strlen(suffix));
}

void rv_char(String *text, char suffix)
{
    rv_appendn(text, &suffix, 1);
}

const char *rv_string(const String *text)
{
    return rv_text(text->data);
}

static size_t string_position(const StrVec *values, const char *value)
{
    size_t first = 0, last = values->len;
    while (first < last) {
        const size_t middle = first + (last - first) / 2;
        if (strcmp(values->data[middle], value) < 0) first = middle + 1;
        else last = middle;
    }
    return first;
}

static size_t int_position(const IntVec *values, int value)
{
    size_t first = 0, last = values->len;
    while (first < last) {
        const size_t middle = first + (last - first) / 2;
        if (values->data[middle] < value) first = middle + 1;
        else last = middle;
    }
    return first;
}

bool rv_has_str(const StrVec *values, const char *value)
{
    const size_t i = string_position(values, value);
    return i < values->len && strcmp(values->data[i], value) == 0;
}

bool rv_add_str(StrVec *values, const char *value)
{
    const size_t i = string_position(values, value);
    const size_t previous = values->len;
    if (i < previous && strcmp(values->data[i], value) == 0) return false;
    RV_PUSH(*values, value);
    if (i < previous) memmove(values->data + i + 1, values->data + i,
                              (previous - i) * sizeof *values->data);
    values->data[i] = value;
    return true;
}

void rv_add_int(IntVec *values, int value)
{
    const size_t i = int_position(values, value);
    const size_t previous = values->len;
    if (i < previous && values->data[i] == value) return;
    RV_PUSH(*values, value);
    if (i < previous) memmove(values->data + i + 1, values->data + i,
                              (previous - i) * sizeof *values->data);
    values->data[i] = value;
}

void rv_diag(Diagnostics *diagnostics, const char *code, SourceLocation location,
             const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    const Diagnostic entry = {code, location, vformat(format, arguments)};
    va_end(arguments);
    RV_PUSH(*diagnostics, entry);
}

SourceLocation rv_field(const SourceRecord *record, const char *field)
{
    SourceLocation location = record->source;
    for (size_t i = 0; i < record->fields.len; ++i) {
        const FieldLocation *entry = &record->fields.data[i];
        if (strcmp(entry->name, field) == 0) {
            location.line = entry->line;
            location.column = entry->column;
            break;
        }
    }
    return location;
}

#define RV_COMPARE_TEXT(Function, Type, Key) \
static int Function(const void *left, const void *right) \
{ return strcmp(((const Type *)left)->Key, ((const Type *)right)->Key); }
#define RV_COMPARE_ID(Function, Type) \
static int Function(const void *left, const void *right) \
{ \
    const int a = ((const Type *)left)->id, b = ((const Type *)right)->id; \
    return (a > b) - (a < b); \
}
RV_COMPARE_TEXT(compare_subsystems, Subsystem, code)
RV_COMPARE_TEXT(compare_functions, FunctionModule, code)
RV_COMPARE_TEXT(compare_variables, Variable, name)
RV_COMPARE_ID(compare_parameters, Parameter)
RV_COMPARE_ID(compare_interfaces, Interface)
RV_COMPARE_ID(compare_requirements, Requirement)
#undef RV_COMPARE_TEXT
#undef RV_COMPARE_ID

static int compare_parameter_names(const void *left, const void *right)
{
    const Parameter *const *a = left, *const *b = right;
    return strcmp((*a)->name, (*b)->name);
}

void rv_sort_model(Model *model)
{
    if (model->subsystems.len > 1) qsort(model->subsystems.data, model->subsystems.len, sizeof(Subsystem), compare_subsystems);
    if (model->functions.len > 1) qsort(model->functions.data, model->functions.len, sizeof(FunctionModule), compare_functions);
    if (model->variables.len > 1) qsort(model->variables.data, model->variables.len, sizeof(Variable), compare_variables);
    if (model->parameters.len > 1) qsort(model->parameters.data, model->parameters.len, sizeof(Parameter), compare_parameters);
    if (model->interfaces.len > 1) qsort(model->interfaces.data, model->interfaces.len, sizeof(Interface), compare_interfaces);
    if (model->requirements.len > 1) qsort(model->requirements.data, model->requirements.len, sizeof(Requirement), compare_requirements);
    model->parameters_by_name.len = 0;
    for (size_t i = 0; i < model->parameters.len; ++i)
        RV_PUSH(model->parameters_by_name, &model->parameters.data[i]);
    if (model->parameters_by_name.len > 1)
        qsort(model->parameters_by_name.data, model->parameters_by_name.len,
              sizeof *model->parameters_by_name.data, compare_parameter_names);
}

#define RV_MODEL_LOOKUP(Function, Type, Member, Key, KeyType, Compare) \
const Type *Function(const Model *model, KeyType key) \
{ \
    size_t first = 0, last = model->Member.len; \
    while (first < last) { \
        const size_t middle = first + (last - first) / 2; \
        const Type *entry = &model->Member.data[middle]; \
        const int order = Compare(entry->Key, key); \
        if (order == 0) return entry; \
        if (order < 0) first = middle + 1; \
        else last = middle; \
    } \
    return NULL; \
}
static int compare_int(int a, int b) { return (a > b) - (a < b); }
RV_MODEL_LOOKUP(rv_subsystem, Subsystem, subsystems, code, const char *, strcmp)
RV_MODEL_LOOKUP(rv_function, FunctionModule, functions, code, const char *, strcmp)
RV_MODEL_LOOKUP(rv_variable, Variable, variables, name, const char *, strcmp)
RV_MODEL_LOOKUP(rv_parameter, Parameter, parameters, id, int, compare_int)
RV_MODEL_LOOKUP(rv_requirement, Requirement, requirements, id, int, compare_int)
#undef RV_MODEL_LOOKUP

const Parameter *rv_parameter_name(const Model *model, const char *name)
{
    size_t first = 0, last = model->parameters_by_name.len;
    while (first < last) {
        const size_t middle = first + (last - first) / 2;
        const Parameter *parameter = model->parameters_by_name.data[middle];
        const int order = strcmp(parameter->name, name);
        if (order == 0) return parameter;
        if (order < 0) first = middle + 1;
        else last = middle;
    }
    return NULL;
}

static size_t node_position(const Graph *graph, const char *id)
{
    size_t first = 0, last = graph->nodes.len;
    while (first < last) {
        const size_t middle = first + (last - first) / 2;
        if (strcmp(graph->nodes.data[middle].id, id) < 0) first = middle + 1;
        else last = middle;
    }
    return first;
}

bool rv_has_node(const Graph *graph, const char *id)
{
    const size_t i = node_position(graph, id);
    return i < graph->nodes.len && strcmp(graph->nodes.data[i].id, id) == 0;
}

void rv_put_node(Graph *graph, GraphNode node)
{
    const size_t i = node_position(graph, node.id);
    const size_t previous = graph->nodes.len;
    if (i == previous || strcmp(graph->nodes.data[i].id, node.id) != 0) {
        RV_PUSH(graph->nodes, node);
        if (i < previous) memmove(graph->nodes.data + i + 1, graph->nodes.data + i,
                                  (previous - i) * sizeof *graph->nodes.data);
    }
    graph->nodes.data[i] = node;
}

void rv_put_group(Graph *graph, GraphGroup group)
{
    size_t i = 0;
    const size_t previous = graph->groups.len;
    while (i < previous && strcmp(graph->groups.data[i].code, group.code) < 0) ++i;
    if (i == previous || strcmp(graph->groups.data[i].code, group.code) != 0) {
        RV_PUSH(graph->groups, group);
        if (i < previous) memmove(graph->groups.data + i + 1, graph->groups.data + i,
                                  (previous - i) * sizeof *graph->groups.data);
    }
    graph->groups.data[i] = group;
}
