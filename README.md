# CSV 转 DOT

这是一个 Windows C++11 命令行工具，用于把项目的接口、需求、变量和参数 CSV，以及 Markdown 业务字典，转成子系统交联总图和需求关系图。程序按表头识别 CSV，业务检查放在独立的 `Validator` 模块中。输出为 DOT，可用 Graphviz 转成 PNG。首版已用 EMU、泵站和温室三套数据验证。编译和运行步骤见 [编译指令.txt](编译指令.txt)。

同一类 CSV 可以拆成多份文件。

## 运行项目自己的 EMU 数据

项目根目录的 `input/` 包含 EMU 的接口、参数、需求、变量四份 CSV 和 `EMU_数据规范.md`。在项目根目录打开 Windows PowerShell，确认 MinGW-w64 的 `g++` 和 `mingw32-make` 可用。

```powershell
mingw32-make -j2 BUILD_DIR=build-demo
.\build-demo\reqviz.exe --input '.\input' --output '.\output\emu'
```

上述命令将两份 DOT 写到 `output\emu`。换用其他数据时，让 `--input` 指向数据目录。CSV 支持 UTF-8 和 GBK，Markdown 字典用 UTF-8。目录中有多份 Markdown 时，用 `--spec` 指定字典。输出目录与输入目录分开。

现有 EMU 需求表没有 `sys` 列，需求图按「当前数据集」生成，文件名为 `requirements_current.dot`。

生成 DOT 前会检查必填字段、编号、接口端点、表达式及引用、需求循环和输出路径。业务检查由主流程调用独立的 [Validator](src/validator.h) 完成，CSV 和 MD 读取仍由 input 模块负责。数据错误可定位到相关文件和字段。

需求图按表达式中已识别的变量和参数连线。遇到普通未登记名称时直接跳过该名称的连线，原表达式和备注照常显示。表达式语法、数组和下标、明确的需求编号引用仍按原规则检查。

## 用 render.cmd 生成 PNG

`render.cmd` 调用项目内 `tools/graphviz/Graphviz-16.1.1-win64/bin/dot.exe` 渲染已有的 DOT。每次调用处理一份 DOT。第一个参数是输入 DOT 路径，第二个参数可指定 PNG 路径。省略第二个参数时，PNG 写在 DOT 旁边，与 DOT 同名。例如以下两条分别生成总图和需求图的 PNG。

```powershell
.\render.cmd '.\output\emu\system_connections.dot'
.\render.cmd '.\output\emu\requirements_current.dot'
```

可整段复制 [编译指令.txt](编译指令.txt) 到 PowerShell，完成编译、DOT 生成和 PNG 渲染。运行 PNG 阶段需要完整的 `tools\graphviz` 目录。

从 GitHub 下载源码后，生成 DOT 仍可直接使用上面的编译和运行命令。本地 Graphviz 工具包由 `.gitignore` 排除。需要用 `render.cmd` 生成 PNG 时，将完整工具包放到 `tools/graphviz`，保持上面的目录结构。

## 模块分工

`读取 CSV / MD → 提取需求引用 → 业务检查 → 建图 → 输出 DOT → 可选渲染 PNG`

| 模块 | 职责 |
|---|---|
| [main.cpp](src/main.cpp) | 读取命令行参数，按顺序调用读入、引用提取、检查、建图和写入。 |
| [input](src/input.cpp) | 识别 CSV 表头和编码，读取 Markdown 字典，将数据装入 `Model`。 |
| [Validator](src/validator.cpp) | 检查已读入的数据是否符合业务规则，包括接口端点、变量引用、必填内容和需求循环。 |
| [path](src/path.cpp) | 处理 Windows 中文路径、目录遍历和文件读写。 |
| [model.h](src/model.h) | 定义需求、接口、参数、变量和字典等业务数据。 |
| [graph.h](src/graph.h) | 定义图的节点、边、分组和建图接口。 |
| [system_graph.cpp](src/system_graph.cpp) | 按发送方和接收方汇总接口，生成子系统交联总图。 |
| [requirement_graph.cpp](src/requirement_graph.cpp) | 从需求表达式提取引用，按功能和子系统组织需求图。 |
| [dot_writer](src/dot_writer.cpp) | 按模板把图写成 DOT，处理标签转义、布局和样式。 |

例如，CSV 行列与表头不一致，由 `input` 报读入错误。接口变量未在变量表登记，由 `Validator` 报业务错误。

项目范围和当前验证见 [项目目标](md/PROJECT.md) 和 [交接](md/SESSION_HANDOFF.md)。详细需求来源见 [best/README.md](best/README.md)。
