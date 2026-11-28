#pragma once
#include <cstddef>
#include <map>
#include <set>
#include <string>

namespace reqviz {
struct SourceLocation {
    std::string file;
    std::size_t line;
    std::size_t record;
    std::size_t column;

    SourceLocation() : line(0), record(0), column(0) {}
    SourceLocation(const std::string& file_name, std::size_t line_number,
                   std::size_t record_number, std::size_t column_number)
        : file(file_name), line(line_number), record(record_number), column(column_number) {}
};

struct FieldLocation {
    std::size_t line;
    std::size_t column;
};

struct SourceRecord {
    SourceLocation source;
    std::map<std::string, FieldLocation> fields;
};
struct Subsystem : SourceRecord { std::string code, name, meaning; };
struct FunctionModule : SourceRecord { std::string code, name; };
struct Variable : SourceRecord {
    int id = 0;
    std::string name, meaning, arr, dtype, note;
};
struct Parameter : SourceRecord {
    int id = 0;
    std::string name, meaning, arr, dtype, def, note;
};
struct Interface : SourceRecord {
    int id = 0;
    std::string tx, rx, var, meaning, note;
};
struct RequirementReferences {
    std::set<std::string> variables;
    std::set<int> parameters, requirements;
    std::set<std::string> condition_variables;
};
struct Requirement : SourceRecord {
    int id = 0;
    std::string sys, name, mod, expr, text, note;
    RequirementReferences references;
};
struct Model {
    std::map<std::string, Subsystem> subsystems;
    std::map<std::string, FunctionModule> functions;
    std::map<std::string, Variable> variables;
    std::map<int, Parameter> parameters;
    std::map<std::string, int> parameter_names;
    std::map<int, Interface> interfaces;
    std::map<int, Requirement> requirements;
    std::string spec_path;
};
inline SourceLocation field_location(const SourceRecord& record, const std::string& field) {
    const auto found = record.fields.find(field);
    auto location = record.source;
    if (found != record.fields.end()) {
        location.line = found->second.line;
        location.column = found->second.column;
    }
    return location;
}
}  // namespace reqviz
