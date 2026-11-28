# connection/5 下一会话工作交接

## 1. 这份文档的用途

本文件用于下一会话继续开发 `D:\lib\tinghua\relation exhibition\connection\5`。

请先完整阅读本文件，再读代码。当前目录经历过多种方案讨论，不能仅根据现有文件判断最终目标。

最重要的三条：

1. `D:\lib\tinghua\relation exhibition\connection\4\subsystem-relation-agent-system-final\output\emu` 是最终图面模板，**只读，不得修改**。
2. 目标是精简、清晰、可扩展的 C++11 后端，**不是把业务图降级成普通 `uid/text/links` 连线图**。
3. Git 完全由用户本人管理。AI 不执行 `git init/add/commit/push/reset/rebase`，不改写历史。

---

## 2. 当前真实状态：重构中间态，不是稳定交付版

`connection/5` 曾经有一个可工作的 C++11 后端，并通过了当时验证。但随后进行过一次“最小通用 CSV → DOT”实验，当前处于混合状态：

- 旧的业务模块大部分仍在；
- 新增过 `src/csv.h/.cpp`、`src/graph.h/.cpp`；
- `src/main.cpp` 和 `src/dot_writer.cpp` 被改成过通用连线图思路；
- 通用连线图方案已经暂停，不应继续作为最终方向；
- 尚未按本文件的最终架构完成整理；
- 当前 `build/` 中的旧 EXE 和测试记录不能直接代表当前源码状态。

下一会话首先按目标架构整理源码，不要把当前中间态称为完成版，也不要直接沿用通用连线图实现覆盖业务模板。

之前已经复制好的本地 Graphviz 和 `render.cmd` 可以保留。

---

## 3. 产品目标与边界

### 当前目标

做一个本地、轻量、模块清晰的 C++11 后端：

```text
读取用户提供的 CSV 和必要的 MD 业务字典
→ 识别数据角色
→ 形成内存业务数据
→ 分析明确关系
→ 生成两类业务 DOT
→ 可选调用本地 Graphviz 生成 PNG
```

### 第一版不做

- 桌面前端、Web、HTTP API、数据库、认证、云部署；
- AI 理解任意自然语言、AI 猜测业务关系；
- INI 配置体系；
- 追溯 JSON、SHA-256 快照、Git 复现脚本；
- 与图结构无关的深度数值证明、单位证明和业务合理性证明；
- 提前建设复杂插件框架、JSON 进程协议或大型配置系统。

### 已明确的新输入要求

原始母版文档固定四份 CSV，但用户最新要求是：**文件名和文件数量不能固定，可能有六七个 CSV。**

这是对母版协议的新扩展，不要再把固定四表当成不可改变的规则。

通用性不是“任意表格自动猜图”，而是：

- 文件数量可变；
- 文件名可变；
- 根据表头识别数据角色；
- 同角色多文件可以汇总并检查冲突；
- 明确字段和表达式决定关系；
- 无法识别的表明确报错，不猜测、不静默忽略。

---

## 4. 最终模板是不可破坏的输出契约

只读模板目录：

```text
D:\lib\tinghua\relation exhibition\connection\4\subsystem-relation-agent-system-final\output\emu
```

其中包括：

```text
system_connections.dot / .png
requirements_current.dot / .png
traceability.json（母版产物，不要求新版继续生成）
```

### 模板一：子系统交联总图

必须保留：

- 子系统卡片；
- 子系统名称和中文含义；
- 方向严格为发送方 → 接收方；
- 同一路由聚合为一条边，但保留全部接口信息；
- 双向接口保留两个方向；
- 当前模板的文字、结构、配色和布局风格。

### 模板二：需求、参数和变量关系图

必须保留：

- 左侧参数、中间需求、右侧变量；
- 需求按功能模块分组；
- 有显式 `sys` 时按子系统范围分图；缺失时使用中性的“当前数据集”，不能擅自归为 EMU；
- 参数和变量指向需求；
- 需求依赖方向和条件虚线；
- 节点中的名称、含义、表达式、备注和已有默认值；
- 跨范围引用的上下文节点；
- 当前模板的文字、结构、配色和布局风格。

判断后续重构是否成功，不能只看“能生成 DOT”，必须验证这些业务信息和模板结构没有丢失。

---

## 5. 推荐的第一版架构

```text
main.cpp
    │ 只负责主控和流程编排
    ▼
input.h/.cpp
    │ CSV/MD 读取、编码、角色识别、数据加载
    ▼
model.h
    │ 轻量内存业务结构
    ▼
graph.h
    │ 公共图结构和两个建图入口
    ├───────────────┐
    ▼               ▼
system_graph.cpp  requirement_graph.cpp
    │               │
    └───────┬───────┘
            ▼
dot_writer.h/.cpp
    │ 保持 output/emu 模板
    ▼
DOT
    │ 可选
    ▼
render.cmd + tools/graphviz/
    │
    ▼
PNG
```

辅助模块：

```text
path.h/.cpp  文件、目录、中文路径、输入输出重叠保护
```

### 模块职责表

| 模块 | 职责 | 不应该负责 |
|---|---|---|
| `main.cpp` | 参数、调用顺序、错误展示、退出码 | CSV 规则、表达式、排版 |
| `input.h/.cpp` | CSV/MD 读取、角色识别、形成 Model | 图中颜色、Graphviz |
| `model.h` | 保存子系统、功能、接口、需求、参数、变量及来源 | 文件读取、DOT 输出 |
| `graph.h` | 图节点、边、分组、接口信息和建图接口 | 文件路径、控制台输出 |
| `system_graph.cpp` | 子系统节点、接口方向、路由聚合 | 需求表达式 |
| `requirement_graph.cpp` | 需求图、表达式引用、功能分组、sys 分图 | 接口总图、系统文件操作 |
| `dot_writer.h/.cpp` | 按最终模板序列化并写出 DOT | 判断业务关系 |
| `path.h/.cpp` | 操作系统路径和文件适配 | 业务对象和图关系 |
| `render.cmd` | 调用项目内 `dot.exe` | CSV、Model、校验 |

原则：**合并文件，但不混淆职责；精简代码，但不删除生成模板所必需的步骤。**

---

## 6. 为什么仍需要轻量 `model.h`

`Model` 不是 AI 模型、数据库或磁盘文件，而是程序运行时的内存业务数据。

CSV 读出来最初只是字符串和列号，但后续需要明确对象：

```text
Requirement：name、mod、expr、text、note、sys、来源
Parameter：name、meaning、def、unit、来源
Variable：name、meaning、unit、来源
Interface：tx、rx、var、meaning、来源
Subsystem / FunctionModule：编码、名称、含义
```

如果没有统一业务结构，`graph` 将被迫处理原始列号、不同表头、MD 字典和字符串映射，反而更复杂。

建议：

- 保留轻量 `model.h`；
- 不必建设厚重的 `model.cpp` 层；
- Model 不知道颜色、坐标、Graphviz、控制台和前端；
- 领域对象与图对象继续分开，不为了少一个结构把它们强行合并。

---

## 7. 表达式分析不能删除，但可以内聚

有关系式不等于程序已经知道如何连线。

例如：

```text
abs(Var02+Var03-Var01)<=Par01*Var01
```

程序必须提取：

```text
变量：Var01、Var02、Var03
参数：Par01
```

才能形成指向当前需求的边。

又如：

```text
R1 && R2
```

需要形成需求依赖关系。

因此：

- 表达式引用提取是必要能力；
- 不需要证明控制算法、单位或业务合理性；
- 第一版可放在 `requirement_graph.cpp` 内部；
- 如果表达式语法变复杂、测试增多或其他模块也需要，再拆成 `expression.h/.cpp`；
- 不要恢复成与出图无关的大型校验体系。

未来增加 `validator` 时，应放在 `input → Model` 与 `graph` 之间，复用明确的引用信息，不影响 DOT 模板。

---

## 8. 两个建图模块的明确规则

### `system_graph.cpp`

输入：设备字典和接口数据。

规则：

```text
设备 → 子系统节点
接口发送方 → 接口接收方
同一路由聚合，保留每条接口的文字
```

### `requirement_graph.cpp`

输入：需求、参数、变量、功能字典和表达式。

规则：

- 每条需求形成需求节点；
- 按 `mod` 功能分组；
- 按显式 `sys` 分图；
- 从表达式提取直接参数、变量和需求依赖；
- 参数、变量指向需求；
- `R` 引用形成需求依赖边；
- 跨范围引用以 context 节点保留原始身份；
- 保留模板需要的全部显示字段；
- 未知归属保持中性，不猜测。

第一版建议文件：

```text
main.cpp
input.h/.cpp
path.h/.cpp
model.h
graph.h
system_graph.cpp
requirement_graph.cpp
dot_writer.h/.cpp
render.cmd
tools/graphviz/
```

不要为了少文件重新合并两个建图规则；它们的数据、复杂度和错误定位都不同。

---

## 9. 输入模块的最小通用化方式

不要按固定文件名加载，改为：

```text
扫描输入目录第一层 CSV
→ 读取表头
→ 按明确表头特征识别角色
→ 调用对应字段映射
→ 同角色数据汇总
→ 形成统一 Model
```

可识别的角色包括：

- 需求：原始英文 `id,name,mod,crit,src,expr,text,note`，或当前中文需求表头；
- 参数：参数编号、参数名称、单位、数据类型等；
- 变量：变量编号、变量名称、单位、数据类型等；
- 接口：发送方、接收方、变量名称等；
- MD：设备、功能、关键度、来源、外部符号及历史变量字典。

处理原则：

- 同角色多文件允许存在，但编号、名称和引用冲突必须报告；
- 缺少生成目标图所必需的数据时明确报错；
- 不支持的表头明确说明需要新增适配规则；
- 不靠关键词猜任意自然语言；
- 不要求每个 CSV 独立生成一张图，输出仍由业务关系决定。

---

## 10. 校验与后续扩展

第一版只保留与出图直接相关的必要检查：

- 必需字段是否存在；
- 编号或 UID 是否重复；
- 接口发送方、接收方是否已定义；
- 参数、变量、需求引用是否存在；
- 表达式能否提取所需关系；
- 非法循环依赖；
- 输出路径是否会破坏输入。

可以暂不做：

- 数值上下限证明；
- 数组默认值深度校验；
- 单位一致性证明；
- 外部条件业务逻辑证明；
- 复杂严格模式。

未来扩展顺序：

```text
input → Model → validator → graph → dot_writer
```

新校验模块不应知道 CSV 文件怎么读，也不应知道 DOT 怎么写。

---

## 11. 为前后端解耦预留的正确边界

`main` 只主控。业务模块不得：

```cpp
std::cout
std::cerr
exit(...)
```

应由模块返回结果或错误，由入口决定如何显示。

后续可把主控流程提取为：

```cpp
Result generate(const Options& options);
```

从而形成：

```text
CLI ─┐
GUI ─┼── generate() → 后端核心
Web ─┘
```

DOT 最好分成两种能力：

```cpp
std::string serialize_graph(const Graph& graph);
bool write_graph(const Graph& graph, const Path& output);
```

这样前端以后可以直接取得 DOT 文本，不必先落盘。

如果未来需要结构化问题定位，可使用小型 `Issue`：

```cpp
struct Issue {
    std::string code;
    std::string file;
    std::size_t line;
    std::string message;
};
```

不需要提前建设大型诊断框架或 JSON 进程协议。

---

## 12. C++11 与源码组织

明确使用 **C++11**，不是 C11、C17 或 C++17。

- 源文件是 `.cpp`，不是 `.c`；
- `.h` 是头文件；
- 使用哪个标准由编译参数 `-std=c++11` 决定，不由后缀决定；
- 不依赖 `std::filesystem`、`std::string_view`、`std::from_chars`；
- 不引入 Boost 或其他第三方 C++ 源码库；
- `path.h/.cpp` 已承担 C++11 路径和 Unicode 文件适配。

选择 C++11 的原因：兼容范围较广，同时保留 `std::string/map/vector` 等适合本项目的数据结构。不要改成纯 C，否则字符串、映射和内存管理会显著增加代码量和风险。

直接编译形式：

```bash
g++ -std=c++11 -Isrc src/*.cpp -static-libstdc++ -static-libgcc -lshell32 -o build/reqviz-direct.exe
```

但当前处于重构中间态，必须先整理源码再执行，不能用旧 EXE 代替当前验证。

---

## 13. 本地 Graphviz 与 `render.cmd`

`render.cmd` 是本次新加的 Windows 批处理入口，不是业务核心。

当前已有：

```text
render.cmd
tools/dependencies.json
tools/graphviz/Graphviz-16.1.1-win64/
```

本地包：

- Graphviz 16.1.1；
- 完整便携目录，约 22 MB；
- 包含 `dot.exe`、DLL、插件和配置；
- 不要只复制 `dot.exe`；
- 原 ZIP SHA-256：`72b1f3a9a1fd3f6e726478c1e044a95483a8fbddec13ba2fb395438d75d001b4`；
- 版本和官方来源见 `tools/dependencies.json`。

使用：

```powershell
.\render.cmd "输出目录\system_connections.dot"
.\render.cmd "输入.dot" "输出.png"
```

环境边界：

- 只调用项目内 Graphviz，不读取系统 PATH 中的其他版本；
- 不需要安装 Graphviz、Python、Git 或 C++ 编译器；
- 中文和空格路径已实测；
- 必须保持 `render.cmd` 与 `tools/graphviz` 的相对目录；
- 当前包仅面向 Windows x64；
- Windows 7、32 位系统、Linux、macOS 未验证；
- 输出目录必须可写；
- DOT 中的 `Microsoft YaHei` 字体在不同平台渲染效果可能不同。

核心生成 DOT 时不依赖 Graphviz；删除渲染附件不应影响核心检查和 DOT 生成。

---

## 14. DLL 和系统兼容边界

当前 Windows 后端采用：

```text
-static-libstdc++
-static-libgcc
```

实际导入表未包含：

```text
libstdc++-6.dll
libgcc_s_seh-1.dll
libwinpthread-1.dll
```

但仍然依赖：

```text
KERNEL32.dll
SHELL32.dll
api-ms-win-crt-*.dll
```

`api-ms-win-crt-*` 属于 Microsoft UCRT：

- 正常 Windows 10/11 通常自带；
- Windows 7 可能需要相应系统更新或运行库支持；
- 不要从第三方网站随机下载单个 DLL；
- 当前 EXE 为 Windows x64，不能直接用于 32 位 Windows；
- 没有实际验证过 Windows 7、Linux、macOS、GCC 9.2/13.2。

不要声称“完全不依赖 DLL”或“任何电脑无需任何环境”。

正确区分：

- 编译源码：需要 C++ 编译器；
- 运行已编译 EXE：不需要编译器、Python、Git；
- 仅生成 DOT：不需要 Graphviz；
- DOT 转 PNG：使用项目内 Graphviz。

---

## 15. 已有验证证据与失效范围

在此前稳定的 C++11 后端状态下，曾实际完成：

- 干净构建；
- `-Werror` 严格构建；
- 33 项 CLI 测试通过；
- UTF-8、GBK、混合编码；
- 中文和空格路径；
- 相对/绝对路径、多级输出目录；
- Windows junction 重叠保护；
- 无编译器 PATH 的运行；
- pump 和原 GBK EMU 的 DOT 生成；
- 本地 Graphviz 生成并实际查看 pump PNG。

这些结果属于**通用连线图实验之前的稳定状态**，不能自动当作当前混合源码的验证结果。

完成本轮目标架构整理后，必须重新构建和验证。

---

## 16. Git 约束

用户明确要求自己逐版管理 Git。

AI 可以读取代码和必要的只读状态，但不得主动：

- 初始化仓库；
- 暂存或提交；
- 推送；
- 回退或清理用户工作；
- 改写历史；
- 创建远端。

`connection/5` 当前没有 `.git`，不要创建。

`connection/4` 中的仓库和 output 只作为参考，不能修改、清理或重置。

---

## 17. 下一会话建议执行顺序

1. 阅读本文件，并实际查看 `connection/4/.../output/emu` 的两张 PNG。
2. 确认不修改模板目录和母版。
3. 清理当前通用连线图实验造成的混合状态，但不要恢复成原来过度拆分的架构。
4. 按本文件确定 `main/input/path/model/graph/system_graph/requirement_graph/dot_writer` 边界。
5. 先实现最小主控和输入链路，再实现两类建图，最后接模板输出。
6. 输入按表头识别角色，取消固定文件名和数量限制。
7. 表达式只做必要引用提取，不建设深度业务证明体系。
8. 保持 `output/emu` 的字段、结构、方向和样式。
9. 每完成一个一致的小阶段，进行必要的编译和定点验证；不要无意义反复跑全量测试。
10. 最终执行 C++11 干净构建、`-Werror`、真实 CSV/MD 出图、本地 PNG 渲染，并核对模板。
11. 将修改和验证结果交给用户，由用户自行决定 Git 版本。

---

## 18. 最终验收清单

### 功能

- [ ] 任意数量的已知角色 CSV 能按表头识别。
- [ ] 无法识别的输入有明确错误，不猜测。
- [ ] 子系统交联总图方向、聚合和信息完整。
- [ ] 需求图参数/变量/需求关系正确。
- [ ] 功能分组和 sys 分图正确，未知归属保持中性。
- [ ] 表达式必要引用正确提取。

### 模板

- [ ] `output/emu` 未被修改。
- [ ] 两类图字段、结构、配色和布局保持。
- [ ] 参数左、需求中、变量右。
- [ ] 备注、表达式和已有默认值没有丢失。

### 工程

- [ ] `main` 只做主控。
- [ ] 业务模块不直接操作控制台或前端。
- [ ] C++11 干净构建和严格构建通过。
- [ ] 中文路径、GBK、输出重叠保护通过。
- [ ] DOT 不依赖 Graphviz。
- [ ] 本地 PNG 渲染通过。
- [ ] 未把未实测平台宣称为已支持。
- [ ] 未执行任何未经用户授权的 Git 写操作。

核心原则：

> 以 `output/emu` 为不可破坏的输出契约，以 `main` 主控、模块分责、输入可扩展、业务与渲染分离为实现方向。删文件不删必要能力，合并模块不混淆职责，先保证功能与模板，再做轻量化和性能优化。

---

## 19. 路径、包容性与迁移性补充

### `render.cmd` 当前是否写死电脑路径

没有写死 `D:\lib\tinghua` 或某个用户目录。当前使用：

```bat
set "ROOT=%~dp0"
set "DOT_EXE=%ROOT%tools\graphviz\Graphviz-16.1.1-win64\bin\dot.exe"
```

`%~dp0` 表示脚本自身所在目录，因此把完整工程移动到其他目录或其他盘符后，脚本会重新以新位置查找 Graphviz。

这里的限制是：

- `Graphviz-16.1.1-win64` 是项目内的版本化相对目录，不是电脑绝对路径；升级或改名时要同步修改脚本。
- 必须整体移动 `render.cmd` 和 `tools/graphviz`，不能只复制脚本或 `dot.exe`。
- 仍然受 Windows 批处理、Windows x64、UCRT、字体和输出权限限制。
- 已检查当前 `render.cmd`、`Makefile`、`src/`、依赖记录和 Graphviz `config8`，未发现当前电脑的绝对业务路径；`best/README.md` 中的绝对路径只是文档参考位置，不是程序配置。

### 各模块必须遵守的路径规则

1. **输入与输出路径只来自用户参数或明确的测试临时目录**，不得在业务源码中写死 `D:\...`、用户名或当前机器目录。
2. **项目资源使用项目根目录或模块自身位置推导**，不能依赖启动命令时所在目录。脚本可借鉴 `%~dp0`；C++ 测试以测试文件位置推导根目录。
3. **路径拼接统一经过 `path` 模块**，不要在不同模块中分别用 `/`、`\` 和字符串随意拼接，避免 Windows/POSIX 分歧。
4. **业务模块只接收 `Path` 或数据，不知道盘符和安装目录**。`input/graph/dot_writer` 不应包含机器特定路径。
5. **生成文件名由输入名称安全派生**，处理中文、空格、大小写冲突和非法文件名字符；不能直接拼接未经检查的用户文字。
6. **输入与输出保持隔离**，继续使用规范化和重叠检查，避免移动目录后误覆盖原始 CSV/MD。
7. **外部程序只通过明确的项目内相对路径或用户指定路径调用**，不能假定系统 PATH 中存在 Graphviz、Python、GCC 或 Git。
8. **系统资源不能写死系统目录**。Windows 系统库和 UCRT 由操作系统提供，不要复制成 `C:\Windows\...` 的固定依赖。
9. **字体也是迁移条件**。当前 DOT 使用 `Microsoft YaHei`；目标机器没有该字体时，需要可配置字体或明确替代策略，不能默认所有平台效果一致。
10. **文档中的示例路径与程序路径分离**。示例可以使用当前绝对路径帮助理解，但实际配置、构建和运行不得依赖这些文字。

### 整体迁移时需要携带的内容

```text
后端 EXE 或完整源码
render.cmd（需要 PNG 时）
tools/graphviz/（需要 PNG 时，完整目录）
tools/dependencies.json
用户自己的 CSV/MD
README 中的使用说明
```

如果只迁移后端 EXE，仍可检查和生成 DOT；如果还需要 PNG，必须同时迁移完整 Graphviz 目录。

### 换电脑后的最小验证

1. 将整个工程复制到另一盘符或另一台兼容电脑，路径最好包含中文和空格。
2. 确认原电脑目录可以不存在，程序不回去读取原路径。
3. 用相对路径和绝对路径各检查一次输入。
4. 在新的输出目录生成 DOT，确认没有覆盖输入。
5. 用 `render.cmd` 生成 PNG，确认找到的是新目录内的 Graphviz。
6. 在不包含 Graphviz、GCC、Git 的 PATH 下重复运行，确认没有隐藏的系统工具依赖。
7. 检查中文、字体、UCRT、32/64 位和 Windows 版本；未实际运行前仍标记为未验证。

结论：**当前脚本采用可迁移的相对项目路径设计，但“路径没写死”不等于“所有电脑都已兼容”。可移植性必须在移动目录和另一台目标机器上实际验证，其他模块也必须遵守同样的无机器特定路径原则。**
