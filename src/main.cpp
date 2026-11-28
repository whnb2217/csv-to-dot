#include "dot_writer.h"
#include "graph.h"
#include "input.h"
#include "validator.h"

#include <exception>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

namespace {
namespace fs = reqviz;

struct Options {
    fs::Path input, output;
    fs::LoadOptions load;
};

void usage(std::ostream& out) {
    out << "reqviz: 从 CSV 和 MD 生成业务关系图\n"
        << "  reqviz --input <数据目录> --output <输出目录> [可选参数]\n"
        << "可选参数：--spec <MD文件> --encoding auto|gbk|utf-8\n";
}

std::vector<std::string> arguments() {
    std::vector<std::string> result;
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!wide) return result;
    for (int i = 1; i < count; ++i) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        if (size <= 0) {
            result.clear();
            break;
        }
        std::string value(static_cast<std::size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, &value[0], size, nullptr, nullptr);
        value.pop_back();
        result.push_back(value);
    }
    LocalFree(wide);
    return result;
}

bool parse(const std::vector<std::string>& args, Options& options) {
    std::set<std::string> used;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& key = args[i];
        if (!used.insert(key).second) {
            std::cerr << "重复选项：" << key << '\n';
            return false;
        }
        if (key != "--input" && key != "--output" &&
            key != "--spec" && key != "--encoding") {
            std::cerr << "未知选项：" << key << '\n';
            return false;
        }
        if (++i >= args.size() || args[i].compare(0, 2, "--") == 0) {
            std::cerr << "选项缺少值：" << key << '\n';
            return false;
        }
        const std::string& value = args[i];
        if (value.empty()) return false;
        if (key == "--input") options.input = fs::Path(value);
        else if (key == "--output") options.output = fs::Path(value);
        else if (key == "--spec") options.load.spec = fs::Path(value);
        else options.load.encoding = value;
    }
    if (options.input.empty() || options.output.empty()) return false;
    const auto& encoding = options.load.encoding;
    return encoding.empty() || encoding == "auto" || encoding == "gbk" || encoding == "utf-8";
}

int run(const Options& options) {
    const fs::Path input = fs::weakly_canonical(options.input);
    const fs::Path output = fs::weakly_canonical(options.output);
    if (fs::path_within(output, input) || fs::path_within(input, output)) {
        std::cerr << "[OUT001] 输出目录不能与输入目录重叠\n";
        return 1;
    }

    fs::Model model;
    fs::Diagnostics diagnostics;
    if (fs::DataLoader::load(input, model, diagnostics, options.load)) {
        fs::collect_requirement_references(model, diagnostics);
        fs::Validator::validate(model, diagnostics);
    }
    for (const auto& entry : diagnostics.entries())
        std::cerr << fs::format_diagnostic(entry) << '\n';
    if (diagnostics.has_errors()) {
        std::cerr << "准入检查未通过，未生成新图。\n";
        return 1;
    }
    std::cout << "准入检查通过。\n"
              << "子系统：" << model.subsystems.size() << "\n需求：" << model.requirements.size()
              << "\n参数：" << model.parameters.size() << "\n变量：" << model.variables.size()
              << "\n接口：" << model.interfaces.size() << '\n';
    if (fs::path_within(fs::weakly_canonical(fs::Path(model.spec_path)), output)) {
        std::cerr << "[OUT001] 输出目录不能包含 MD 规范文件\n";
        return 1;
    }
    std::vector<fs::Graph> graphs;
    if (!model.interfaces.empty())
        graphs.push_back(fs::build_system_graph(model));
    fs::append_requirement_graphs(model, graphs);
    if (graphs.empty()) {
        std::cerr << "[DATA001] 没有需求或接口数据可供出图\n";
        return 1;
    }
    fs::Diagnostics write_diagnostics;
    const auto files = fs::DotWriter::write_all(graphs, output, write_diagnostics);
    for (const auto& entry : write_diagnostics.entries())
        std::cerr << fs::format_diagnostic(entry) << '\n';
    for (const auto& file : files)
        std::cout << "已生成：" << file.u8string() << '\n';
    return write_diagnostics.has_errors() ? 1 : 0;
}

}  // namespace

int main() {
    struct ConsoleUtf8 {
        const UINT previous = GetConsoleOutputCP();
        ConsoleUtf8() { SetConsoleOutputCP(CP_UTF8); }
        ~ConsoleUtf8() { if (previous != 0) SetConsoleOutputCP(previous); }
    } console;
    try {
        const auto args = arguments();
        if (args.size() == 1 && args[0] == "--help") {
            usage(std::cout);
            return 0;
        }
        Options options;
        if (!parse(args, options)) {
            usage(std::cerr);
            return 2;
        }
        return run(options);
    } catch (const std::exception& error) {
        std::cerr << "[IO003] 错误：" << error.what() << '\n';
        return 1;
    }
}
