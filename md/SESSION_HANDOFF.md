# 当前交接

更新于 2026-12-01。当前版本使用 GCC 编译 C11 源码，读取 CSV 和 MD 并生成 DOT。文件和路径操作提供 Windows 和 POSIX 实现。Windows 上可用 `render.cmd` 调用项目内的 Graphviz 生成 PNG。Git 由用户本人管理。

- CSV 按必需表头识别角色，同类可拆分。编号为正整数且同类唯一，允许跳号。单位、上下限、关键度、来源和手填关联列可以省略，已有参数默认值和备注继续按原文显示。
- 从 `--input` 和 `--output` 进入出图流程。已移除独立检查模式和将警告升级为错误的选项。出图前校验 CSV/MD 结构、图面必要字段、身份、端点及引用、表达式、循环依赖和输出路径。
- 需求关系由表达式确定。按实际引用提供设备或功能字典，`sys` 缺失时使用“当前数据集”。接口保留自身填写的非空变量含义，校验其变量引用。
- MD 和 CSV 共用一次目录扫描，CSV 编码回退复用已读文件字节。保留现有模块分工和 DOT 模板。
- 核心测试复用正式构建的业务对象文件。路径拼接和创建目录中的重复处理已精简，中文路径和输出路径保护仍按原规则工作。
- CSV 的非引号状态共用分隔符和换行处理。路径读写和三类需求边的重复处理已归并。主流程在读入和提取引用后调用独立的 `Validator`，读表模块只处理读入所需的格式和记录标识。

## 验证

Windows x64 的 MinGW-w64 GCC 15.2 严格 C11 构建通过核心测试和 34 项 CLI 测试，包含独立运行测试。Windows EXE 仅导入系统 DLL 和 UCRT。在只含 System32 的 PATH 下，EMU、泵站和温室三组数据生成的 6 份 DOT 与 C++ 交付版逐字节一致，使用同一份 Graphviz 16.1.1 渲染的 6 张 PNG 也逐字节一致。

代码复查合并了 Windows 转码、CSV 表头状态检查和诊断输出，去掉了重复查找及重复初始化。生产源码从 3,539 行减至 3,468 行。精简版通过同一套 Windows 测试，三组数据的 DOT 和 PNG 与精简前的 C 版逐字节一致。

Linux 路径和 GBK 转码分别使用 POSIX 文件接口和系统 `iconv`。具体嵌入式板卡和裸机单片机仍待验收。

GitHub Actions 的 `Cross-platform tests` 配置在 `.github/workflows/cross-platform.yml`，推送到 `main` 会在 Windows x64、Ubuntu 22.04 x64、Ubuntu 24.04 x64 和 Ubuntu 24.04 ARM64 上用 GCC 跑现有核心测试及 34 项 CLI 测试，也可以从 Actions 手动运行。Windows 的 `mingw32-make` 和 Linux 的 `make` 使用同一份 Makefile，自动选择命令解释器、链接库和测试用 Python。两端都用 `test` 目标运行测试。

可选工作流 `Additional compatibility tests` 覆盖 Windows Server 2022 x64、Windows 11 ARM64、Ubuntu 26.04 x64 和 ARM64，以及 Debian、Fedora、Alpine x64 容器。各环境复用现有测试。Windows ARM64 作业用 LLVM-MinGW 生成并检查原生 ARM64 可执行文件。此工作流可在 Actions 手动运行，配置文件本身推送到 main 时也会触发。

可选工作流 `ARMv7 Linux tests` 用 QEMU 启动 32 位 Cortex-A15 和 Debian armhf 内核，在客机中从源码运行 `make` 和 `make test`，并与同一提交的 Linux x64 版本逐字节比较泵站的两份 DOT。此工作流可手动运行，修改其配置并推送至 main 也会触发。

复制运行见 [编译指令](../编译指令.txt)，使用说明见 [README](../README.md)，业务边界见 [项目目标](PROJECT.md)。
