#include "input.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <regex>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace reqviz {
namespace {

struct CsvField {
    std::string value;
    std::size_t line;
};

struct CsvRecord {
    std::size_t number;
    std::size_t line;
    std::vector<CsvField> fields;
};

struct CsvTable {
    std::vector<CsvRecord> records;
};

class CsvReader {
public:
    static bool read_file(const Path& path, const std::string& encoding,
                          const std::set<std::string>& header_hints,
                          CsvTable& table, Diagnostics& diagnostics);
private:
    static CsvTable parse(
        const std::string& content,
        const std::string& source_name,
        Diagnostics& diagnostics);
};

class SpecReader {
public:
    static void read_file(
        const Path& path,
        Model& model,
        Diagnostics& diagnostics);
};

std::string trim(const std::string& value) {
    const std::size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const std::size_t last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}
}  // namespace

bool parse_positive_int(const std::string& value, int& result) {
    const std::string cleaned = trim(value);
    if (cleaned.empty()) return false;
    int parsed = 0;
    for (char c : cleaned) {
        if (c < '0' || c > '9') return false;
        const int digit = c - '0';
        if (parsed > (std::numeric_limits<int>::max() - digit) / 10) return false;
        parsed = parsed * 10 + digit;
    }
    if (parsed <= 0) return false;
    result = parsed;
    return true;
}

void Diagnostics::add(
    std::string code,
    SourceLocation location,
    std::string message) {
    entries_.push_back(Diagnostic{std::move(code), std::move(location), std::move(message)});
}

bool Diagnostics::has_errors() const noexcept {
    return !entries_.empty();
}

std::size_t Diagnostics::error_count() const noexcept {
    return entries_.size();
}

const std::vector<Diagnostic>& Diagnostics::entries() const noexcept {
    return entries_;
}

std::string format_diagnostic(const Diagnostic& diagnostic) {
    std::ostringstream output;
    if (!diagnostic.location.file.empty()) {
        output << diagnostic.location.file;
    }
    if (diagnostic.location.line != 0) {
        output << ':' << diagnostic.location.line;
    }
    output << " [" << diagnostic.code << "] 错误: "
           << [&diagnostic]() {
               std::string message;
               for (char c : diagnostic.message) {
                   if (c == '\n') message += "\\n";
                   else if (c == '\r') message += "\\r";
                   else if (c == '\t') message += "\\t";
                   else message += c;
               }
               return message;
           }();
    if (diagnostic.location.record != 0) {
        output << "（CSV记录 " << diagnostic.location.record;
        if (diagnostic.location.column != 0) {
            output << "，第 " << diagnostic.location.column << " 列";
        }
        output << "）";
    }
    return output.str();
}

namespace {
// Text encoding
bool valid_utf8(const std::string& text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i++]);
        if (lead < 0x80) {
            if (lead == 0 || (lead < 0x20 && lead != 9 && lead != 10 && lead != 13)) return false;
            continue;
        }
        std::size_t count = 0;
        std::uint32_t point = 0, minimum = 0;
        if (lead >= 0xC2 && lead <= 0xDF) { count = 1; point = lead & 0x1FU; minimum = 0x80; }
        else if (lead >= 0xE0 && lead <= 0xEF) { count = 2; point = lead & 0x0FU; minimum = 0x800; }
        else if (lead >= 0xF0 && lead <= 0xF4) { count = 3; point = lead & 0x07U; minimum = 0x10000; }
        else return false;
        if (count > text.size() - i) return false;
        while (count-- != 0) {
            const auto byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xC0U) != 0x80U) return false;
            point = (point << 6U) | (byte & 0x3FU);
        }
        if (point < minimum || point > 0x10FFFF || point==0xFFFE || point==0xFFFF
            || (point >= 0xD800 && point <= 0xDFFF)) return false;
    }
    return true;
}
bool gbk_to_utf8(const std::string& bytes, std::string& text) {
    if (bytes.empty()) { text.clear(); return true; }
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
    const int size = static_cast<int>(bytes.size());
    const int length = MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, bytes.data(), size, nullptr, 0);
    if (length == 0) return false;
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, bytes.data(), size, &wide[0], length) == 0) return false;
    const int result = WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, nullptr, 0, nullptr, nullptr);
    if (result == 0) return false;
    text.resize(static_cast<std::size_t>(result));
    return WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, &text[0], result, nullptr, nullptr) != 0;
}

bool read_bytes(const Path& path, std::string& bytes, Diagnostics& diagnostics) {
    const auto status = read_binary(path, bytes);
    if (status == FileStatus::ok) return true;
    const SourceLocation source{path.u8string(), 0, 0, 0};
    if (status == FileStatus::open_error)
        diagnostics.add("IO001", source, "无法打开输入文件");
    else
        diagnostics.add("IO002", source, "读取文件失败");
    return false;
}

enum class DecodedAs { invalid, utf8, gbk };

DecodedAs decode_text(const std::string& bytes, const std::string& encoding,
                      const Path& path, std::string& text, Diagnostics& diagnostics) {
    const bool detected_utf8 = encoding == "auto" && valid_utf8(bytes);
    DecodedAs decoded;
    bool valid;
    if (encoding == "utf-8" || detected_utf8) {
        decoded = DecodedAs::utf8;
        valid = detected_utf8 || valid_utf8(bytes);
        text = bytes;
    } else if (encoding == "gbk" || encoding == "auto") {
        decoded = DecodedAs::gbk;
        valid = gbk_to_utf8(bytes, text) && valid_utf8(text);
    } else {
        diagnostics.add("TXT001", {path.u8string(), 0, 0, 0}, "不支持的编码 " + encoding);
        return DecodedAs::invalid;
    }
    if (!valid) {
        diagnostics.add("TXT002", {path.u8string(), 0, 0, 0},
            "文件不是有效的 " + encoding + " 文本，或含不支持的控制字符；请核对 --encoding");
        return DecodedAs::invalid;
    }
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    return decoded;
}
}  // namespace
namespace {
// CSV reading
std::size_t header_matches(const CsvTable& table, const std::set<std::string>& required) {
    if (table.records.empty()) return 0;
    std::set<std::string> headers;
    for (const auto& field : table.records.front().fields) headers.insert(trim(field.value));
    std::size_t matches = 0;
    for (const auto& name : required) matches += headers.count(name);
    return matches;
}
void append_diagnostics(Diagnostics& destination, const Diagnostics& source) {
    for (const auto& entry : source.entries())
        destination.add(entry.code, entry.location, entry.message);
}

bool CsvReader::read_file(const Path& path, const std::string& encoding,
                          const std::set<std::string>& header_hints,
                          CsvTable& table, Diagnostics& diagnostics) {
    std::string bytes, content;
    if (!read_bytes(path, bytes, diagnostics)) return false;
    const auto decoded = decode_text(bytes, encoding, path, content, diagnostics);
    if (decoded == DecodedAs::invalid) return false;
    Diagnostics parsed;
    table = parse(content, path.u8string(), parsed);
    // Some GBK byte sequences are also legal UTF-8. A declared schema resolves that ambiguity.
    const bool can_try_gbk = encoding == "auto" && decoded == DecodedAs::utf8;
    const auto primary_matches = can_try_gbk ? header_matches(table, header_hints) : 0;
    if (can_try_gbk && primary_matches < header_hints.size()) {
        Diagnostics fallback_diagnostics;
        std::string fallback;
        if (decode_text(bytes, "gbk", path, fallback, fallback_diagnostics) != DecodedAs::invalid) {
            auto alternative = parse(fallback, path.u8string(), fallback_diagnostics);
            if (header_matches(alternative, header_hints) > primary_matches) {
                table = std::move(alternative);
                append_diagnostics(diagnostics, fallback_diagnostics);
                return true;
            }
        }
    }
    append_diagnostics(diagnostics, parsed);
    return true;
}

CsvTable CsvReader::parse(
    const std::string& content,
    const std::string& source_name,
    Diagnostics& diagnostics) {
    enum class State {
        field_start,
        unquoted,
        quoted,
        after_quote,
    };

    CsvTable table;
    std::vector<CsvField> fields;
    std::string field;
    State state = State::field_start;
    std::size_t index = 0;
    std::size_t line = 1;
    std::size_t column = 1;
    std::size_t record_line = 1;
    std::size_t field_line = 1;
    std::size_t next_record_number = 1;

    if (content.size() >= 3
        && static_cast<unsigned char>(content[0]) == 0xEF
        && static_cast<unsigned char>(content[1]) == 0xBB
        && static_cast<unsigned char>(content[2]) == 0xBF) {
        index = 3;
    }

    const auto consume_newline = [&]() {
        if (content[index] == '\r' && index + 1 < content.size() && content[index + 1] == '\n') {
            index += 2;
        } else {
            ++index;
        }
        ++line;
        column = 1;
    };

    const auto advance = [&]() {
        ++index;
        ++column;
    };

    const auto add_error = [&](const std::string& code, const std::string& message) {
        diagnostics.add(
            code,
            SourceLocation{source_name, line, next_record_number, column},
            message);
    };

    const auto finish_field = [&]() {
        fields.push_back(CsvField{std::move(field), field_line});
        field.clear();
    };

    const auto finish_record = [&]() {
        table.records.push_back(CsvRecord{next_record_number, record_line, std::move(fields)});
        fields.clear();
        ++next_record_number;
    };

    const auto start_next_field = [&]() {
        state = State::field_start;
        field_line = line;
    };

    while (index < content.size()) {
        const char current = content[index];
        const bool newline = current == '\r' || current == '\n';
        if (state != State::quoted && (current == ',' || newline)) {
            finish_field();
            if (newline) {
                finish_record();
                consume_newline();
                record_line = line;
            } else {
                advance();
            }
            start_next_field();
            continue;
        }

        switch (state) {
        case State::field_start:
            if (current == '"') {
                state = State::quoted;
                advance();
            } else {
                state = State::unquoted;
                field += current;
                advance();
            }
            break;

        case State::unquoted:
            if (current == '"') {
                add_error("CSV003", "非引号字段中出现了双引号");
            }
            field += current;
            advance();
            break;

        case State::quoted:
            if (current == '"') {
                if (index + 1 < content.size() && content[index + 1] == '"') {
                    field += '"';
                    advance();
                    advance();
                } else {
                    state = State::after_quote;
                    advance();
                }
            } else if (newline) {
                field += '\n';
                consume_newline();
            } else {
                field += current;
                advance();
            }
            break;

        case State::after_quote:
            if (current == ' ' || current == '\t') {
                advance();
            } else {
                add_error("CSV005", "闭合双引号后只能跟逗号、换行或空白");
                field += current;
                state = State::unquoted;
                advance();
            }
            break;
        }
    }

    if (state == State::quoted) {
        add_error("CSV002", "文件结束时引号字段仍未闭合");
    }
    if (state != State::field_start || !fields.empty()) {
        finish_field();
        finish_record();
    }

    if (table.records.size() > 1) {
        const std::size_t expected_columns = table.records.front().fields.size();
        for (auto record = table.records.begin() + 1; record != table.records.end(); ++record) {
            if (record->fields.size() != expected_columns) {
                diagnostics.add(
                    "CSV006",
                    SourceLocation{
                        source_name,
                        record->line,
                        record->number,
                        record->fields.size()},
                    "当前记录有 " + std::to_string(record->fields.size())
                        + " 列，首条记录有 " + std::to_string(expected_columns) + " 列");
            }
        }
    }

    return table;
}

}  // namespace
namespace {
// Markdown dictionary reading
struct Row { std::size_t line; std::vector<std::string> cells; };
using Tables = std::map<std::string, std::vector<Row>>;

Row parse_row(const std::string& text, std::size_t number) {
    Row row{number, {}};
    std::string cell;
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '|') {
            cell += '|'; ++i;
        } else if (text[i] == '|') {
            row.cells.push_back(trim(cell)); cell.clear();
        } else cell += text[i];
    }
    if (!cell.empty() || text.back() != '|') row.cells.push_back(trim(cell));
    return row;
}
bool separator(const Row& row) {
    if (row.cells.empty()) return false;
    const std::regex pattern(":?-{3,}:?");
    for (const auto& cell : row.cells) if (!std::regex_match(cell, pattern)) return false;
    return true;
}
struct Fence {
    char marker;
    std::size_t length;
    Fence() : marker(0), length(0) {}
    Fence(char value, std::size_t count) : marker(value), length(count) {}
};
Fence fence_prefix(const std::string& line, bool closing) {
    std::size_t start=0;
    while (start<line.size() && line[start]==' ') ++start;
    if (start>3 || start==line.size() || (line[start]!='`' && line[start]!='~')) return {};
    std::size_t end=start;
    while (end<line.size() && line[end]==line[start]) ++end;
    if (end-start<3) return {};
    const auto tail=line.substr(end);
    if (closing ? !trim(tail).empty() : (line[start]=='`' && tail.find('`')!=std::string::npos))
        return {};
    return {line[start],end-start};
}
Tables collect(const std::string& content, const std::string& path, Diagnostics& diagnostics) {
    std::vector<std::string> lines;
    std::istringstream input(content);
    std::string line;
    Fence active;
    while (std::getline(input, line)) {
        if (active.marker!=0) {
            const auto close=fence_prefix(line,true);
            if (close.marker==active.marker && close.length>=active.length) {
                active={};
                lines.push_back(trim(line));
            } else lines.emplace_back();
        } else {
            active=fence_prefix(line,false);
            lines.push_back(trim(line));
        }
    }
    const std::regex marker(R"(^<!--\s*(?:reqviz|emu):([A-Za-z0-9_]+)\s*-->$)");
    const std::set<std::string> known{"node","mod"};
    Tables tables;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::smatch match;
        if (!std::regex_match(lines[i], match, marker) || known.count(match[1].str()) == 0) continue;
        const std::string name = match[1].str();
        if (!seen.insert(name).second)
            diagnostics.add("SPEC004", {path,i+1,0,0}, "重复规范标记：" + name);
        std::size_t cursor = i + 1;
        while (cursor < lines.size() && lines[cursor].empty()) ++cursor;
        std::vector<Row> rows;
        while (cursor < lines.size() && !lines[cursor].empty() && lines[cursor].front() == '|') {
            rows.push_back(parse_row(lines[cursor], cursor + 1)); ++cursor;
        }
        const std::size_t expected=name=="node"?3:2;
        if (rows.size() < 2 || !separator(rows[1]) || rows[0].cells.size() != rows[1].cells.size()
            || rows[0].cells.size()!=expected) {
            diagnostics.add("SPEC003", {path,i+1,0,0},
                            "标记 " + name + " 后需要完整表头及至少三个短横线的分隔行");
            continue;
        }
        tables[name] = std::vector<Row>(rows.begin()+2, rows.end());
    }
    return tables;
}
bool columns(const Row& row, std::size_t count, const std::string& path,
             Diagnostics& diagnostics) {
    if (row.cells.size() == count) return true;
    diagnostics.add("SPEC003", {path,row.line,0,0},
                    "表格应有 " + std::to_string(count) + " 列，实际为 " + std::to_string(row.cells.size()));
    return false;
}
void SpecReader::read_file(const Path& file, Model& model, Diagnostics& diagnostics) {
    model.spec_path = file.u8string();
    std::string bytes, content;
    if (!read_bytes(file, bytes, diagnostics) ||
        decode_text(bytes, "utf-8", file, content, diagnostics) == DecodedAs::invalid) return;
    const auto tables = collect(content,model.spec_path,diagnostics);
    const auto nodes = tables.find("node");
    if (nodes != tables.end()) {
        for (const auto& row : nodes->second) {
            if (!columns(row,3,model.spec_path,diagnostics)) continue;
            Subsystem s;
            s.source={model.spec_path,row.line,0,0}; s.code=row.cells[0]; s.name=row.cells[1]; s.meaning=row.cells[2];
            if (s.code.empty())
                diagnostics.add("SPEC005",s.source,"设备编码不能为空");
            else if (!model.subsystems.emplace(s.code,s).second)
                diagnostics.add("SPEC004",s.source,"设备编码重复：" + s.code);
        }
    }
    const auto modules = tables.find("mod");
    if (modules != tables.end()) {
        for (const auto& row : modules->second) {
            if (!columns(row,2,model.spec_path,diagnostics)) continue;
            FunctionModule f;
            f.source={model.spec_path,row.line,0,0}; f.code=row.cells[0]; f.name=row.cells[1];
            if (f.code.empty())
                diagnostics.add("SPEC005",f.source,"功能编码不能为空");
            else if (!model.functions.emplace(f.code,f).second)
                diagnostics.add("SPEC004",f.source,"功能编码重复：" + f.code);
        }
    }
}
}  // namespace
namespace {
enum Role { variables_role, parameters_role, interfaces_role, requirements_role, role_count };
const std::set<std::string> required_headers[role_count] = {
    {"变量编号","变量名称","中文含义","数组形状","数据类型"},
    {"参数编号","参数名称","中文含义","数组形状","数据类型"},
    {"接口编号","发送方","接收方","变量名称","变量含义"},
    {"序号","需求名称","功能编号","表达式","需求解释"}
};
// Includes display fields and legacy columns accepted without validation.
const std::set<std::string> optional_headers[role_count] = {
    {"单位","数值下限","数值上限","备注"},
    {"单位","允许下限","允许上限","默认值","备注"},
    {"单位","数组形状","数据类型","备注"},
    {"关键度","需求来源","关联变量","关联参数","备注","sys"}
};
// Shared columns such as variable name cannot identify a table role.
const std::set<std::string> role_markers[role_count] = {
    {"变量编号","数值下限","数值上限"},
    {"参数编号","参数名称","允许下限","允许上限","默认值"},
    {"接口编号","发送方","接收方","变量含义"},
    {"序号","需求名称","功能编号","表达式","需求解释"}
};

void duplicate(Diagnostics& diagnostics, const SourceRecord& record, const std::string& field) {
    diagnostics.add("DATA006", field_location(record, field), "重复定义：" + field);
}

class Table {
public:
    Path path;
    CsvTable csv;
    std::map<std::string, std::size_t> header;

    bool read(const Path& file, const std::string& encoding,
              const std::set<std::string>& hints, Diagnostics& diagnostics) {
        path = file;
        const auto before = diagnostics.error_count();
        if (!CsvReader::read_file(file, encoding, hints, csv, diagnostics)) return false;
        if (csv.records.empty()) {
            diagnostics.add("DATA001", {file.u8string(), 1, 0, 0}, "缺少 CSV 表头");
            return false;
        }
        const auto& first = csv.records.front();
        for (std::size_t i = 0; i < first.fields.size(); ++i) {
            const auto name = trim(first.fields[i].value);
            if (name.empty() || !header.emplace(name, i).second)
                diagnostics.add("DATA002", {file.u8string(), first.line, 1, i + 1},
                                "空白或重复表头：" + name);
        }
        return before == diagnostics.error_count();
    }
    bool identify(std::size_t& role, Diagnostics& diagnostics) const {
        std::size_t matches = 0;
        for (std::size_t candidate = 0; candidate < role_count; ++candidate) {
            const auto& required = required_headers[candidate];
            if (std::all_of(required.begin(), required.end(), [this](const std::string& name) {
                    return header.count(name) != 0;
                })) {
                role = candidate;
                ++matches;
            }
        }
        if (matches == 1) return true;

        // Recognize incomplete tables to report their missing required columns.
        if (matches == 0) {
            for (std::size_t candidate = 0; candidate < role_count; ++candidate) {
                const auto& markers = role_markers[candidate];
                if (std::any_of(markers.begin(), markers.end(), [this](const std::string& name) {
                        return header.count(name) != 0;
                    })) {
                    role = candidate;
                    ++matches;
                }
            }
            if (matches == 1) {
                const SourceLocation source{path.u8string(), csv.records.front().line, 1, 0};
                for (const auto& name : required_headers[role]) {
                    if (header.count(name) == 0)
                        diagnostics.add("DATA003", source, "缺少必需表头：" + name);
                }
                return false;
            }
        }
        diagnostics.add("DATA004", {path.u8string(),1,1,0},
                        matches == 0 ? "无法按表头识别 CSV 业务角色" : "表头同时匹配多个 CSV 业务角色");
        return false;
    }
    std::string value(const CsvRecord& row, const std::string& name) const {
        const auto found = header.find(name);
        return found == header.end() ? std::string{} : row.fields[found->second].value;
    }
    void locate(SourceRecord& target, const CsvRecord& row) const {
        target.source = {path.u8string(), row.line, row.number, 0};
        for (const auto& field : header) {
            const auto index = field.second;
            target.fields[field.first] = {row.fields[index].line, index + 1};
        }
    }
    bool id(const CsvRecord& row, const std::string& name, SourceRecord& target,
            int& result, std::set<int>& ids, Diagnostics& diagnostics) const {
        locate(target, row);
        if (!parse_positive_int(value(row, name), result)) {
            diagnostics.add("DATA005", field_location(target, name), name + "必须为正整数");
            return false;
        }
        if (!ids.insert(result).second) {
            duplicate(diagnostics, target, name);
            return false;
        }
        return true;
    }
};
void load_variables(const Table& t, Model& model,
                    Diagnostics& diagnostics, std::set<int>& ids) {
    for (std::size_t i = 1; i < t.csv.records.size(); ++i) {
        const auto& row = t.csv.records[i];
        Variable v;
        if (!t.id(row, "变量编号", v, v.id, ids, diagnostics)) continue;
        v.name=t.value(row,"变量名称"); v.meaning=t.value(row,"中文含义");
        v.arr=t.value(row,"数组形状"); v.dtype=t.value(row,"数据类型"); v.note=t.value(row,"备注");
        if (!model.variables.emplace(v.name, v).second) duplicate(diagnostics, v, "变量名称");
    }
}
void load_parameters(const Table& t, Model& model,
                     Diagnostics& diagnostics, std::set<int>& ids) {
    for (std::size_t i = 1; i < t.csv.records.size(); ++i) {
        const auto& row = t.csv.records[i];
        Parameter p;
        if (!t.id(row, "参数编号", p, p.id, ids, diagnostics)) continue;
        p.name=t.value(row,"参数名称"); p.meaning=t.value(row,"中文含义");
        p.arr=t.value(row,"数组形状"); p.dtype=t.value(row,"数据类型");
        p.def=t.value(row,"默认值"); p.note=t.value(row,"备注");
        model.parameters.emplace(p.id, p);
        if (!model.parameter_names.emplace(p.name, p.id).second) duplicate(diagnostics, p, "参数名称");
    }
}
void load_interfaces(const Table& t, Model& model,
                     Diagnostics& diagnostics, std::set<int>& ids) {
    for (std::size_t i = 1; i < t.csv.records.size(); ++i) {
        const auto& row = t.csv.records[i];
        Interface value;
        if (!t.id(row, "接口编号", value, value.id, ids, diagnostics)) continue;
        value.tx=t.value(row,"发送方"); value.rx=t.value(row,"接收方"); value.var=t.value(row,"变量名称");
        value.meaning=t.value(row,"变量含义"); value.note=t.value(row,"备注");
        model.interfaces.emplace(value.id, value);
    }
}
void load_requirements(const Table& t, Model& model, Diagnostics& diagnostics,
                       std::set<int>& ids) {
    for (std::size_t i = 1; i < t.csv.records.size(); ++i) {
        const auto& row = t.csv.records[i];
        Requirement r;
        if (!t.id(row, "序号", r, r.id, ids, diagnostics)) continue;
        r.sys=t.value(row,"sys"); r.name=t.value(row,"需求名称"); r.mod=t.value(row,"功能编号");
        r.expr=t.value(row,"表达式"); r.text=t.value(row,"需求解释"); r.note=t.value(row,"备注");
        model.requirements.emplace(r.id, r);
    }
}
}  // namespace

bool DataLoader::load(const Path& directory, Model& model,
                      Diagnostics& diagnostics, const LoadOptions& options) {
    model = Model{};
    const std::string encoding = options.encoding.empty() ? "auto" : options.encoding;
    std::vector<Path> files;
    std::string error;
    if (!list_regular_files(directory, files, error)) {
        diagnostics.add("IO001", {directory.u8string(),0,0,0}, "无法读取输入目录");
        return false;
    }
    Path spec = options.spec;
    if (spec.empty()) {
        std::vector<Path> candidates;
        for (const auto& file : files)
            if (extension_lower(file) == ".md") candidates.push_back(file);
        if (candidates.size() == 1) spec = candidates.front();
        else diagnostics.add("SPEC001", {directory.u8string(),0,0,0},
                             "需要唯一的 MD 规范文件；多份时请用 --spec 显式指定");
    } else if (spec.is_relative()) spec = directory / spec;
    if (!spec.empty()) SpecReader::read_file(spec, model, diagnostics);
    std::sort(files.begin(), files.end(), [](const Path& left, const Path& right) {
        return left.u8string() < right.u8string();
    });
    std::set<std::string> hints;
    for (const auto& headers : required_headers) hints.insert(headers.begin(), headers.end());
    for (const auto& headers : optional_headers) hints.insert(headers.begin(), headers.end());
    std::set<int> ids[role_count];
    std::size_t csv_count = 0;
    for (const auto& file : files) {
        if (extension_lower(file) != ".csv") continue;
        ++csv_count;
        Table table;
        if (!table.read(file, encoding, hints, diagnostics)) continue;
        std::size_t role = 0;
        if (!table.identify(role, diagnostics)) continue;
        switch (role) {
        case variables_role: load_variables(table, model, diagnostics, ids[role]); break;
        case parameters_role: load_parameters(table, model, diagnostics, ids[role]); break;
        case interfaces_role: load_interfaces(table, model, diagnostics, ids[role]); break;
        case requirements_role: load_requirements(table, model, diagnostics, ids[role]); break;
        default: break;
        }
    }
    if (csv_count == 0)
        diagnostics.add("DATA001", {directory.u8string(),0,0,0}, "输入目录中没有 CSV 文件");
    return !diagnostics.has_errors();
}
}  // namespace reqviz

