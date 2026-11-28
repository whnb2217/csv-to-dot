#include "graph.h"
#include "input.h"
#include <cmath>
#include <cerrno>
#include <cstdlib>
#include <utility>
#include <vector>

namespace reqviz {
namespace {
GraphNode requirement_node(const Requirement& r) {
    GraphNode n;
    n.id="requirement:"+std::to_string(r.id);
    n.kind=NodeKind::requirement; n.name=r.name; n.meaning=r.text;
    n.expression=r.expr; n.note=r.note; n.group=r.mod;
    return n;
}
void append_edge(Graph& graph, const std::string& from, const std::string& to,
                 EdgeKind kind, bool condition=false) {
    GraphEdge edge;
    edge.from=from;
    edge.to=to;
    edge.kind=kind;
    edge.condition=condition;
    graph.edges.push_back(std::move(edge));
}
std::string filename_code(const std::string& code) {
    const char* hex="0123456789ABCDEF";
    std::string result;
    for (char raw:code) {
        const auto c=static_cast<unsigned char>(raw);
        if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9')) result+=static_cast<char>(c);
        else { result+='%'; result+=hex[c>>4U]; result+=hex[c&15U]; }
    }
    return result;
}
std::string folded_filename(std::string name) {
    // Encoded filenames are ASCII; compare as Windows does without changing business IDs.
    for (char& c:name) if (c>='A' && c<='Z') c=static_cast<char>(c-'A'+'a');
    return name;
}
}  // namespace
void append_requirement_graphs(const Model& model, std::vector<Graph>& result) {
    std::map<std::string,std::vector<const Requirement*>> scopes;
    for (const auto& entry:model.requirements) scopes[entry.second.sys].push_back(&entry.second);
    std::map<std::string,std::size_t> filename_counts, filename_ordinals;
    for (const auto& scope:scopes)
        if (!scope.first.empty()) ++filename_counts[folded_filename(filename_code(scope.first))];
    for (const auto& scope:scopes) {
        Graph graph;
        if (scope.first.empty()) graph.id="requirements_current";
        else {
            std::string name=filename_code(scope.first);
            const auto folded=folded_filename(name);
            // '_' never appears in filename_code, so a numbered collision suffix cannot
            // collide with an otherwise valid encoded business code. Scope order is stable.
            if (filename_counts[folded]>1) name+="_"+std::to_string(++filename_ordinals[folded]);
            graph.id="requirements_scope_"+name;
        }
        graph.title=scope.first.empty()?"当前数据集：需求、参数与变量关系":
            model.subsystems.at(scope.first).meaning+"：需求、参数与变量关系";
        for (const auto* r:scope.second) {
            auto n=requirement_node(*r); graph.nodes[n.id]=n;
            const auto& f=model.functions.at(r->mod);
            graph.groups[f.code]={f.name};
        }
        for (const auto* r:scope.second) {
            const auto req_id="requirement:"+std::to_string(r->id);
            for (int id:r->references.parameters) {
                const auto& p=model.parameters.at(id);
                GraphNode n;
                n.id="parameter:"+std::to_string(p.id);
                n.kind=NodeKind::parameter; n.name=p.name; n.meaning=p.meaning; n.default_value=p.def;
                n.note=p.note;
                graph.nodes[n.id]=n;
                append_edge(graph,n.id,req_id,EdgeKind::parameter_reference);
            }
            for (const auto& name:r->references.variables) {
                const auto& v=model.variables.at(name);
                GraphNode n;
                n.id="variable:"+std::to_string(v.id);
                n.kind=NodeKind::variable; n.name=v.name; n.meaning=v.meaning;
                n.note=v.note;
                graph.nodes[n.id]=n;
                append_edge(graph,n.id,req_id,EdgeKind::variable_reference,
                            r->references.condition_variables.count(name)!=0);
            }
            for (int id:r->references.requirements) {
                const auto dep_id="requirement:"+std::to_string(id);
                if (graph.nodes.count(dep_id)==0) {
                    auto n=requirement_node(model.requirements.at(id));
                    n.context=true; n.group.clear(); graph.nodes[dep_id]=n;
                }
                append_edge(graph,dep_id,req_id,EdgeKind::requirement_dependency);
            }
        }
        result.push_back(std::move(graph));
    }
}

namespace {
bool alpha(char c) { return (c>='a' && c<='z') || (c>='A' && c<='Z') || c=='_'; }
bool digit(char c) { return c>='0' && c<='9'; }
bool numbered_requirement(const std::string& s) {
    if (s.size()<2 || s[0]!='R') return false;
    for (std::size_t i=1; i<s.size(); ++i) if (!digit(s[i])) return false;
    return true;
}
struct Token {
    std::string text;
    std::size_t position;
    bool number, name;
    Token(const std::string& value, std::size_t at, bool is_number, bool is_name)
        : text(value), position(at), number(is_number), name(is_name) {}
};
struct Value {
    bool constant;
    double number;
    bool integral;
    std::string direct_variable;
    Value() : constant(false), number(0), integral(false) {}
    Value(bool is_constant, double value, bool is_integral, const std::string& variable = std::string())
        : constant(is_constant), number(value), integral(is_integral), direct_variable(variable) {}
};
struct ParseFailure {};
class Parser {
    const std::string& expression_;
    const Model& model_;
    SourceLocation source_;
    Diagnostics& diagnostics_;
    std::vector<Token> tokens_;
    std::size_t cursor_=0, depth_=0;
    bool indexing_=false;
    RequirementReferences references_;

    const Token& token() const { return tokens_[cursor_]; }
    bool take(const std::string& s) { if (token().text==s) { ++cursor_; return true; } return false; }
    void report(const std::string& code, const std::string& message, std::size_t position) {
        auto location=source_;
        for (std::size_t i=0; i<position; ++i) if (expression_[i]=='\n') ++location.line;
        diagnostics_.add(code,location,
            message+"（表达式字符位置 "+std::to_string(position+1)+"）");
    }
    [[noreturn]] void fail(const std::string& message) {
        report("REF002",message,token().position); throw ParseFailure{};
    }
    void expect(const std::string& s) { if (!take(s)) fail("期望 "+s+"，实际为 "+token().text); }
    void lex() {
        std::size_t i=0;
        while (i<expression_.size()) {
            const char c=expression_[i];
            if (c==' ' || c=='\t' || c=='\r' || c=='\n') { ++i; continue; }
            const auto start=i++;
            if (alpha(c)) {
                while (i<expression_.size() && (alpha(expression_[i]) || digit(expression_[i]))) ++i;
                tokens_.push_back({expression_.substr(start,i-start),start,false,true});
            } else if (digit(c) || (c=='.' && i<expression_.size() && digit(expression_[i]))) {
                while (i<expression_.size() && digit(expression_[i])) ++i;
                if (c!='.' && i<expression_.size() && expression_[i]=='.') {
                    ++i; while (i<expression_.size() && digit(expression_[i])) ++i;
                }
                if (i<expression_.size() && (expression_[i]=='e' || expression_[i]=='E')) {
                    ++i;
                    if (i<expression_.size() && (expression_[i]=='+' || expression_[i]=='-')) ++i;
                    while (i<expression_.size() && digit(expression_[i])) ++i;
                }
                tokens_.push_back({expression_.substr(start,i-start),start,true,false});
            } else {
                const auto pair=expression_.substr(start,2);
                if (pair=="&&" || pair=="||" || pair=="<=" || pair==">=" || pair=="==" || pair=="!=") ++i;
                tokens_.push_back({expression_.substr(start,i-start),start,false,false});
            }
        }
        tokens_.push_back({"<end>",expression_.size(),false,false});
    }
    Value logical_or() {
        auto value=logical_and();
        while (take("||")) { logical_and(); value={}; }
        return value;
    }
    Value logical_and() {
        auto value=comparison();
        while (take("&&")) { comparison(); value={}; }
        return value;
    }
    Value comparison() {
        auto value=addition();
        while (token().text=="<" || token().text=="<=" || token().text==">" ||
               token().text==">=" || token().text=="==" || token().text=="!=") {
            ++cursor_; addition(); value={};
        }
        return value;
    }
    Value arithmetic(Value left,Value right,const Token& op) {
        if (!left.constant || !right.constant)
            return {false,0,op.text!="/" && left.integral && right.integral};
        if (op.text=="/" && right.number==0) {
            report("REF004","常量算术中出现除零",op.position); return {};
        }
        double result=0;
        if (op.text=="+") result=left.number+right.number;
        else if (op.text=="-") result=left.number-right.number;
        else if (op.text=="*") result=left.number*right.number;
        else result=left.number/right.number;
        if (!std::isfinite(result)) report("REF002","常量算术结果不是有限数值",op.position);
        return {true,result,std::isfinite(result) && std::floor(result)==result};
    }
    Value addition() {
        auto value=multiplication();
        while (token().text=="+" || token().text=="-") {
            const auto op=token(); ++cursor_;
            value=arithmetic(value,multiplication(),op);
        }
        return value;
    }
    Value multiplication() {
        auto value=unary();
        while (token().text=="*" || token().text=="/") {
            const auto op=token(); ++cursor_;
            value=arithmetic(value,unary(),op);
        }
        return value;
    }
    Value unary() {
        if (++depth_>256) fail("表达式嵌套超过 256 层");
        Value value;
        if (token().text=="!" || token().text=="+" || token().text=="-") {
            const auto op=token().text; ++cursor_;
            value=unary();
            if (op=="!") {
                if (!value.direct_variable.empty())
                    references_.condition_variables.insert(value.direct_variable);
                value={};
            } else {
                if (op=="-" && value.constant) value.number=-value.number;
                value.direct_variable.clear();
            }
        } else value=primary();
        --depth_;
        return value;
    }
    Value primary() {
        if (take("(")) { auto v=logical_or(); expect(")"); return v; }
        if (token().number) {
            const auto current=token(); ++cursor_;
            char* end=nullptr;
            errno=0;
            const double value=std::strtod(current.text.c_str(),&end);
            if (end!=current.text.c_str()+current.text.size() || errno==ERANGE || !std::isfinite(value))
                report("REF002","无效或非有限数值："+current.text,current.position);
            return {true,value,std::isfinite(value) && std::floor(value)==value};
        }
        if (!token().name) fail("缺少操作数，或存在不支持的符号："+token().text);
        const auto current=token(); ++cursor_;
        const auto& name=current.text;
        if (name=="true" || name=="false") return {true,name=="true"?1.0:0.0,true};
        if (name=="abs") {
            expect("("); auto v=logical_or(); expect(")");
            if (v.constant) v.number=std::abs(v.number);
            v.direct_variable.clear();
            return v;
        }
        const auto variable=model_.variables.find(name);
        const auto parameter=model_.parameter_names.find(name);
        const bool parentheses=token().text=="(";
        const bool brackets=token().text=="[";
        std::string shape, dtype;
        if (variable!=model_.variables.end()) {
            shape=variable->second.arr;
            dtype=variable->second.dtype;
            references_.variables.insert(name);
            if (indexing_) references_.condition_variables.insert(name);
        } else if (parameter!=model_.parameter_names.end()) {
            const auto& p=model_.parameters.at(parameter->second);
            shape=p.arr;
            dtype=p.dtype;
            references_.parameters.insert(p.id);
        } else if (numbered_requirement(name)) {
            int id=0;
            if (parse_positive_int(name.substr(1),id)) references_.requirements.insert(id);
            else report("REF001","需求引用编号无效："+name,current.position);
        } else if (indexing_ || parentheses || brackets) {
            report("REF001","未定义标识符："+name+"；请检查数组名称或下标",current.position);
        }

        Value value{false,0,dtype=="int" || dtype=="bool"};
        if (variable!=model_.variables.end()) value.direct_variable=name;
        if (parentheses || brackets) {
            ++cursor_;
            const bool previous=indexing_; indexing_=true;
            auto index=logical_or();
            indexing_=previous;
            const std::string close=parentheses?")":"]";
            expect(close);
            int count=0;
            if (!parse_positive_int(shape,count))
                report("REF004","只有已定义的数组可使用索引："+name,current.position);
            else if (!index.integral || (index.constant && (index.number<1 || index.number>count)))
                report("REF004","数组索引必须为一基整数并位于形状范围内："+name,current.position);
        } else if (!shape.empty())
            report("REF004","数组必须显式索引："+name,current.position);
        return value;
    }
public:
    Parser(const std::string& expression, const Model& model, SourceLocation source, Diagnostics& diagnostics)
        :expression_(expression),model_(model),source_(std::move(source)),diagnostics_(diagnostics) { lex(); }
    RequirementReferences run() {
        try { logical_or(); if (token().text!="<end>") fail("表达式末尾存在多余内容："+token().text); }
        catch (const ParseFailure&) {}
        return references_;
    }
};
}  // namespace
bool identifier(const std::string& text) {
    if (text.empty() || !alpha(text[0])) return false;
    for (const char c:text) if (!alpha(c) && !digit(c)) return false;
    return true;
}
bool reserved_identifier(const std::string& text) {
    return text=="abs" || text=="true" || text=="false" || numbered_requirement(text);
}
RequirementReferences ReferenceScanner::scan(const std::string& expression, const Model& model,
                                              SourceLocation source, Diagnostics& diagnostics) {
    return Parser(expression,model,std::move(source),diagnostics).run();
}

void collect_requirement_references(Model& model, Diagnostics& diagnostics) {
    for (auto& entry : model.requirements) {
        auto& requirement = entry.second;
        if (requirement.expr.find_first_not_of(" \t\r\n") == std::string::npos) {
            requirement.references = RequirementReferences{};
            continue;
        }
        requirement.references = ReferenceScanner::scan(
            requirement.expr, model, field_location(requirement, "表达式"), diagnostics);
    }
}
}  // namespace reqviz
