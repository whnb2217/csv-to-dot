#include "validator.h"
#include "graph.h"
#include "input.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace reqviz {
namespace {

void error(Diagnostics& d, const SourceRecord& r, const std::string& field,
           const std::string& code, const std::string& message) {
    d.add(code,field_location(r,field),message);
}
void required(Diagnostics& d, const SourceRecord& r, const std::string& field, const std::string& value) {
    if (value.find_first_not_of(" \t\r\n") == std::string::npos)
        error(d,r,field,"VAL008",field+"不能为空");
}
void check_name(Diagnostics& d, const SourceRecord& r, const std::string& field, const std::string& value) {
    if (!identifier(value) || reserved_identifier(value))
        error(d,r,field,"VAL008","名称必须是非保留 ASCII 标识符："+value);
}
void check_quantity(Diagnostics& d, const SourceRecord& r, const std::string& name_field,
                    const std::string& name, const std::string& meaning,
                    const std::string& dtype, const std::string& shape) {
    check_name(d,r,name_field,name);
    required(d,r,"中文含义",meaning);
    if (dtype!="double" && dtype!="float" && dtype!="int" && dtype!="bool")
        error(d,r,"数据类型","VAL010","不支持的数据类型："+dtype);
    int count=0;
    if (!shape.empty() && !parse_positive_int(shape,count))
        error(d,r,"数组形状","VAL009","形状须为空（标量）或正整数（向量）；本版不支持多维数组");
}
void check_cycles(const Model& model, Diagnostics& d) {
    std::map<int,int> state;
    std::vector<int> stack;
    std::function<void(int)> visit=[&](int id) {
        state[id]=1; stack.push_back(id);
        const auto& r=model.requirements.at(id);
        for (int dependency:r.references.requirements) {
            if (dependency==id || model.requirements.count(dependency)==0) continue;
            if (state[dependency]==0) visit(dependency);
            else if (state[dependency]==1) {
                std::string chain;
                auto start=std::find(stack.begin(),stack.end(),dependency);
                for (;start!=stack.end();++start) chain+="R"+std::to_string(*start)+" -> ";
                error(d,r,"表达式","VAL005","循环需求依赖："+chain+"R"+std::to_string(dependency));
            }
        }
        stack.pop_back(); state[id]=2;
    };
    for (const auto& entry:model.requirements) if (state[entry.first]==0) visit(entry.first);
}

void check_dictionary_labels(const Model& model, Diagnostics& diagnostics) {
    for (const auto& entry : model.subsystems) {
        const auto& subsystem = entry.second;
        if (subsystem.code.empty() || subsystem.name.empty() || subsystem.meaning.empty())
            diagnostics.add("SPEC005", subsystem.source, "设备编码、名称和含义不能为空");
    }
    for (const auto& entry : model.functions) {
        const auto& module = entry.second;
        if (module.code.empty() || module.name.empty())
            diagnostics.add("SPEC005", module.source, "功能编码和名称不能为空");
    }
}

void check_requirement_titles(const Model& model, Diagnostics& diagnostics) {
    std::vector<const Requirement*> input_order;
    for (const auto& entry : model.requirements) input_order.push_back(&entry.second);
    std::stable_sort(input_order.begin(), input_order.end(), [](const Requirement* left, const Requirement* right) {
        if (left->source.file != right->source.file) return left->source.file < right->source.file;
        return left->source.record < right->source.record;
    });

    std::set<std::string> names;
    for (const Requirement* requirement : input_order) {
        if (!names.insert(requirement->name).second)
            error(diagnostics, *requirement, "需求名称", "DATA006", "重复定义：需求名称");
    }
}

}  // namespace

void Validator::validate(const Model& model, Diagnostics& d) {
    check_dictionary_labels(model, d);
    check_requirement_titles(model, d);
    for (const auto& entry:model.variables) {
        const auto& v=entry.second;
        check_quantity(d,v,"变量名称",v.name,v.meaning,v.dtype,v.arr);
    }
    for (const auto& entry:model.parameters) {
        const auto& p=entry.second;
        check_quantity(d,p,"参数名称",p.name,p.meaning,p.dtype,p.arr);
        if (model.variables.count(p.name)!=0)
            error(d,p,"参数名称","VAL012","变量和参数不能重名："+p.name);
    }
    for (const auto& entry:model.interfaces) {
        const auto& i=entry.second;
        if (model.subsystems.count(i.tx)==0) error(d,i,"发送方","VAL001","发送方未在设备字典定义："+i.tx);
        if (model.subsystems.count(i.rx)==0) error(d,i,"接收方","VAL001","接收方未在设备字典定义："+i.rx);
        required(d,i,"变量含义",i.meaning);
        if (model.variables.count(i.var)==0) error(d,i,"变量名称","VAL003","接口变量未定义："+i.var);
    }
    for (const auto& entry:model.requirements) {
        const auto& r=entry.second;
        required(d,r,"需求名称",r.name); required(d,r,"需求解释",r.text);
        required(d,r,"表达式",r.expr);
        if (model.functions.count(r.mod)==0) error(d,r,"功能编号","VAL002","功能编号未定义："+r.mod);
        if (!r.sys.empty() && model.subsystems.count(r.sys)==0) error(d,r,"sys","VAL002","子系统归属未定义："+r.sys);
        for (int id:r.references.requirements) {
            if (model.requirements.count(id)==0) error(d,r,"表达式","VAL003","引用需求不存在：R"+std::to_string(id));
            else if (id==r.id) error(d,r,"表达式","VAL004","需求不能引用自身");
        }
    }
    check_cycles(model,d);
}
}  // namespace reqviz
