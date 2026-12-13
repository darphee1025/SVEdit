# SVEdit

SVEdit 是一个面向 RTL / UVM 工程师的 Linux / macOS / Windows 原生代码编辑器，专注 Verilog / SystemVerilog / UVM
的日常阅读、搜索、跳转与信号追踪。它不是完整的 IDE，也不替代仿真、综合或时序分析工具。

## 下载与源码

本仓库基于 [linshi-2026/svedit](https://cnb.cool/linshi-2026/svedit) 的 v261213.0，保留上游提交历史。感谢原作者 shilin、linshi 及各位贡献者。本分支的 SVEdit 主程序采用 [MIT 许可证](LICENSE)。第三方代码、字体、词库与运行库沿用各自许可证，见[组件清单](packaging/bundle/LICENSES-INDEX.md)。

[下载五个版本并查看校验值](https://github.com/darphee1025/SVEdit/releases/tag/v261213.0)

| 平台 | 下载格式 | 说明 |
|---|---|---|
| Windows x64 | ZIP | 开发预览版，解压后运行 SVEdit.exe，使用独立终端 |
| macOS Apple Silicon | DMG 或 ZIP | 本地签名，未公证 |
| CentOS 7.9 / Rocky 8.10 x64 | tar.gz | 上游原版，含 Qt5 |
| deepin 25 x64 | tar.gz | 上游原版，含 Qt6 |

跨平台源码请使用 main 分支或 Release 附件 SVEdit-cross-platform-source.tar.gz。GitHub 自动生成的 Source code 对应上游 Linux 标签。Linux 包保留上游版本的界面和资源。

## 主要功能

- **Linux 免安装包**：CentOS 7.9 / Rocky 8.10 与 deepin 25 各自提供包含依赖的目录包，解压即运行；deepin 25 另提供使用系统 Qt 的 DEB。
- **双 Qt 基线**：Qt 5.15 基线覆盖 CentOS 7.9 与 Rocky 8.10；deepin 25 使用 Qt 6 构建。
- **为 HDL 阅读而做**：词法高亮、语义配色、模块层次、大纲、代码地图、F3 跳转与类型感知补全。
- **工程导航**：`.svedit-project` / `.f` 文件列表、UVM 静态层次（成员可切「仅本类 / 加用户父类 / 全部」三档，列可调可隐藏、父类来源分色）、驱动/负载追踪与只读模块图。
- **本地工作流**：整个项目搜索、任务/问题/Lint、文件对比（可忽略空白与注释）、文件夹对比、Perforce、终端与可选外部 gvim；左栏与底栏可分别隐藏，保留页面和运行状态。
- **双平台验证**：Qt6 宿主与 Qt5/CentOS 7 基线分别构建和测试；真机桌面验收仍按验收指南执行。

## macOS 本机构建

安装 Xcode Command Line Tools、Homebrew 和 Zig 0.17.x。在仓库根目录运行：

```sh
brew install qtbase cmake ninja
ZIG=/absolute/path/to/zig ./packaging/macos/build_app.sh
open dist/SVEdit.app
```

首次构建下载并校验 Ghostty 1.0.1 源码和依赖。后续复用本机静态库。切换架构或升级 Ghostty 时先按 [终端库说明](third_party/libghostty-vt/README.md) 重建。非 Homebrew Qt 可设置 `QT_PREFIX`。生成的应用只面向当前架构，使用本地临时签名，未做 Apple 公证。Finder 启动时 PATH 可能和登录 shell 不同，外部 EDA 工具建议配置绝对路径。

## 主要功能

### 阅读与导航

- Verilog / SystemVerilog / UVM 高亮，端口方向、成对括号、语义名称与九套主题。
- Python / Tcl / Shell / YAML 词法高亮；Python 另有按缩进的代码折叠（含三引号文档字符串）与 `class`/`def` 大纲。
- 仿真日志（`.log`）分段高亮：UVM / VCS / Questa 严重度整行上色与 xmsim 代码段告警，另按时间、`[ID]`、控制台提示符、分节线与启动参数分层着色。
- 私有结构体转储（首行 `// Struct : …`）按头部注释自动识别并分列着色，顶部列号标尺对齐到每个数据列并支持右键切换 0/1 起；悬停或单击数据单元可看字段路径、位宽、数值与 union 分支，Cmdtype 撞数时可指定映射并记住。
- 项目模块树、文件视图、大纲、代码地图、隐式线网标记与改动脉条。
- F3 定义跳转（非 ANSI 端口在端口表行与方向声明行之间循环）、工具栏「赋值」跳转（跨模块先停在模块边界）、右键「向上一级 / 进入子模块」、`Ctrl+Space` HDL/UVM 补全、UVM 字段编辑器（勾选决定是否进注册块，flags/进制按字段独立、多选批量应用改动）、代码片段、符号/数字悬停提示。
- 驱动/负载追踪树、信号路径图、只读模块图与可导出的 PNG。
- 文件拖入即打开：编辑区、标签栏与工具栏/状态栏等窗口空白处都接收本地文件，目录设为工作目录，已打开的文件只切换不重复。

### 编辑与工程

- case 分支跳转与状态跳转图（右键 case 列分支、弹窗/标签页、环路/简单布局、单击状态高亮入/出线、线色按源状态、条件具体/序号/智能三档）。
- verilog-mode 风格格式化（单行实例参数块空白归一、多行赋值续行对齐、跨行括号与拼接/字符串列表按开括号列对齐、端口声明续行名字对齐、多行 `parameter`/`localparam` 块名字与 `=` 列对齐、case 标签独占行时语句体再缩一级）、多条目剪贴板历史（滚轮翻历史、`Ctrl+P` 固定跨会话、插入一步撤销）、列编辑、代码块、Verilog AUTO 与可选 Emacs 后端。
- 标签可拖出为独立编辑窗口（带路径栏与状态行，关闭时归位或按设置关闭其中的标签）。
- 新建模板、用户 `.tmpl` / `.snippet`、文件头与模块例化生成。
- 五页签搜索、项目搜索、任务标签（源码里加粗正体、按优先级着色并与任务面板同色）、问题面板、当前 HDL 文件实时结构与预处理诊断、非注释代码行含非英文字符的警告（注释与字符串除外，可 `lint_off` 抑制）、内置 Lint、slang/Verilator 及带 VCS/Xcelium 模板的自定义工具。
- 自然宽度标签、超长当前标签栏内省略与 `»N` 折叠搜索、文件对比（左右/上下分栏或单页合并视图，「比较选项」里可忽略空白、忽略文件头或全部注释）、按相对路径并排的只读文件夹对比（单栏五列 / 双栏左右两树 + 中间差异列，逐行对齐、滚动同步）、Perforce 多选添加/版本历史/提交、完整终端或行式终端、GV 三态模式与内置拼音（六套候选框主题、,/. 翻页、大小写保留，以及 HDL/UVM 注释词组、视频编解码优先词、分段/整句/简拼/纠错与本地学习）。

完整操作、项目文件语法、参数与边界见[使用指南](docs/使用指南/00-导读.md)；应用内按 **F1**
可查找同一份指南构建出的离线 HTML。

## 运行

每次发布 tag 会自动产出三类文件及各自 `.sha256`：

| 系统 | 下载文件 | 依赖方式 |
|---|---|---|
| CentOS 7.9 / Rocky 8.10 | `svedit-centos7-v*.tar.gz` | Qt5 与应用依赖随包，免安装 |
| deepin 25 / Qt6 | `svedit-deepin25-v*.tar.gz` | Qt6 与应用依赖随包，免安装 |
| deepin 25 / amd64 | `svedit-deepin25-v*.deb` | 使用系统 Qt，apt 联网解析依赖 |

目录包任选对应平台的一份：

```sh
tar -xzf svedit-centos7-v*.tar.gz   # deepin 25 改用 svedit-deepin25-v*.tar.gz
cd svedit-centos7                   # deepin 25 改用 svedit-deepin25
./check_target_ready.sh .
./svedit
```

deepin 25 也可以用 DEB 安装（需要管理员权限）：

```sh
sudo apt install ./svedit-deepin25-v*.deb
svedit
```

请通过目录内的 `./svedit` 启动，不要直接运行 `bin/svedit`。入口脚本会设置资源路径、字体目录
和转发会话下的输入法策略。首次运行只创建当前用户的配置与会话数据，不向系统目录写入内容。

## 从源码构建

依赖 CMake ≥ 3.22、C++17、Qt 5.15 或 Qt 6（Widgets/Test）与 X11 开发库。Scintilla、Lexilla、
字体和词库已随仓库提供。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSVEDIT_QT_MAJOR=6
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/bin/svedit
```

Qt5 与 CentOS 7 容器基线流程见[运行、构建与环境变量](docs/使用指南/37-运行构建与环境变量.md)
和 [packaging/README.md](packaging/README.md)。

## 文档

- [使用指南](docs/使用指南/00-导读.md)：按主题拆分的完整操作说明，也是 F1 的唯一内容源。
- [离线使用说明](packaging/bundle/README-离线使用.txt)：目标机启动、输入法、字体与常见问题。
- [验收指南](验收指南.md)：功能验收步骤与真实环境记录要求。
- [开发进度](docs/m1-进度.md)：里程碑、设计与逐项变更记录。
- [项目与层次](docs/项目与层次.md)：项目索引的早期设计记录；当前操作以使用指南为准。
- [语义色档位](docs/语义色档位.md)：四档状态色定义、各主题实色与推导规则。

## 致谢

SVEdit 站在这些开源项目之上：

- [Qt](https://www.qt.io/)（5.15.2 / 6.x，LGPL-3.0 / GPL-3.0 / 商业许可）——界面、文件与绘图基础设施。
- [Scintilla](https://www.scintilla.org/) 5.6.9 与 [Lexilla](https://www.scintilla.org/Lexilla.html) 5.5.4
  （HPND）——编辑内核与词法器。
- [libghostty-vt](https://lib.ghostty.org/) 1.0.1（MIT）——完整终端后端的内核，静态链接。
- [霞鹜文楷等宽（LXGW WenKai Mono）](https://github.com/lxgw/LxgwWenKai)（SIL OFL-1.1）——默认等宽字体。
- [Ubuntu Mono](https://fonts.google.com/specimen/Ubuntu+Mono)（Ubuntu Font Licence 1.0）——备用等宽字体。
- [phrase-pinyin-data](https://github.com/mozillazg/phrase-pinyin-data)、
  [pinyin-data](https://github.com/mozillazg/pinyin-data) 与 [jieba](https://github.com/fxsjy/jieba)
  （MIT）——内置拼音词库的数据来源。
- [CNB](https://cnb.cool/)——代码托管、标签构建与 Release 分发。
- 以及在 CentOS 7.9、Rocky 8.10 和 deepin 25 上试用并反馈问题的同事与朋友。

第三方组件的完整许可证文本、版本与资源哈希见
[随包许可清单](packaging/bundle/LICENSES-INDEX.md) 和包内 `share/svedit/licenses/`。
Perforce 是 Perforce Software, Inc. 的商标；本项目只调用其命令行客户端。

## Windows x64 绿色版

完整解压 ZIP 到可写目录，双击 SVEdit.exe。配置和恢复数据默认保存在程序旁的 data 文件夹。Windows 使用独立 PowerShell 或 CMD，未包含内嵌终端和外部 EDA 工具。参阅 [便携说明](docs/使用指南/43-Windows便携版.md) 和 [构建步骤](packaging/windows/README.md)。
