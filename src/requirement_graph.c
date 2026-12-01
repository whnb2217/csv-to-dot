#include "reqviz.h"

#include <errno.h>
#include <float.h>
#include <math.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *code;
    size_t start, end;
    size_t ordinal;
} Scope;
RV_VECTOR(ScopeVec, Scope);

static GraphNode requirement_node(const Requirement *requirement, const char *id)
{
    return (GraphNode){
        .id = id,
        .kind = NODE_REQUIREMENT,
        .name = requirement->name,
        .meaning = requirement->text,
        .expression = requirement->expr,
        .note = requirement->note,
        .group = requirement->mod
    };
}

static void append_edge(Graph *graph, const char *from, const char *to,
                        EdgeKind kind, bool condition)
{
    const GraphEdge edge = {.from = from, .to = to, .kind = kind, .condition = condition};
    RV_PUSH(graph->edges, edge);
}

static char *filename_code(const char *code)
{
    const char *hex = "0123456789ABCDEF";
    String encoded = {0};
    for (; *code != '\0'; ++code) {
        const unsigned char c = (unsigned char)*code;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            rv_char(&encoded, (char)c);
        } else {
            rv_char(&encoded, '%');
            rv_char(&encoded, hex[c >> 4U]);
            rv_char(&encoded, hex[c & 15U]);
        }
    }
    return encoded.data;
}

static int ascii_fold(char byte)
{
    return byte >= 'A' && byte <= 'Z' ? byte - 'A' + 'a' : (unsigned char)byte;
}

static int compare_folded_codes(const char *left, const char *right)
{
    // Percent encoding keeps all bytes except ASCII letter case distinct.
    while (*left != '\0' && ascii_fold(*left) == ascii_fold(*right)) {
        ++left;
        ++right;
    }
    return ascii_fold(*left) - ascii_fold(*right);
}

static int compare_scope(const void *left, const void *right)
{
    const Requirement *a = *(const Requirement *const *)left;
    const Requirement *b = *(const Requirement *const *)right;
    const int scope_order = strcmp(rv_text(a->sys), rv_text(b->sys));
    return scope_order != 0 ? scope_order : (a->id > b->id) - (a->id < b->id);
}

static int compare_filename(const void *left, const void *right)
{
    const Scope *a = *(Scope *const *)left;
    const Scope *b = *(Scope *const *)right;
    const int folded_order = compare_folded_codes(a->code, b->code);
    return folded_order != 0 ? folded_order : strcmp(a->code, b->code);
}

static void assign_collision_ordinals(ScopeVec *scopes)
{
    Scope **ordered = rv_alloc(scopes->len * sizeof *ordered);
    for (size_t i = 0; i < scopes->len; ++i) {
        ordered[i] = &scopes->data[i];
    }
    qsort(ordered, scopes->len, sizeof *ordered, compare_filename);
    for (size_t start = 0; start < scopes->len;) {
        size_t end = start + 1;
        while (end < scopes->len && compare_folded_codes(ordered[start]->code, ordered[end]->code) == 0) {
            ++end;
        }
        if (end - start > 1) {
            for (size_t i = start; i < end; ++i) {
                ordered[i]->ordinal = i - start + 1;
            }
        }
        start = end;
    }
    rv_free(ordered);
}

static void append_requirement_edges(const Model *model, Graph *graph,
                                     const Requirement *requirement)
{
    const char *requirement_id = rv_fmt("requirement:%d", requirement->id);
    const RequirementReferences *references = &requirement->references;
    for (size_t i = 0; i < references->parameters.len; ++i) {
        const Parameter *parameter = rv_parameter(model, references->parameters.data[i]);
        const GraphNode node = {
            .id = rv_fmt("parameter:%d", parameter->id),
            .kind = NODE_PARAMETER,
            .name = parameter->name,
            .meaning = parameter->meaning,
            .default_value = parameter->def,
            .note = parameter->note
        };
        rv_put_node(graph, node);
        append_edge(graph, node.id, requirement_id, EDGE_PARAMETER, false);
    }
    for (size_t i = 0; i < references->variables.len; ++i) {
        const char *name = references->variables.data[i];
        const Variable *variable = rv_variable(model, name);
        const GraphNode node = {
            .id = rv_fmt("variable:%d", variable->id),
            .kind = NODE_VARIABLE,
            .name = variable->name,
            .meaning = variable->meaning,
            .note = variable->note
        };
        rv_put_node(graph, node);
        append_edge(graph, node.id, requirement_id, EDGE_VARIABLE,
                    rv_has_str(&references->condition_variables, name));
    }
    for (size_t i = 0; i < references->requirements.len; ++i) {
        const int id = references->requirements.data[i];
        const char *dependency_id = rv_fmt("requirement:%d", id);
        if (!rv_has_node(graph, dependency_id)) {
            GraphNode node = requirement_node(rv_requirement(model, id), dependency_id);
            node.context = true;
            node.group = "";
            rv_put_node(graph, node);
        }
        append_edge(graph, dependency_id, requirement_id, EDGE_REQUIREMENT, false);
    }
}

static Graph build_scope_graph(const Model *model, const Scope *scope,
                               const Requirement *const *ordered)
{
    Graph graph = {0};
    if (*scope->code == '\0') {
        graph.id = "requirements_current";
        graph.title = "当前数据集：需求、参数与变量关系";
    } else {
        // Encoded codes never contain '_', so suffixes cannot collide with a scope code.
        char *filename = filename_code(scope->code);
        if (scope->ordinal != 0) {
            graph.id = rv_fmt("requirements_scope_%s_%zu", filename, scope->ordinal);
        } else {
            graph.id = rv_fmt("requirements_scope_%s", filename);
        }
        rv_free(filename);
        graph.title = rv_fmt("%s：需求、参数与变量关系", rv_subsystem(model, scope->code)->meaning);
    }
    for (size_t i = scope->start; i < scope->end; ++i) {
        const Requirement *requirement = ordered[i];
        rv_put_node(&graph, requirement_node(requirement, rv_fmt("requirement:%d", requirement->id)));
        const FunctionModule *module = rv_function(model, requirement->mod);
        rv_put_group(&graph, (GraphGroup){.code = module->code, .name = module->name});
    }
    for (size_t i = scope->start; i < scope->end; ++i) {
        append_requirement_edges(model, &graph, ordered[i]);
    }
    return graph;
}

void rv_append_requirement_graphs(const Model *model, GraphVec *graphs)
{
    const size_t count = model->requirements.len;
    if (count == 0) {
        return;
    }

    const Requirement **ordered = rv_alloc(count * sizeof *ordered);
    for (size_t i = 0; i < count; ++i) {
        ordered[i] = &model->requirements.data[i];
    }
    qsort(ordered, count, sizeof *ordered, compare_scope);

    ScopeVec scopes = {0};
    for (size_t start = 0; start < count;) {
        const char *code = rv_text(ordered[start]->sys);
        size_t end = start + 1;
        while (end < count && strcmp(code, rv_text(ordered[end]->sys)) == 0) {
            ++end;
        }
        const Scope scope = {.code = code, .start = start, .end = end};
        RV_PUSH(scopes, scope);
        start = end;
    }
    assign_collision_ordinals(&scopes);
    for (size_t i = 0; i < scopes.len; ++i) {
        Graph graph = build_scope_graph(model, &scopes.data[i], ordered);
        RV_PUSH(*graphs, graph);
    }
    rv_free(scopes.data);
    rv_free(ordered);
}

static bool alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

static const char decimal_digits[] = "0123456789";

static bool numbered_requirement(const char *text)
{
    if (text[0] != 'R' || !digit(text[1])) return false;
    const char *digits = text + 1;
    return digits[strspn(digits, decimal_digits)] == '\0';
}

bool rv_identifier(const char *text)
{
    text = rv_text(text);
    if (!alpha(*text)) {
        return false;
    }
    for (++text; *text != '\0'; ++text) {
        if (!alpha(*text) && !digit(*text)) {
            return false;
        }
    }
    return true;
}

bool rv_reserved(const char *text)
{
    text = rv_text(text);
    return strcmp(text, "abs") == 0 || strcmp(text, "true") == 0 ||
           strcmp(text, "false") == 0 || numbered_requirement(text);
}

typedef struct {
    char *text;
    size_t position;
    bool number, name;
} Token;
RV_VECTOR(TokenVec, Token);

typedef struct {
    bool constant;
    double number;
    bool integral;
    const char *direct_variable;
} Value;

typedef struct {
    const char *expression;
    const Model *model;
    SourceLocation source;
    Diagnostics *diagnostics;
    TokenVec tokens;
    size_t cursor, depth;
    bool indexing;
    RequirementReferences references;
    jmp_buf failure;
} Parser;

static const Token *token(const Parser *parser)
{
    return &parser->tokens.data[parser->cursor];
}

static bool token_is(const Parser *parser, const char *text)
{
    return strcmp(token(parser)->text, text) == 0;
}

static bool take(Parser *parser, const char *text)
{
    if (!token_is(parser, text)) {
        return false;
    }
    ++parser->cursor;
    return true;
}

static SourceLocation expression_location(const Parser *parser, size_t position)
{
    SourceLocation location = parser->source;
    for (size_t i = 0; i < position; ++i) {
        if (parser->expression[i] == '\n') {
            ++location.line;
        }
    }
    return location;
}

static void report(Parser *parser, const char *code, size_t position,
                   const char *message, const char *detail, const char *suffix)
{
    rv_diag(parser->diagnostics, code, expression_location(parser, position),
            "%s%s%s（表达式字符位置 %zu）", message, detail, suffix, position + 1);
}

static _Noreturn void fail(Parser *parser, const char *message, const char *detail)
{
    report(parser, "REF002", token(parser)->position, message, detail, "");
    longjmp(parser->failure, 1);
}

static void expect(Parser *parser, const char *text)
{
    if (!take(parser, text)) {
        const Token *actual = token(parser);
        rv_diag(parser->diagnostics, "REF002", expression_location(parser, actual->position),
                "期望 %s，实际为 %s（表达式字符位置 %zu）", text, actual->text, actual->position + 1);
        longjmp(parser->failure, 1);
    }
}

static void lex(Parser *parser)
{
    const char *expression = parser->expression;
    size_t i = 0;
    while (expression[i] != '\0') {
        const char c = expression[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }

        const size_t start = i++;
        const bool name = alpha(c);
        const bool number = digit(c) || (c == '.' && digit(expression[i]));
        if (name) {
            while (alpha(expression[i]) || digit(expression[i])) {
                ++i;
            }
        } else if (number) {
            i += strspn(expression + i, decimal_digits);
            if (c != '.' && expression[i] == '.') {
                ++i;
                i += strspn(expression + i, decimal_digits);
            }
            if (expression[i] == 'e' || expression[i] == 'E') {
                ++i;
                if (expression[i] == '+' || expression[i] == '-') {
                    ++i;
                }
                i += strspn(expression + i, decimal_digits);
            }
        } else if ((c == '&' && expression[i] == '&') || (c == '|' && expression[i] == '|') ||
                   ((c == '<' || c == '>' || c == '=' || c == '!') && expression[i] == '=')) {
            ++i;
        }
        const Token current = {.text = rv_ndup(expression + start, i - start), .position = start,
                               .number = number, .name = name};
        RV_PUSH(parser->tokens, current);
    }
    const Token end = {.text = rv_dup("<end>"), .position = i};
    RV_PUSH(parser->tokens, end);
}

static Value logical_or(Parser *parser);
static Value primary(Parser *parser);

static Value unary(Parser *parser)
{
    if (++parser->depth > 256) {
        fail(parser, "表达式嵌套超过 256 层", "");
    }
    Value value;
    if (token_is(parser, "!") || token_is(parser, "+") || token_is(parser, "-")) {
        const char op = token(parser)->text[0];
        ++parser->cursor;
        value = unary(parser);
        if (op == '!') {
            if (value.direct_variable != NULL) {
                rv_add_str(&parser->references.condition_variables, value.direct_variable);
            }
            value = (Value){0};
        } else {
            if (op == '-' && value.constant) {
                value.number = -value.number;
            }
            value.direct_variable = NULL;
        }
    } else {
        value = primary(parser);
    }
    --parser->depth;
    return value;
}

static bool finite_number(double number)
{
    return number >= -DBL_MAX && number <= DBL_MAX;
}

static Value arithmetic(Parser *parser, Value left, Value right, const Token *operation)
{
    const char op = operation->text[0];
    if (!left.constant || !right.constant) {
        return (Value){.integral = op != '/' && left.integral && right.integral};
    }
    if (op == '/' && right.number == 0) {
        report(parser, "REF004", operation->position, "常量算术中出现除零", "", "");
        return (Value){0};
    }
    double result;
    switch (op) {
    case '+': result = left.number + right.number; break;
    case '-': result = left.number - right.number; break;
    case '*': result = left.number * right.number; break;
    default:  result = left.number / right.number; break;
    }
    const bool finite = finite_number(result);
    if (!finite) {
        report(parser, "REF002", operation->position, "常量算术结果不是有限数值", "", "");
    }
    return (Value){.constant = true, .number = result,
                   .integral = finite && floor(result) == result};
}

static Value multiplication(Parser *parser)
{
    Value value = unary(parser);
    while (token_is(parser, "*") || token_is(parser, "/")) {
        const Token *operation = token(parser);
        ++parser->cursor;
        const Value right = unary(parser);
        value = arithmetic(parser, value, right, operation);
    }
    return value;
}

static Value addition(Parser *parser)
{
    Value value = multiplication(parser);
    while (token_is(parser, "+") || token_is(parser, "-")) {
        const Token *operation = token(parser);
        ++parser->cursor;
        const Value right = multiplication(parser);
        value = arithmetic(parser, value, right, operation);
    }
    return value;
}

static Value comparison(Parser *parser)
{
    Value value = addition(parser);
    while (token_is(parser, "<") || token_is(parser, "<=") || token_is(parser, ">") ||
           token_is(parser, ">=") || token_is(parser, "==") || token_is(parser, "!=")) {
        ++parser->cursor;
        (void)addition(parser);
        value = (Value){0};
    }
    return value;
}

static Value logical_and(Parser *parser)
{
    Value value = comparison(parser);
    while (take(parser, "&&")) {
        (void)comparison(parser);
        value = (Value){0};
    }
    return value;
}

static Value logical_or(Parser *parser)
{
    Value value = logical_and(parser);
    while (take(parser, "||")) {
        (void)logical_and(parser);
        value = (Value){0};
    }
    return value;
}

static Value parse_number(Parser *parser, const Token *current)
{
    char *end = NULL;
    errno = 0;
    const double number = strtod(current->text, &end);
    const bool finite = finite_number(number);
    if (*end != '\0' || errno == ERANGE || !finite) {
        report(parser, "REF002", current->position, "无效或非有限数值：", current->text, "");
    }
    return (Value){.constant = true, .number = number, .integral = finite && floor(number) == number};
}

static void parse_index(Parser *parser, const Token *current, const char *shape, bool parentheses)
{
    ++parser->cursor;
    const bool previous = parser->indexing;
    parser->indexing = true;
    const Value index = logical_or(parser);
    parser->indexing = previous;
    expect(parser, parentheses ? ")" : "]");

    int count = 0;
    if (!rv_positive(shape, &count)) {
        report(parser, "REF004", current->position, "只有已定义的数组可使用索引：", current->text, "");
    } else if (!index.integral || (index.constant && (index.number < 1 || index.number > count))) {
        report(parser, "REF004", current->position, "数组索引必须为一基整数并位于形状范围内：", current->text, "");
    }
}

static Value parse_name(Parser *parser, const Token *current)
{
    const char *name = current->text;
    if (strcmp(name, "true") == 0 || strcmp(name, "false") == 0) {
        return (Value){.constant = true, .number = name[0] == 't' ? 1.0 : 0.0, .integral = true};
    }
    if (strcmp(name, "abs") == 0) {
        expect(parser, "(");
        Value value = logical_or(parser);
        expect(parser, ")");
        if (value.constant) {
            value.number = fabs(value.number);
        }
        value.direct_variable = NULL;
        return value;
    }

    const bool parentheses = token_is(parser, "(");
    const bool brackets = token_is(parser, "[");
    const Variable *variable = rv_variable(parser->model, name);
    const char *shape = "";
    const char *dtype = "";
    Value value = {0};
    if (variable != NULL) {
        shape = rv_text(variable->arr);
        dtype = rv_text(variable->dtype);
        value.direct_variable = variable->name;
        rv_add_str(&parser->references.variables, variable->name);
        if (parser->indexing) {
            rv_add_str(&parser->references.condition_variables, variable->name);
        }
    } else {
        const Parameter *parameter = rv_parameter_name(parser->model, name);
        if (parameter != NULL) {
            shape = rv_text(parameter->arr);
            dtype = rv_text(parameter->dtype);
            rv_add_int(&parser->references.parameters, parameter->id);
        } else if (numbered_requirement(name)) {
            int id = 0;
            if (rv_positive(name + 1, &id)) {
                rv_add_int(&parser->references.requirements, id);
            } else {
                report(parser, "REF001", current->position, "需求引用编号无效：", name, "");
            }
        } else if (parser->indexing || parentheses || brackets) {
            report(parser, "REF001", current->position, "未定义标识符：", name, "；请检查数组名称或下标");
        }
    }

    value.integral = strcmp(dtype, "int") == 0 || strcmp(dtype, "bool") == 0;
    if (parentheses || brackets) {
        parse_index(parser, current, shape, parentheses);
    } else if (*shape != '\0') {
        report(parser, "REF004", current->position, "数组必须显式索引：", name, "");
    }
    return value;
}

static Value primary(Parser *parser)
{
    if (take(parser, "(")) {
        Value value = logical_or(parser);
        expect(parser, ")");
        return value;
    }
    const Token *current = token(parser);
    if (!current->number && !current->name) {
        fail(parser, "缺少操作数，或存在不支持的符号：", current->text);
    }
    ++parser->cursor;
    return current->number ? parse_number(parser, current) : parse_name(parser, current);
}

static void run_parser(Parser *parser)
{
    // Parser state lives in the caller so it remains valid after a syntax error.
    if (setjmp(parser->failure) == 0) {
        (void)logical_or(parser);
        if (!token_is(parser, "<end>")) {
            fail(parser, "表达式末尾存在多余内容：", token(parser)->text);
        }
    }
}

RequirementReferences rv_scan(const char *expression, const Model *model,
                              SourceLocation source, Diagnostics *diagnostics)
{
    Parser parser = {.expression = rv_text(expression), .model = model,
                     .source = source, .diagnostics = diagnostics};
    lex(&parser);
    run_parser(&parser);
    for (size_t i = 0; i < parser.tokens.len; ++i) {
        rv_free(parser.tokens.data[i].text);
    }
    rv_free(parser.tokens.data);
    return parser.references;
}

void rv_collect_references(Model *model, Diagnostics *diagnostics)
{
    for (size_t i = 0; i < model->requirements.len; ++i) {
        Requirement *requirement = &model->requirements.data[i];
        const char *expression = rv_text(requirement->expr);
        rv_free(requirement->references.variables.data);
        rv_free(requirement->references.condition_variables.data);
        rv_free(requirement->references.parameters.data);
        rv_free(requirement->references.requirements.data);
        if (expression[strspn(expression, " \t\r\n")] == '\0') {
            requirement->references = (RequirementReferences){0};
        } else {
            requirement->references = rv_scan(expression, model,
                                              rv_field(&requirement->record, "表达式"), diagnostics);
        }
    }
}
