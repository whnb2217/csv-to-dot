#include "reqviz.h"

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <iconv.h>
#endif

typedef struct { char *data; size_t len; } Text;
typedef enum { DECODE_INVALID, DECODE_UTF8, DECODE_GBK } Decoded;

static bool valid_utf8(const char *text, size_t length)
{
    size_t i = 0;
    while (i < length) {
        const unsigned char lead = (unsigned char)text[i++];
        if (lead < 0x80) {
            if (lead == 0 || (lead < 0x20 && lead != '\t' && lead != '\n' && lead != '\r'))
                return false;
            continue;
        }
        size_t tail;
        uint32_t point, minimum;
        if (lead >= 0xC2 && lead <= 0xDF) {
            tail = 1;
            point = lead & 0x1FU;
            minimum = 0x80;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            tail = 2;
            point = lead & 0x0FU;
            minimum = 0x800;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            tail = 3;
            point = lead & 0x07U;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (tail > length - i) return false;
        while (tail-- != 0) {
            const unsigned char byte = (unsigned char)text[i++];
            if ((byte & 0xC0U) != 0x80U) return false;
            point = (point << 6U) | (byte & 0x3FU);
        }
        if (point < minimum || point > 0x10FFFF || point == 0xFFFE || point == 0xFFFF ||
            (point >= 0xD800 && point <= 0xDFFF)) return false;
    }
    return true;
}

static bool gbk_to_utf8(Text input, Text *output)
{
    if (input.len == 0) {
        output->data = rv_dup("");
        return true;
    }
#ifdef _WIN32
    if (input.len > (size_t)INT_MAX) return false;
    const int size = (int)input.len;
    const int length = MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, input.data, size, NULL, 0);
    if (length == 0 || (size_t)length > SIZE_MAX / sizeof(wchar_t)) return false;
    wchar_t *wide = rv_alloc((size_t)length * sizeof *wide);
    if (MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, input.data, size, wide, length) == 0) {
        rv_free(wide);
        return false;
    }
    const int converted = WideCharToMultiByte(CP_UTF8, 0, wide, length, NULL, 0, NULL, NULL);
    if (converted == 0) {
        rv_free(wide);
        return false;
    }
    output->data = rv_alloc((size_t)converted + 1);
    const bool ok = WideCharToMultiByte(CP_UTF8, 0, wide, length, output->data,
                                        converted, NULL, NULL) == converted;
    rv_free(wide);
    if (!ok) return false;
    output->len = (size_t)converted;
#else
    if (input.len > (SIZE_MAX - 1) / 3) return false;
    iconv_t converter = iconv_open("UTF-8", "CP936");
    if (converter == (iconv_t)-1) return false;
    const size_t capacity = input.len * 3;
    output->data = rv_alloc(capacity + 1);
    char *begin = input.data;
    char *target = output->data;
    size_t input_left = input.len;
    size_t output_left = capacity;
    const size_t converted = iconv(converter, &begin, &input_left, &target, &output_left);
    iconv_close(converter);
    if (converted == (size_t)-1 || input_left != 0) return false;
    output->len = capacity - output_left;
#endif
    output->data[output->len] = '\0';
    return true;
}

static bool has_bom(const char *text, size_t length)
{
    return length >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0;
}

static Decoded decode_text(Text bytes, const char *encoding, const char *path,
                           Text *text, Diagnostics *diagnostics)
{
    const bool automatic = strcmp(encoding, "auto") == 0;
    const bool detected_utf8 = automatic && valid_utf8(bytes.data, bytes.len);
    Decoded decoded;
    bool valid;
    if (strcmp(encoding, "utf-8") == 0 || detected_utf8) {
        decoded = DECODE_UTF8;
        valid = detected_utf8 || valid_utf8(bytes.data, bytes.len);
        if (valid) *text = (Text){rv_ndup(bytes.data, bytes.len), bytes.len};
    } else if (automatic || strcmp(encoding, "gbk") == 0) {
        decoded = DECODE_GBK;
        valid = gbk_to_utf8(bytes, text) && valid_utf8(text->data, text->len);
    } else {
        rv_diag(diagnostics, "TXT001", (SourceLocation){path, 0, 0, 0},
                "不支持的编码 %s", encoding);
        return DECODE_INVALID;
    }
    if (!valid) {
        rv_diag(diagnostics, "TXT002", (SourceLocation){path, 0, 0, 0},
                "文件不是有效的 %s 文本，或含不支持的控制字符；请核对 --encoding", encoding);
        rv_free(text->data);
        *text = (Text){0};
        return DECODE_INVALID;
    }
    if (has_bom(text->data, text->len)) {
        text->len -= 3;
        memmove(text->data, text->data + 3, text->len + 1);
    }
    return decoded;
}

static bool read_bytes(const char *path, Text *bytes, Diagnostics *diagnostics)
{
    const FileStatus status = rv_read_file(path, &bytes->data, &bytes->len);
    if (status == FILE_OK) return true;
    if (status == FILE_OPEN_ERROR)
        rv_diag(diagnostics, "IO001", (SourceLocation){path, 0, 0, 0}, "无法打开输入文件");
    else
        rv_diag(diagnostics, "IO002", (SourceLocation){path, 0, 0, 0}, "读取文件失败");
    return false;
}

typedef struct { char *value, *header; size_t line; } CsvField;
RV_VECTOR(CsvFields, CsvField);
typedef struct { size_t number, line; CsvFields fields; } CsvRecord;
RV_VECTOR(CsvTable, CsvRecord);
typedef struct { size_t index, line, column; } CsvCursor;
typedef enum { FIELD_START, FIELD_UNQUOTED, FIELD_QUOTED, FIELD_AFTER_QUOTE } CsvState;

static void finish_field(CsvRecord *row, String *field, size_t line)
{
    RV_PUSH(row->fields, ((CsvField){rv_dup(rv_string(field)), NULL, line}));
    field->len = 0;
    if (field->data) field->data[0] = '\0';
}

static void consume_newline(Text content, CsvCursor *cursor)
{
    if (content.data[cursor->index] == '\r' && cursor->index + 1 < content.len &&
        content.data[cursor->index + 1] == '\n') ++cursor->index;
    ++cursor->index;
    ++cursor->line;
    cursor->column = 1;
}

static CsvTable parse_csv(Text content, const char *path, Diagnostics *diagnostics)
{
    CsvTable table = {0};
    CsvRecord row = {1, 1, {0}};
    String field = {0};
    CsvState state = FIELD_START;
    CsvCursor cursor = {has_bom(content.data, content.len) ? 3U : 0U, 1, 1};
    size_t field_line = 1;

    while (cursor.index < content.len) {
        const char current = content.data[cursor.index];
        const bool newline = current == '\r' || current == '\n';
        if (state != FIELD_QUOTED && (current == ',' || newline)) {
            finish_field(&row, &field, field_line);
            if (newline) {
                RV_PUSH(table, row);
                consume_newline(content, &cursor);
                row = (CsvRecord){row.number + 1, cursor.line, {0}};
            } else {
                ++cursor.index;
                ++cursor.column;
            }
            state = FIELD_START;
            field_line = cursor.line;
            continue;
        }

        const SourceLocation location = {path, cursor.line, row.number, cursor.column};
        switch (state) {
        case FIELD_START:
            if (current == '"') {
                state = FIELD_QUOTED;
            } else {
                state = FIELD_UNQUOTED;
                rv_char(&field, current);
            }
            break;
        case FIELD_UNQUOTED:
            if (current == '"')
                rv_diag(diagnostics, "CSV003", location, "非引号字段中出现了双引号");
            rv_char(&field, current);
            break;
        case FIELD_QUOTED:
            if (current == '"') {
                if (cursor.index + 1 < content.len && content.data[cursor.index + 1] == '"') {
                    rv_char(&field, '"');
                    ++cursor.index;
                    ++cursor.column;
                } else {
                    state = FIELD_AFTER_QUOTE;
                }
            } else if (newline) {
                rv_char(&field, '\n');
                consume_newline(content, &cursor);
                continue;
            } else {
                rv_char(&field, current);
            }
            break;
        case FIELD_AFTER_QUOTE:
            if (current != ' ' && current != '\t') {
                rv_diag(diagnostics, "CSV005", location, "闭合双引号后只能跟逗号、换行或空白");
                rv_char(&field, current);
                state = FIELD_UNQUOTED;
            }
            break;
        }
        ++cursor.index;
        ++cursor.column;
    }

    if (state == FIELD_QUOTED)
        rv_diag(diagnostics, "CSV002", (SourceLocation){path, cursor.line, row.number, cursor.column},
                "文件结束时引号字段仍未闭合");
    if (state != FIELD_START || row.fields.len != 0) {
        finish_field(&row, &field, field_line);
        RV_PUSH(table, row);
    }
    rv_free(field.data);

    if (table.len != 0) {
        CsvFields *header = &table.data[0].fields;
        for (size_t i = 0; i < header->len; ++i)
            header->data[i].header = rv_trim(header->data[i].value);
        for (size_t i = 1; i < table.len; ++i) {
            const CsvRecord *record = &table.data[i];
            if (record->fields.len != header->len)
                rv_diag(diagnostics, "CSV006",
                        (SourceLocation){path, record->line, record->number, record->fields.len},
                        "当前记录有 %zu 列，首条记录有 %zu 列", record->fields.len, header->len);
        }
    }
    return table;
}

static void release_csv(CsvTable table)
{
    for (size_t i = 0; i < table.len; ++i) {
        CsvFields fields = table.data[i].fields;
        for (size_t j = 0; j < fields.len; ++j) {
            rv_free(fields.data[j].value);
            rv_free(fields.data[j].header);
        }
        rv_free(fields.data);
    }
    rv_free(table.data);
}

static size_t header_index(const CsvTable *table, const char *name)
{
    if (table->len != 0) {
        const CsvFields *header = &table->data[0].fields;
        for (size_t i = 0; i < header->len; ++i)
            if (strcmp(header->data[i].header, name) == 0) return i;
    }
    return SIZE_MAX;
}

static const char *const header_hints[] = {
    "中文含义", "允许上限", "允许下限", "功能编号", "单位", "参数名称", "参数编号",
    "发送方", "变量名称", "变量含义", "变量编号", "备注", "序号", "接口编号", "接收方",
    "数值上限", "数值下限", "数据类型", "数组形状", "表达式", "需求名称", "需求来源",
    "需求解释", "默认值", "关键度", "关联变量", "关联参数", "sys"
};

static size_t hint_matches(const CsvTable *table)
{
    size_t matches = 0;
    for (size_t i = 0; i < sizeof header_hints / sizeof *header_hints; ++i)
        if (header_index(table, header_hints[i]) != SIZE_MAX) ++matches;
    return matches;
}

static void append_diagnostics(Diagnostics *destination, Diagnostics source)
{
    for (size_t i = 0; i < source.len; ++i) RV_PUSH(*destination, source.data[i]);
    rv_free(source.data);
}

static void release_diagnostics(Diagnostics diagnostics)
{
    for (size_t i = 0; i < diagnostics.len; ++i) rv_free((void *)diagnostics.data[i].message);
    rv_free(diagnostics.data);
}

static bool read_csv(const char *path, const char *encoding, CsvTable *table, Diagnostics *diagnostics)
{
    Text bytes = {0};
    if (!read_bytes(path, &bytes, diagnostics)) return false;
    Text content = {0};
    const Decoded decoded = decode_text(bytes, encoding, path, &content, diagnostics);
    if (decoded == DECODE_INVALID) {
        rv_free(bytes.data);
        return false;
    }

    Diagnostics parsed = {0};
    *table = parse_csv(content, path, &parsed);
    rv_free(content.data);
    const size_t hint_count = sizeof header_hints / sizeof *header_hints;
    const bool try_gbk = decoded == DECODE_UTF8 && strcmp(encoding, "auto") == 0;
    const size_t primary_matches = try_gbk ? hint_matches(table) : hint_count;
    if (primary_matches < hint_count) {
        Diagnostics fallback = {0};
        Text alternative_text = {0};
        CsvTable alternative = {0};
        if (decode_text(bytes, "gbk", path, &alternative_text, &fallback) != DECODE_INVALID)
            alternative = parse_csv(alternative_text, path, &fallback);
        rv_free(alternative_text.data);
        if (hint_matches(&alternative) > primary_matches) {
            release_csv(*table);
            release_diagnostics(parsed);
            *table = alternative;
            parsed = fallback;
        } else {
            release_csv(alternative);
            release_diagnostics(fallback);
        }
    }
    rv_free(bytes.data);
    append_diagnostics(diagnostics, parsed);
    return true;
}

typedef struct { const char *name; int id; size_t hash; } InputKey;
typedef struct { InputKey *data; size_t len, cap; } KeySet;

static size_t input_hash(const char *text, int id)
{
    uint32_t hash = UINT32_C(2166136261);
    if (text) {
        for (; *text; ++text) hash = (hash ^ (unsigned char)*text) * UINT32_C(16777619);
    } else {
        hash = (hash ^ (uint32_t)id) * UINT32_C(16777619);
    }
    /* Zero marks an empty hash table slot. */
    return hash ? (size_t)hash : 1;
}

static InputKey *key_slot(const KeySet *set, InputKey key)
{
    size_t index = key.hash % set->cap;
    while (set->data[index].hash != 0) {
        const InputKey *other = &set->data[index];
        if (other->hash == key.hash && other->id == key.id &&
            (key.id != 0 || strcmp(other->name, key.name) == 0)) break;
        index = (index + 1) % set->cap;
    }
    return &set->data[index];
}

static bool add_key(KeySet *set, const char *text, int id)
{
    if (set->len >= set->cap / 2) {
        KeySet larger = {.len = set->len, .cap = set->cap};
        larger.data = rv_grow(NULL, &larger.cap, sizeof *larger.data);
        memset(larger.data, 0, larger.cap * sizeof *larger.data);
        for (size_t i = 0; i < set->cap; ++i)
            if (set->data[i].hash != 0) *key_slot(&larger, set->data[i]) = set->data[i];
        rv_free(set->data);
        *set = larger;
    }
    const InputKey key = {text, id, input_hash(text, id)};
    InputKey *slot = key_slot(set, key);
    if (slot->hash != 0) return false;
    *slot = key;
    ++set->len;
    return true;
}

typedef struct { size_t line; StrVec cells; } MarkdownRow;
RV_VECTOR(MarkdownTable, MarkdownRow);
typedef struct { char marker; size_t length; } Fence;
typedef enum { MD_NODE, MD_MODULE, MD_TABLE_COUNT } MarkdownKind;
static const struct { const char *marker, *label; size_t columns; } markdown_schema[MD_TABLE_COUNT] = {
    {"node", "设备", 3},
    {"mod", "功能", 2}
};

static void finish_cell(StrVec *cells, String *cell)
{
    RV_PUSH(*cells, rv_trim(rv_string(cell)));
    cell->len = 0;
    if (cell->data) cell->data[0] = '\0';
}

static MarkdownRow parse_markdown_row(const char *text, size_t line)
{
    MarkdownRow row = {.line = line};
    String cell = {0};
    const size_t length = strlen(text);
    for (size_t i = 1; i < length; ++i) {
        if (text[i] == '\\' && text[i + 1] == '|') {
            rv_char(&cell, '|');
            ++i;
        } else if (text[i] == '|') {
            finish_cell(&row.cells, &cell);
        } else {
            rv_char(&cell, text[i]);
        }
    }
    if (cell.len != 0 || text[length - 1] != '|') finish_cell(&row.cells, &cell);
    rv_free(cell.data);
    return row;
}

static bool markdown_separator(const MarkdownRow *row)
{
    if (row->cells.len == 0) return false;
    for (size_t i = 0; i < row->cells.len; ++i) {
        const char *cell = row->cells.data[i];
        if (*cell == ':') ++cell;
        const size_t dashes = strspn(cell, "-");
        if (dashes < 3) return false;
        cell += dashes;
        if (*cell == ':') ++cell;
        if (*cell) return false;
    }
    return true;
}

static Fence fence_prefix(const char *line, bool closing)
{
    const size_t start = strspn(line, " ");
    if (start > 3 || (line[start] != '`' && line[start] != '~')) return (Fence){0};
    const char marker = line[start];
    size_t end = start;
    while (line[end] == marker) ++end;
    if (end - start < 3) return (Fence){0};
    const char *tail = line + end;
    if (closing ? tail[strspn(tail, " \t\r\n")] != '\0' : (marker == '`' && strchr(tail, '`')))
        return (Fence){0};
    return (Fence){marker, end - start};
}

static MarkdownKind markdown_marker(const char *line)
{
    if (strncmp(line, "<!--", 4) != 0) return MD_TABLE_COUNT;
    line += 4;
    line += strspn(line, " \t\r\n\v\f");
    if (strncmp(line, "reqviz:", 7) == 0) line += 7;
    else if (strncmp(line, "emu:", 4) == 0) line += 4;
    else return MD_TABLE_COUNT;

    for (MarkdownKind kind = MD_NODE; kind < MD_TABLE_COUNT; ++kind) {
        const char *marker = markdown_schema[kind].marker;
        const size_t length = strlen(marker);
        if (strncmp(line, marker, length) != 0) continue;
        const char *tail = line + length;
        if (strcmp(tail + strspn(tail, " \t\r\n\v\f"), "-->") == 0) return kind;
    }
    return MD_TABLE_COUNT;
}

static StrVec markdown_lines(Text content)
{
    StrVec lines = {0};
    Fence active = {0};
    for (size_t start = 0; start < content.len;) {
        const char *newline = memchr(content.data + start, '\n', content.len - start);
        const size_t end = newline ? (size_t)(newline - content.data) : content.len;
        char *line = rv_ndup(content.data + start, end - start);
        bool visible = active.marker == 0;
        const Fence fence = fence_prefix(line, !visible);
        if (visible) {
            active = fence;
        } else {
            visible = fence.marker == active.marker && fence.length >= active.length;
            if (visible) active = (Fence){0};
        }
        RV_PUSH(lines, rv_trim(visible ? line : ""));
        rv_free(line);
        start = newline ? end + 1 : end;
    }
    return lines;
}

static void release_markdown(MarkdownTable table)
{
    for (size_t i = 0; i < table.len; ++i) {
        StrVec cells = table.data[i].cells;
        for (size_t j = 0; j < cells.len; ++j) rv_free((void *)cells.data[j]);
        rv_free(cells.data);
    }
    rv_free(table.data);
}

static void collect_markdown(Text content, const char *path, Diagnostics *diagnostics,
                             MarkdownTable tables[MD_TABLE_COUNT])
{
    const StrVec lines = markdown_lines(content);
    bool seen[MD_TABLE_COUNT] = {0};
    for (size_t i = 0; i < lines.len; ++i) {
        const MarkdownKind kind = markdown_marker(lines.data[i]);
        if (kind == MD_TABLE_COUNT) continue;
        const char *name = markdown_schema[kind].marker;
        const SourceLocation location = {path, i + 1, 0, 0};
        if (seen[kind]) rv_diag(diagnostics, "SPEC004", location, "重复规范标记：%s", name);
        seen[kind] = true;

        size_t cursor = i + 1;
        while (cursor < lines.len && lines.data[cursor][0] == '\0') ++cursor;
        MarkdownTable rows = {0};
        while (cursor < lines.len && lines.data[cursor][0] == '|') {
            RV_PUSH(rows, parse_markdown_row(lines.data[cursor], cursor + 1));
            ++cursor;
        }
        const size_t expected = markdown_schema[kind].columns;
        if (rows.len < 2 || rows.data[0].cells.len != expected ||
            rows.data[1].cells.len != expected || !markdown_separator(&rows.data[1])) {
            rv_diag(diagnostics, "SPEC003", location,
                    "标记 %s 后需要完整表头及至少三个短横线的分隔行", name);
            release_markdown(rows);
        } else {
            release_markdown(tables[kind]);
            tables[kind] = rows;
        }
    }
    for (size_t i = 0; i < lines.len; ++i) rv_free((void *)lines.data[i]);
    rv_free(lines.data);
}

static void load_markdown_rows(MarkdownTable table, MarkdownKind kind, const char *path,
                               Model *model, Diagnostics *diagnostics)
{
    KeySet codes = {0};
    const size_t expected = markdown_schema[kind].columns;
    const char *type = markdown_schema[kind].label;
    for (size_t i = 2; i < table.len; ++i) {
        const MarkdownRow *row = &table.data[i];
        const SourceRecord record = {.source = {path, row->line, 0, 0}};
        if (row->cells.len != expected) {
            rv_diag(diagnostics, "SPEC003", record.source,
                    "表格应有 %zu 列，实际为 %zu", expected, row->cells.len);
            continue;
        }
        if (row->cells.data[0][0] == '\0') {
            rv_diag(diagnostics, "SPEC005", record.source, "%s编码不能为空", type);
            continue;
        }
        if (!add_key(&codes, row->cells.data[0], 0)) {
            rv_diag(diagnostics, "SPEC004", record.source, "%s编码重复：%s", type, row->cells.data[0]);
            continue;
        }
        const char *code = rv_dup(row->cells.data[0]);
        const char *name = rv_dup(row->cells.data[1]);
        if (kind == MD_NODE) {
            RV_PUSH(model->subsystems, ((Subsystem){record, code, name, rv_dup(row->cells.data[2])}));
        } else {
            RV_PUSH(model->functions, ((FunctionModule){record, code, name}));
        }
    }
    rv_free(codes.data);
}

static void read_markdown(const char *path, Model *model, Diagnostics *diagnostics)
{
    model->spec_path = path;
    Text bytes = {0};
    if (!read_bytes(path, &bytes, diagnostics)) return;
    Text text = {0};
    const Decoded decoded = decode_text(bytes, "utf-8", path, &text, diagnostics);
    rv_free(bytes.data);
    if (decoded == DECODE_INVALID) return;

    MarkdownTable tables[MD_TABLE_COUNT] = {0};
    collect_markdown(text, path, diagnostics, tables);
    rv_free(text.data);
    for (MarkdownKind kind = MD_NODE; kind < MD_TABLE_COUNT; ++kind) {
        load_markdown_rows(tables[kind], kind, path, model, diagnostics);
        release_markdown(tables[kind]);
    }
}

typedef enum { VARIABLES, PARAMETERS, INTERFACES, REQUIREMENTS, ROLE_COUNT } Role;
static const char *const required_headers[ROLE_COUNT][5] = {
    {"中文含义", "变量名称", "变量编号", "数据类型", "数组形状"},
    {"中文含义", "参数名称", "参数编号", "数据类型", "数组形状"},
    {"发送方", "变量名称", "变量含义", "接口编号", "接收方"},
    {"功能编号", "序号", "表达式", "需求名称", "需求解释"}
};
static const char *const role_markers[ROLE_COUNT][6] = {
    {"变量编号", "数值下限", "数值上限"},
    {"参数编号", "参数名称", "允许下限", "允许上限", "默认值"},
    {"接口编号", "发送方", "接收方", "变量含义"},
    {"序号", "需求名称", "功能编号", "表达式", "需求解释"}
};
static const char *const id_headers[ROLE_COUNT] = {"变量编号", "参数编号", "接口编号", "序号"};

static void check_csv_headers(const CsvTable *table, const char *path, Diagnostics *diagnostics)
{
    if (table->len == 0) {
        rv_diag(diagnostics, "DATA001", (SourceLocation){path, 1, 0, 0}, "缺少 CSV 表头");
        return;
    }
    const CsvRecord *first = &table->data[0];
    for (size_t i = 0; i < first->fields.len; ++i) {
        const char *name = first->fields.data[i].header;
        if (name[0] == '\0' || header_index(table, name) != i)
            rv_diag(diagnostics, "DATA002", (SourceLocation){path, first->line, 1, i + 1},
                    "空白或重复表头：%s", name);
    }
}

static Role identify_role(const CsvTable *table, const char *path, Diagnostics *diagnostics)
{
    size_t matches = 0;
    Role found = ROLE_COUNT;
    const size_t required_count = sizeof required_headers[0] / sizeof *required_headers[0];
    for (Role candidate = VARIABLES; candidate < ROLE_COUNT; ++candidate) {
        size_t i = 0;
        while (i < required_count && header_index(table, required_headers[candidate][i]) != SIZE_MAX) ++i;
        if (i == required_count) {
            found = candidate;
            ++matches;
        }
    }
    if (matches == 1) return found;

    if (matches == 0) {
        for (Role candidate = VARIABLES; candidate < ROLE_COUNT; ++candidate) {
            for (size_t i = 0; role_markers[candidate][i]; ++i) {
                if (header_index(table, role_markers[candidate][i]) != SIZE_MAX) {
                    found = candidate;
                    ++matches;
                    break;
                }
            }
        }
        if (matches == 1) {
            const SourceLocation location = {path, table->data[0].line, 1, 0};
            for (size_t i = 0; i < required_count; ++i) {
                const char *name = required_headers[found][i];
                if (header_index(table, name) == SIZE_MAX)
                    rv_diag(diagnostics, "DATA003", location, "缺少必需表头：%s", name);
            }
            return ROLE_COUNT;
        }
    }
    rv_diag(diagnostics, "DATA004", (SourceLocation){path, 1, 1, 0}, "%s",
            matches == 0 ? "无法按表头识别 CSV 业务角色" : "表头同时匹配多个 CSV 业务角色");
    return ROLE_COUNT;
}

static SourceLocation record_location(const CsvTable *table, const CsvRecord *row,
                                      const char *path, const char *name)
{
    const size_t field = header_index(table, name);
    if (field == SIZE_MAX) return (SourceLocation){path, row->line, row->number, 0};
    return (SourceLocation){path, row->fields.data[field].line, row->number, field + 1};
}

static SourceRecord source_record(const CsvTable *table, const CsvRecord *row, const char *path)
{
    SourceRecord record = {.source = {path, row->line, row->number, 0}};
    const CsvFields *header = &table->data[0].fields;
    for (size_t i = 0; i < header->len; ++i) {
        const FieldLocation field = {rv_dup(header->data[i].header), row->fields.data[i].line, i + 1};
        RV_PUSH(record.fields, field);
    }
    return record;
}

static const char *table_value(const CsvTable *table, const CsvRecord *row, const char *name)
{
    const size_t field = header_index(table, name);
    return field == SIZE_MAX ? "" : row->fields.data[field].value;
}

static const char *copy_value(const CsvTable *table, const CsvRecord *row, const char *name)
{
    const char *value = table_value(table, row, name);
    return *value ? rv_dup(value) : "";
}

static void load_table(const CsvTable *table, const char *path, Role role, Model *model,
                       KeySet *ids, KeySet names[2], Diagnostics *diagnostics)
{
    const char *id_header = id_headers[role];
    for (size_t i = 1; i < table->len; ++i) {
        const CsvRecord *row = &table->data[i];
        int id;
        if (!rv_positive(table_value(table, row, id_header), &id)) {
            rv_diag(diagnostics, "DATA005", record_location(table, row, path, id_header),
                    "%s必须为正整数", id_header);
            continue;
        }
        if (!add_key(ids, NULL, id)) {
            rv_diag(diagnostics, "DATA006", record_location(table, row, path, id_header),
                    "重复定义：%s", id_header);
            continue;
        }

        switch (role) {
        case VARIABLES: {
            const char *name = copy_value(table, row, "变量名称");
            if (!add_key(&names[0], name, 0)) {
                rv_diag(diagnostics, "DATA006", record_location(table, row, path, "变量名称"),
                        "重复定义：变量名称");
                break;
            }
            const Variable value = {
                .record = source_record(table, row, path), .id = id, .name = name,
                .meaning = copy_value(table, row, "中文含义"), .arr = copy_value(table, row, "数组形状"),
                .dtype = copy_value(table, row, "数据类型"), .note = copy_value(table, row, "备注")
            };
            RV_PUSH(model->variables, value);
            break;
        }
        case PARAMETERS: {
            const Parameter value = {
                .record = source_record(table, row, path), .id = id,
                .name = copy_value(table, row, "参数名称"), .meaning = copy_value(table, row, "中文含义"),
                .arr = copy_value(table, row, "数组形状"), .dtype = copy_value(table, row, "数据类型"),
                .def = copy_value(table, row, "默认值"), .note = copy_value(table, row, "备注")
            };
            RV_PUSH(model->parameters, value);
            if (!add_key(&names[1], value.name, 0))
                rv_diag(diagnostics, "DATA006", record_location(table, row, path, "参数名称"),
                        "重复定义：参数名称");
            break;
        }
        case INTERFACES: {
            const Interface value = {
                .record = source_record(table, row, path), .id = id,
                .tx = copy_value(table, row, "发送方"), .rx = copy_value(table, row, "接收方"),
                .var = copy_value(table, row, "变量名称"), .meaning = copy_value(table, row, "变量含义"),
                .note = copy_value(table, row, "备注")
            };
            RV_PUSH(model->interfaces, value);
            break;
        }
        case REQUIREMENTS: {
            const Requirement value = {
                .record = source_record(table, row, path), .id = id,
                .sys = copy_value(table, row, "sys"), .name = copy_value(table, row, "需求名称"),
                .mod = copy_value(table, row, "功能编号"), .expr = copy_value(table, row, "表达式"),
                .text = copy_value(table, row, "需求解释"), .note = copy_value(table, row, "备注")
            };
            RV_PUSH(model->requirements, value);
            break;
        }
        case ROLE_COUNT:
            break;
        }
    }
}

static const char *find_spec(const char *directory, const StrVec *files, Diagnostics *diagnostics)
{
    const char *spec = NULL;
    size_t count = 0;
    for (size_t i = 0; i < files->len; ++i) {
        if (strcmp(rv_extension(files->data[i]), ".md") == 0) {
            spec = files->data[i];
            ++count;
        }
    }
    if (count == 1) return spec;
    rv_diag(diagnostics, "SPEC001", (SourceLocation){directory, 0, 0, 0},
            "需要唯一的 MD 规范文件；多份时请用 --spec 显式指定");
    return NULL;
}

static int compare_paths(const void *left, const void *right)
{
    return strcmp(*(const char *const *)left, *(const char *const *)right);
}

bool rv_load(const char *directory, const char *spec, const char *encoding,
             Model *model, Diagnostics *diagnostics)
{
    *model = (Model){0};
    StrVec files = {0};
    const char *error = NULL;
    if (!rv_list_files(directory, &files, &error)) {
        rv_diag(diagnostics, "IO001", (SourceLocation){directory, 0, 0, 0}, "无法读取输入目录");
        rv_free(files.data);
        return false;
    }
    if (!*rv_text(spec)) spec = find_spec(directory, &files, diagnostics);
    else if (rv_relative(spec)) spec = rv_join(directory, spec);
    if (spec) read_markdown(spec, model, diagnostics);
    if (!*rv_text(encoding)) encoding = "auto";

    if (files.len > 1) qsort(files.data, files.len, sizeof *files.data, compare_paths);
    KeySet ids[ROLE_COUNT] = {0};
    KeySet names[2] = {0};
    size_t csv_count = 0;
    for (size_t i = 0; i < files.len; ++i) {
        const char *path = files.data[i];
        if (strcmp(rv_extension(path), ".csv") != 0) continue;
        ++csv_count;
        CsvTable table = {0};
        const size_t before = diagnostics->len;
        if (read_csv(path, encoding, &table, diagnostics)) check_csv_headers(&table, path, diagnostics);
        if (diagnostics->len == before) {
            const Role role = identify_role(&table, path, diagnostics);
            if (role != ROLE_COUNT) load_table(&table, path, role, model, &ids[role], names, diagnostics);
        }
        release_csv(table);
    }
    rv_free(files.data);
    for (Role role = VARIABLES; role < ROLE_COUNT; ++role) rv_free(ids[role].data);
    rv_free(names[0].data);
    rv_free(names[1].data);
    if (csv_count == 0)
        rv_diag(diagnostics, "DATA001", (SourceLocation){directory, 0, 0, 0}, "输入目录中没有 CSV 文件");
    rv_sort_model(model);
    return diagnostics->len == 0;
}
