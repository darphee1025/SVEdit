# SVEdit

RTL 设计与验证工作台。项目波形扫描整个工程目录并优先列出 sim 下的 VCD、FST 和 FSDB。

[设置 → 字体](docs/使用指南/31-语法高亮与主题.md)可分别设置源码、界面、面板、Markdown 正文与标题及代码、Excel / CSV、日志与问题、终端和图表的中英文字体与字号。支持混排预览和逐项还原，旧设置继续生效。应用内下拉菜单跟随界面字号。

macOS 用户打开 DMG 后，将 SVEdit 拖到同一窗口中的 Applications 即可安装。新版更新器使用固定的 SVEdit.app 路径。早期版本如已安装在带日期的目录，可先退出并把新版拖入“应用程序”。

SVEdit 是一个面向 RTL / UVM 工程师的 Linux / macOS / Windows 原生代码编辑器，专注 Verilog / SystemVerilog / UVM
的日常阅读、搜索、跳转与信号追踪。它不是完整的 IDE，也不替代仿真、综合或时序分析工具。

## 下载与源码

[SVEdit](https://cnb.cool/linshi-2026/svedit) 由 **linshi** 发起。[WaveDrom GUI](https://cnb.cool/linshi-2026/wavedrom-gui) 由 **linshi** 提供，本版时序图功能参考其[在线工具](https://wave.rtlyes.cn/)，在 Qt 中独立实现。

本仓库基于 [linshi-2026/svedit](https://cnb.cool/linshi-2026/svedit) 的 v261213.0，保留上游提交历史。感谢原作者 shilin、linshi 及各位贡献者。本分支的 SVEdit 主程序采用 [MIT 许可证](LICENSE)。第三方代码、字体、词库与运行库沿用各自许可证，见[组件清单](packaging/bundle/LICENSES-INDEX.md)。

[下载 v261230.0 与 SHA-256 校验值](https://github.com/darphee1025/SVEdit/releases/tag/v261230.0)

| 平台 | 下载 | 使用方式 |
|---|---|---|
| macOS Apple Silicon | [DMG](https://github.com/darphee1025/SVEdit/releases/download/v261230.0/SVEdit-v261230.0-macOS-arm64.dmg) | 打开磁盘映像，把 SVEdit 拖入 Applications |
| macOS Apple Silicon | [ZIP](https://github.com/darphee1025/SVEdit/releases/download/v261230.0/SVEdit-v261230.0-macOS-arm64.zip) | 解压后将 SVEdit.app 放入 Applications，升级时替换原应用 |
| Windows x64 | [ZIP](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/SVEdit-Windows-x64-v261213.1.zip) | 解压到可写目录，运行 SVEdit.exe |
| CentOS 7.9 / RHEL 兼容 x86_64 | [tar.gz](https://github.com/darphee1025/SVEdit/releases/download/v261230.0/svedit-centos7-v261230.0.tar.gz) | 自带 Qt5，解压后运行 `./svedit` |
| deepin 25 x86_64 | [tar.gz](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/svedit-deepin25-v261213.1.tar.gz) | 自带 Qt6，解压后运行 `./svedit` |
| deepin 25 amd64 | [DEB](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/svedit-deepin25-v261213.1.deb) | 使用系统 Qt6，执行 `sudo apt install ./svedit-deepin25-v261213.1.deb` |

[SHA-256 校验文件](https://github.com/darphee1025/SVEdit/releases/download/v261230.0/SHA256SUMS) · [对应源码](https://github.com/darphee1025/SVEdit/tree/v261230.0)

macOS 应用使用本地临时签名，未公证。Windows 绿色版未签名，使用独立终端。

Windows、deepin 下载仍为 v261213.1。Linux 包按 CentOS 7.9 基线验证，未在独立 RHEL 真机验收。

## 设计工作区

可在“帮助 → 检查更新”查询 GitHub 正式版。启动检查默认关闭，下载前需主动点击。系统工具要求及安装方式见[检查更新](docs/使用指南/50-检查更新.md)。

“视图 → 设计工作区”集中提供工程、Lint、波形、信号路径图和底栏入口，保留原工具栏和快捷键。灰色规划项尚未接入，AI 侧栏只显示本机上下文。详见[设计工作区](docs/使用指南/49-设计工作区.md)。

## 仿真波形与代码导航

打开项目后选“工具 → 项目波形”，扫描整个工程并优先列出 `sim/`，双击 VCD 或 FST。从 HDL 打开波形时默认上下分栏，可在“布局”中独立显示或回到主窗口标签页。默认隐藏波形实例树，双击信号名或波形线可定位 RTL。测量栏可选左键＋中键或左键＋右键。左拖框选放大，总线可选有符号或无符号十进制。按住中键可将 RTL 信号拖到内置波形。也可在 HDL 中按 Ctrl+W（macOS 为 Command+W）加入信号。默认只显示短名，点击“完整路径”查看实例路径。FSDB 调用本机 nWave。

![SVWave 时钟测量与总线展开](docs/releases/v261215.0/short.png)

[完整路径显示示例](docs/releases/v261215.0/full.png) · [波形操作指南](docs/使用指南/48-仿真波形.md)

- 默认主题为护眼米色。打开 Verilog、SystemVerilog、UVM、Python、Tcl 和 Shell 代码默认进入 GV Normal，方向键移动，Ctrl+F/B 翻页，Ctrl+D/U 翻半页。按 i 开始输入，Esc 返回，`:gvoff` 退出。[GV 操作指南](docs/使用指南/23-GV与拼音.md)
- 通过“工具”菜单新建时序图或从 RTL 声明生成信号模板。可绘制波形，编辑 Markdown 中的 WaveJSON，导出 PNG、SVG 和 Draw.io。
- 直接打开 Draw.io 图纸可只读查看、切换页面和图层，并从图元文字定位工程模块。[时序图与 Draw.io 指南](docs/使用指南/47-时序图与Drawio.md)

![WaveEditor 绘制 Ready / Valid 握手](docs/releases/v261214.2/wave-editor.png)

## 文档阅读和编辑

把数据手册拖到 RTL 标签旁边，查找寄存器名、复制位域描述，或对照架构图阅读代码。重新生成的图纸会随磁盘检查刷新。

- **PDF** 支持书签目录、跳页、全文查找、文字选择与复制。恢复会话时回到上次阅读的页码。
- **SVG 和 PNG** 支持缩放、平移和适应窗口。SVG 可以在图形与源码之间切换，直接预览未保存的修改。[阅读操作指南](docs/使用指南/45-文档与图片预览.md)
- **Excel 与 CSV** 支持工作表切换、查找复制、冻结首行首列和 CSV 源码切换。[表格查看指南](docs/使用指南/46-表格查看.md)
- [仿真波形](docs/使用指南/48-仿真波形.md) 自动查找工程内 VCD、FST 和 FSDB。内置 VCD/FST 支持时钟测量、时间单位、逐信号进制、总线展开、短名与完整路径切换和布局保存。FSDB 调用外部 nWave。HDL 中按 Ctrl+W 或 Command+W 添加信号，加入模块图改用 Ctrl+Shift+W。构建说明见 [SVWave](standalone/svwave/README.md)。
- **Markdown** 默认只读，支持跟随编辑器或为当前标签选择七种排版主题，点“编辑”开启排版编辑、选区加粗（自动排除首尾空白）、离线 LaTeX 数学公式、标题大纲、Markdown 表格、HTML 合并单元格、寄存器卡片和 RTL 代码高亮。本地 PDF、SVG、PNG 链接可在新标签中打开。[Markdown 操作指南](docs/使用指南/44-Markdown.md)

![在 SVEdit 中阅读 PDF 数据手册](docs/releases/v261213.1/pdf.png)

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

- Verilog / SystemVerilog / UVM 高亮，端口方向、成对括号、语义名称与十套主题。可在“设置 → 显示 → 主题”选择海军蓝白，默认仍为护眼米色。
- Python / Tcl / Shell / YAML 词法高亮；Python 另有按缩进的代码折叠（含三引号文档字符串）与 `class`/`def` 大纲。
- 仿真日志（`.log`）分段高亮：UVM / VCS / Questa 严重度整行上色与 xmsim 代码段告警，另按时间、`[ID]`、控制台提示符、分节线与启动参数分层着色。
- 私有结构体转储（首行 `// Struct : …`）按头部注释自动识别并分列着色，顶部列号标尺对齐到每个数据列并支持右键切换 0/1 起；悬停或单击数据单元可看字段路径、位宽、数值与 union 分支，Cmdtype 撞数时可指定映射并记住。
- 项目模块树、文件视图、大纲、代码地图、隐式线网标记与改动脉条。
- F3 定义跳转（非 ANSI 端口在端口表行与方向声明行之间循环）、工具栏「赋值」跳转（跨模块先停在模块边界）、右键「向上一级 / 进入子模块」、`Ctrl+Space` HDL/UVM 补全、UVM 字段编辑器（勾选决定是否进注册块，flags/进制按字段独立、多选批量应用改动）、代码片段、符号/数字悬停提示。
- HDL 右键信号可用五种颜色固定高亮。新旧项目默认支持双击信号追踪驱动、Shift + 双击查看负载、双击实例名进入子模块。可在「项目 → 双击信号追踪驱动」按项目关闭。选中一段 RTL 按 Ctrl+W 可按源码顺序批量加入波形，macOS 也支持 Command+W。
- 内置 VCD/FST 查看器支持前后跳变、上升沿和下降沿、X/Z 搜索、游标吸附、按时间定位与返回上次缩放。
- 新建项目和直接打开的 .f、.lst 默认双击 HDL 信号跳到驱动，Shift + 双击查看负载。双击跨层追踪可逐步回看连接。打开波形时仅追加历史，其他情况下自动显示日志，点击历史位置可回到源码。可在「项目」菜单按工程开关，已有项目保留原来的选词行为。
- 驱动/负载追踪树、信号路径图、只读模块图与可导出的 PNG。
- 文件拖入即打开：编辑区、标签栏与工具栏/状态栏等窗口空白处都接收本地文件，目录设为工作目录，已打开的文件只切换不重复。

### 编辑与工程

- case 分支跳转与状态跳转图（右键 case 列分支、弹窗/标签页、环路/简单布局、单击状态高亮入/出线、线色按源状态、条件具体/序号/智能三档）。
- verilog-mode 风格格式化（单行实例参数块空白归一、多行赋值续行对齐、跨行括号与拼接/字符串列表按开括号列对齐、端口声明续行名字对齐、多行 `parameter`/`localparam` 块名字与 `=` 列对齐、case 标签独占行时语句体再缩一级）、多条目剪贴板历史（滚轮翻历史、`Ctrl+P` 固定跨会话、插入一步撤销）、列编辑、代码块、Verilog AUTO 与可选 Emacs 后端。
- 标签可拖出为独立编辑窗口（带路径栏与状态行，关闭时归位或按设置关闭其中的标签）。
- 新建模板、用户 `.tmpl` / `.snippet`、文件头与模块例化生成。
- 五页签搜索、项目搜索、任务标签（源码里加粗正体、按优先级着色并与任务面板同色）、问题面板、当前 HDL 文件实时结构与预处理诊断、非注释代码行含非英文字符的警告（注释与字符串除外，可 `lint_off` 抑制）、内置 Lint、slang/Verilator 及带 VCS/Xcelium 模板的自定义工具。
- 自然宽度标签、超长当前标签栏内省略与 `»N` 折叠搜索、文件对比（左右/上下分栏或单页合并视图，「比较选项」里可忽略空白、忽略文件头或全部注释）、按相对路径并排的只读文件夹对比（单栏五列 / 双栏左右两树 + 中间差异列，逐行对齐、滚动同步）、Perforce 多选添加/版本历史/提交、完整终端或行式终端、GV 模式（`v/V/Ctrl+V` 字符、行和块选，块插入与粘贴，组合命令、重复修改、宏、标记、折叠和分栏，`*` 高亮完整标识符）与内置拼音（六套候选框主题、,/. 翻页、大小写保留，以及 HDL/UVM 注释词组、视频编解码优先词、分段/整句/简拼/纠错与本地学习）。

完整操作、项目文件语法、参数与边界见[使用指南](docs/使用指南/00-导读.md)；应用内按 **F1**
可查找同一份指南构建出的离线 HTML。

## 运行

下表列出 Linux 打包脚本支持的格式。当前 GitHub 版本提供的文件见[下载与源码](#下载与源码)。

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
字体和词库已随仓库提供。PDFium 原生库和 LunaSVG 源码由 CMake 从仓库内的[离线依赖](third_party/reader/SOURCES.md)提取，无需安装 Python。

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
