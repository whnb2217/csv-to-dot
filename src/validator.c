#include "reqviz.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    size_t index;
    size_t next_reference;
} CycleFrame;

static void required(Diagnostics *diagnostics, const SourceRecord *record,
                     const char *field, const char *value)
{
    value = rv_text(value);
    if (value[strspn(value, " \t\r\n")] == '\0') {
        rv_diag(diagnostics, "VAL008", rv_field(record, field), "%s不能为空", field);
    }
}

static void check_quantity(Diagnostics *diagnostics, const SourceRecord *record,
                           const char *name_field, const char *name, const char *meaning,
                           const char *dtype, const char *shape)
{
    name = rv_text(name);
    dtype = rv_text(dtype);
    shape = rv_text(shape);
    if (!rv_identifier(name) || rv_reserved(name)) {
        rv_diag(diagnostics, "VAL008", rv_field(record, name_field),
                "名称必须是非保留 ASCII 标识符：%s", name);
    }
    required(diagnostics, record, "中文含义", meaning);
    if (strcmp(dtype, "double") != 0 && strcmp(dtype, "float") != 0 &&
        strcmp(dtype, "int") != 0 && strcmp(dtype, "bool") != 0) {
        rv_diag(diagnostics, "VAL010", rv_field(record, "数据类型"),
                "不支持的数据类型：%s", dtype);
    }
    int count = 0;
    if (*shape != '\0' && !rv_positive(shape, &count)) {
        rv_diag(diagnostics, "VAL009", rv_field(record, "数组形状"),
                "形状须为空（标量）或正整数（向量）；本版不支持多维数组");
    }
}

static void report_cycle(const Model *model, Diagnostics *diagnostics,
                         const CycleFrame *stack, size_t depth, size_t dependency)
{
    size_t start = 0;
    while (stack[start].index != dependency) {
        ++start;
    }

    String chain = {0};
    for (size_t i = start; i < depth; ++i) {
        char *segment = rv_fmt("R%d -> ", model->requirements.data[stack[i].index].id);
        rv_append(&chain, segment);
        rv_free(segment);
    }
    const Requirement *requirement = &model->requirements.data[stack[depth - 1].index];
    rv_diag(diagnostics, "VAL005", rv_field(&requirement->record, "表达式"),
            "循环需求依赖：%sR%d", rv_string(&chain), model->requirements.data[dependency].id);
    rv_free(chain.data);
}

static void check_cycles(const Model *model, Diagnostics *diagnostics)
{
    const size_t count = model->requirements.len;
    if (count == 0) {
        return;
    }

    enum { UNVISITED = 0, VISITING, VISITED };
    unsigned char *state = rv_alloc(count * sizeof *state);
    CycleFrame *stack = rv_alloc(count * sizeof *stack);

    for (size_t root = 0; root < count; ++root) {
        if (state[root] != UNVISITED) {
            continue;
        }
        state[root] = VISITING;
        stack[0] = (CycleFrame){root, 0};
        size_t depth = 1;
        while (depth != 0) {
            CycleFrame *frame = &stack[depth - 1];
            const Requirement *requirement = &model->requirements.data[frame->index];
            const IntVec *references = &requirement->references.requirements;
            if (frame->next_reference == references->len) {
                state[frame->index] = VISITED;
                --depth;
                continue;
            }
            const int id = references->data[frame->next_reference++];
            const Requirement *dependency = rv_requirement(model, id);
            if (dependency == NULL || dependency == requirement) {
                continue;
            }
            size_t index = (size_t)(dependency - model->requirements.data);
            if (state[index] == UNVISITED) {
                state[index] = VISITING;
                stack[depth++] = (CycleFrame){index, 0};
            } else if (state[index] == VISITING) {
                report_cycle(model, diagnostics, stack, depth, index);
            }
        }
    }
    rv_free(stack);
    rv_free(state);
}

static void check_dictionary_labels(const Model *model, Diagnostics *diagnostics)
{
    for (size_t i = 0; i < model->subsystems.len; ++i) {
        const Subsystem *subsystem = &model->subsystems.data[i];
        if (*rv_text(subsystem->code) == '\0' || *rv_text(subsystem->name) == '\0' ||
            *rv_text(subsystem->meaning) == '\0') {
            rv_diag(diagnostics, "SPEC005", subsystem->record.source, "设备编码、名称和含义不能为空");
        }
    }
    for (size_t i = 0; i < model->functions.len; ++i) {
        const FunctionModule *function = &model->functions.data[i];
        if (*rv_text(function->code) == '\0' || *rv_text(function->name) == '\0') {
            rv_diag(diagnostics, "SPEC005", function->record.source, "功能编码和名称不能为空");
        }
    }
}

static int input_order(const void *left, const void *right)
{
    const Requirement *a = *(const Requirement *const *)left;
    const Requirement *b = *(const Requirement *const *)right;
    const SourceLocation loc_a = a->record.source;
    const SourceLocation loc_b = b->record.source;
    const int file_order = strcmp(rv_text(loc_a.file), rv_text(loc_b.file));
    if (file_order != 0) {
        return file_order;
    }
    if (loc_a.record != loc_b.record) {
        return loc_a.record < loc_b.record ? -1 : 1;
    }
    return (a->id > b->id) - (a->id < b->id);
}

static void check_requirement_titles(const Model *model, Diagnostics *diagnostics)
{
    const size_t count = model->requirements.len;
    if (count < 2) {
        return;
    }

    const Requirement **ordered = rv_alloc(count * sizeof *ordered);
    for (size_t i = 0; i < count; ++i) {
        ordered[i] = &model->requirements.data[i];
    }
    qsort(ordered, count, sizeof *ordered, input_order);

    StrVec names = {0};
    for (size_t i = 0; i < count; ++i) {
        const Requirement *requirement = ordered[i];
        if (!rv_add_str(&names, rv_text(requirement->name))) {
            rv_diag(diagnostics, "DATA006", rv_field(&requirement->record, "需求名称"), "重复定义：需求名称");
        }
    }
    rv_free(names.data);
    rv_free(ordered);
}

void rv_validate(const Model *model, Diagnostics *diagnostics)
{
    check_dictionary_labels(model, diagnostics);
    check_requirement_titles(model, diagnostics);
    for (size_t i = 0; i < model->variables.len; ++i) {
        const Variable *variable = &model->variables.data[i];
        check_quantity(diagnostics, &variable->record, "变量名称", variable->name,
                       variable->meaning, variable->dtype, variable->arr);
    }
    for (size_t i = 0; i < model->parameters.len; ++i) {
        const Parameter *parameter = &model->parameters.data[i];
        check_quantity(diagnostics, &parameter->record, "参数名称", parameter->name,
                       parameter->meaning, parameter->dtype, parameter->arr);
        if (rv_variable(model, rv_text(parameter->name)) != NULL) {
            rv_diag(diagnostics, "VAL012", rv_field(&parameter->record, "参数名称"),
                    "变量和参数不能重名：%s", rv_text(parameter->name));
        }
    }
    for (size_t i = 0; i < model->interfaces.len; ++i) {
        const Interface *interface = &model->interfaces.data[i];
        if (rv_subsystem(model, rv_text(interface->tx)) == NULL) {
            rv_diag(diagnostics, "VAL001", rv_field(&interface->record, "发送方"),
                    "发送方未在设备字典定义：%s", rv_text(interface->tx));
        }
        if (rv_subsystem(model, rv_text(interface->rx)) == NULL) {
            rv_diag(diagnostics, "VAL001", rv_field(&interface->record, "接收方"),
                    "接收方未在设备字典定义：%s", rv_text(interface->rx));
        }
        required(diagnostics, &interface->record, "变量含义", interface->meaning);
        if (rv_variable(model, rv_text(interface->var)) == NULL) {
            rv_diag(diagnostics, "VAL003", rv_field(&interface->record, "变量名称"),
                    "接口变量未定义：%s", rv_text(interface->var));
        }
    }
    for (size_t i = 0; i < model->requirements.len; ++i) {
        const Requirement *requirement = &model->requirements.data[i];
        const SourceRecord *record = &requirement->record;
        required(diagnostics, record, "需求名称", requirement->name);
        required(diagnostics, record, "需求解释", requirement->text);
        required(diagnostics, record, "表达式", requirement->expr);
        if (rv_function(model, rv_text(requirement->mod)) == NULL) {
            rv_diag(diagnostics, "VAL002", rv_field(record, "功能编号"),
                    "功能编号未定义：%s", rv_text(requirement->mod));
        }
        if (*rv_text(requirement->sys) != '\0' && rv_subsystem(model, requirement->sys) == NULL) {
            rv_diag(diagnostics, "VAL002", rv_field(record, "sys"),
                    "子系统归属未定义：%s", requirement->sys);
        }
        for (size_t j = 0; j < requirement->references.requirements.len; ++j) {
            const int id = requirement->references.requirements.data[j];
            if (rv_requirement(model, id) == NULL) {
                rv_diag(diagnostics, "VAL003", rv_field(record, "表达式"), "引用需求不存在：R%d", id);
            } else if (id == requirement->id) {
                rv_diag(diagnostics, "VAL004", rv_field(record, "表达式"), "需求不能引用自身");
            }
        }
    }
    check_cycles(model, diagnostics);
}
