#include "reqviz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

typedef struct {
    const char *input, *output, *spec, *encoding;
} Options;

static void usage(FILE *stream)
{
    fputs("reqviz: 从 CSV 和 MD 生成业务关系图\n"
          "  reqviz --input <数据目录> --output <输出目录> [可选参数]\n"
          "可选参数：--spec <MD文件> --encoding auto|gbk|utf-8\n", stream);
}

static bool parse_options(int argc, char *argv[], Options *options)
{
    for (int i = 1; i < argc; ++i) {
        const char *key = argv[i];
        const char **selected;
        if (strcmp(key, "--input") == 0) selected = &options->input;
        else if (strcmp(key, "--output") == 0) selected = &options->output;
        else if (strcmp(key, "--spec") == 0) selected = &options->spec;
        else if (strcmp(key, "--encoding") == 0) selected = &options->encoding;
        else {
            fprintf(stderr, "未知选项：%s\n", key);
            return false;
        }
        if (*selected) {
            fprintf(stderr, "重复选项：%s\n", key);
            return false;
        }
        if (++i >= argc || strncmp(argv[i], "--", 2) == 0) {
            fprintf(stderr, "选项缺少值：%s\n", key);
            return false;
        }
        if (!*argv[i]) return false;
        *selected = argv[i];
    }
    if (!options->input || !options->output) return false;
    if (!options->encoding) options->encoding = "auto";
    return strcmp(options->encoding, "auto") == 0 ||
           strcmp(options->encoding, "gbk") == 0 ||
           strcmp(options->encoding, "utf-8") == 0;
}

static void print_diagnostics(const Diagnostics *diagnostics)
{
    for (size_t i = 0; i < diagnostics->len; ++i) {
        const Diagnostic *entry = &diagnostics->data[i];
        const SourceLocation location = entry->location;
        fputs(rv_text(location.file), stderr);
        if (location.line) fprintf(stderr, ":%zu", location.line);
        fprintf(stderr, " [%s] 错误: ", entry->code);
        const char *text = entry->message;
        while (*text) {
            const size_t length = strcspn(text, "\n\r\t");
            fwrite(text, 1, length, stderr);
            text += length;
            if (!*text) break;
            switch (*text++) {
            case '\n': fputs("\\n", stderr); break;
            case '\r': fputs("\\r", stderr); break;
            case '\t': fputs("\\t", stderr); break;
            }
        }
        if (location.record) {
            fprintf(stderr, "（CSV记录 %zu", location.record);
            if (location.column) fprintf(stderr, "，第 %zu 列", location.column);
            fputs("）", stderr);
        }
        fputc('\n', stderr);
    }
}

static int run(const Options *options)
{
    const char *error = NULL;
    const char *input = rv_canonical(options->input, &error);
    const char *output = input ? rv_canonical(options->output, &error) : NULL;
    if (!output) {
        fprintf(stderr, "[IO003] 错误：%s\n", rv_text(error));
        return 1;
    }
    if (rv_path_within(output, input) || rv_path_within(input, output)) {
        fputs("[OUT001] 输出目录不能与输入目录重叠\n", stderr);
        return 1;
    }
    Model model = {0};
    Diagnostics diagnostics = {0};
    if (rv_load(input, rv_text(options->spec), options->encoding, &model, &diagnostics)) {
        rv_collect_references(&model, &diagnostics);
        rv_validate(&model, &diagnostics);
    }
    print_diagnostics(&diagnostics);
    if (diagnostics.len) {
        fputs("准入检查未通过，未生成新图。\n", stderr);
        return 1;
    }
    printf("准入检查通过。\n子系统：%zu\n需求：%zu\n参数：%zu\n变量：%zu\n接口：%zu\n",
           model.subsystems.len, model.requirements.len, model.parameters.len,
           model.variables.len, model.interfaces.len);

    const char *spec = rv_canonical(rv_text(model.spec_path), &error);
    if (!spec) {
        fprintf(stderr, "[IO003] 错误：%s\n", rv_text(error));
        return 1;
    }
    if (rv_path_within(spec, output)) {
        fputs("[OUT001] 输出目录不能包含 MD 规范文件\n", stderr);
        return 1;
    }

    GraphVec graphs = {0};
    if (model.interfaces.len) {
        Graph graph = rv_build_system_graph(&model);
        RV_PUSH(graphs, graph);
    }
    rv_append_requirement_graphs(&model, &graphs);
    if (!graphs.len) {
        fputs("[DATA001] 没有需求或接口数据可供出图\n", stderr);
        return 1;
    }
    Diagnostics write_diagnostics = {0};
    const StrVec files = rv_write_graphs(&graphs, output, &write_diagnostics);
    print_diagnostics(&write_diagnostics);
    for (size_t i = 0; i < files.len; ++i) printf("已生成：%s\n", files.data[i]);
    return write_diagnostics.len ? 1 : 0;
}

static int execute(int argc, char *argv[])
{
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        usage(stdout);
        return 0;
    }
    Options options = {0};
    if (!parse_options(argc, argv, &options)) {
        usage(stderr);
        return 2;
    }
    return run(&options);
}

#ifdef _WIN32
int main(void)
{
    if (atexit(rv_cleanup) != 0) return EXIT_FAILURE;
    int argc = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!wide) {
        usage(stderr);
        return 2;
    }
    char **argv = rv_alloc((size_t)argc * sizeof *argv);
    int i = 1;
    while (i < argc) {
        argv[i] = rv_utf8_from_wide(wide[i], NULL);
        if (!argv[i]) break;
        ++i;
    }
    LocalFree(wide);
    if (i < argc) {
        usage(stderr);
        return 2;
    }
    const UINT previous = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    const int status = execute(argc, argv);
    if (previous) SetConsoleOutputCP(previous);
    return status;
}
#else
int main(int argc, char *argv[])
{
    if (atexit(rv_cleanup) != 0) return EXIT_FAILURE;
    return execute(argc, argv);
}
#endif
