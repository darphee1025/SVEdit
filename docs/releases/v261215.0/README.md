# SVEdit v261215.0 · SVWave 仿真波形与 GV 导航

本次更新面向 **macOS Apple Silicon** 和 **CentOS 7 / RHEL 兼容 x86_64**。从 [v261214.2](https://github.com/darphee1025/SVEdit/releases/tag/v261214.2) 升级后，可直接在 SVEdit 里查看仿真结果。打开项目，选“工具 → 项目波形”，双击 VCD 或 FST，再回到 HDL 代码中把光标放在信号上，按 **Ctrl+W**（macOS 用 **Command+W**）。

[SVEdit](https://cnb.cool/linshi-2026/svedit) 由 **linshi** 发起，[WaveDrom GUI](https://cnb.cool/linshi-2026/wavedrom-gui) 由 **linshi** 提供。感谢原作者和所有贡献者。本次新增的 SVWave 使用 [Wellen](https://github.com/ekiwi/wellen) 解析仿真数据。原有 WaveEditor 继续用于绘制时序示意图。

## 下载选择

| 平台 | 主程序 | 可选独立工具包 |
|---|---|---|
| macOS Apple Silicon | [DMG](https://github.com/darphee1025/SVEdit/releases/download/v261215.0/SVEdit-v261215.0-macOS-arm64.dmg) 或 [ZIP](https://github.com/darphee1025/SVEdit/releases/download/v261215.0/SVEdit-v261215.0-macOS-arm64.zip) | [DiagramTools ZIP](https://github.com/darphee1025/SVEdit/releases/download/v261215.0/DiagramTools-v261215.0-macOS-arm64.zip) |
| CentOS 7 / RHEL 兼容 x86_64 | [tar.gz](https://github.com/darphee1025/SVEdit/releases/download/v261215.0/svedit-centos7-v261215.0.tar.gz) | [DiagramTools tar.gz](https://github.com/darphee1025/SVEdit/releases/download/v261215.0/DiagramTools-v261215.0-centos7-x86_64.tar.gz) |

- 只需使用编辑器时下载一个主程序包即可。macOS 可直接解压 ZIP 或从 DMG 拖入 Applications，应用为本地临时签名，未经 Apple 公证。Linux 解压后进入目录运行 `./svedit`，保留随包的 bin、lib、plugins 和 share 目录。
- 独立工具包新增 **SVWave**，并保留 WaveEditor、DrawioViewer。附带 test.vcd、test.fst 示例。独立版没有 SVEdit 项目索引和源码回跳，RTL 联动请用主程序。
- 下载后可与 [SHA256SUMS](https://github.com/darphee1025/SVEdit/releases/download/v261215.0/SHA256SUMS) 核对。macOS 使用 `shasum -a 256 文件名`，Linux 使用 `sha256sum 文件名`。

## 仿真波形

![SVWave 默认短名、总线展开和时钟测量](https://raw.githubusercontent.com/darphee1025/SVEdit/v261215.0/docs/releases/v261215.0/short.png)

- **项目波形**：打开项目时后台递归查找工作目录下的 VCD、FST、FSDB。按修改时间从新到旧排列，显示相对路径、时间和大小，支持筛选与刷新。未打开项目时可从当前工作目录查找。
- **内置查看**：从“工具 → 打开仿真波形”、文件树、Markdown 本地链接或 macOS Finder 打开 VCD/FST。波形标签只读，独立进程负责解析，文本编辑器不加载整份波形。刷新可重读仿真结果。大文件首次建立索引需要时间和内存。
- **添加与回跳**：在实例树搜索信号名或层次路径，双击、拖放或多选添加。搜索列表最多显示 12000 个匹配项。HDL 中可右键“加入波形”，也可用快捷键。首次使用可选择文件，之后优先使用最近的波形标签。同名信号可选实例，双击从 HDL 加入的信号返回添加时的源码行。
- **短名与层次**：默认显示 `data[7:0]`，悬停查看完整路径。点击“完整路径”切换为 `tb.u0.data[7:0]`。不同实例的同名信号仍分别保留。“实例树”可独立隐藏。[查看完整路径示例](https://raw.githubusercontent.com/darphee1025/SVEdit/v261215.0/docs/releases/v261215.0/full.png)
- **总线和进制**：单击三角或“展开 / 收起”逐位查看，按文件中的声明顺序显示，支持升序和降序位号。每条信号可分别选择二进制、八进制、十六进制、无符号或有符号十进制。含 X/Z 或超过 64 位的十进制转换回退到原始位串。
- **游标和缩放**：左键设置 A、右键设置 B，显示 A 点数值、两个时刻和时间差。滚轮缩放，中键拖动平移，可放大 A–B 区间或恢复全图。密集跳变按显示宽度合并绘制。
- **时钟测量**：跟随选中的单比特信号或固定测量时钟。根据 A 附近的原始跳变计算周期、频率、高电平占空比，列出上升沿区间和 Δ/T。支持文件原单位、fs、ps、ns、µs、ms、s。缺少时间精度时不推算 Hz。门控停顿可能拉长局部周期，Δ/T 不能代替实际边沿计数。
- **布局**：可移除、排序、分组、拖动列宽和复位布局。用 `.svwave` 保存和恢复信号、分组、进制、总线展开、路径显示、实例树、列宽、时间单位、测量时钟、游标和可见时段。
- **外部工具**：提供 Surfer、GTKWave 和 nWave 入口。FSDB 交给本机 nWave 打开。可将 `SVEDIT_NWAVE` 设为可执行文件或启动脚本路径，也可从 PATH 查找或手动选择。外部程序和商业许可证需自行准备。

## GV Normal 与快捷键变化

| 操作 | 当前行为 |
|---|---|
| 打开或恢复代码 | Verilog、SystemVerilog、UVM、Python、Tcl、Shell 默认进入 GV Normal。普通文本、配置、日志和专用预览不自动启用 GV |
| 方向键 | 对应 h、j、k、l，支持数字前缀 |
| Ctrl+F / Ctrl+B 或 Page Down / Page Up | 向下 / 向上翻整页 |
| Ctrl+D / Ctrl+U | 向下 / 向上翻半页，可先输入行数。macOS 翻页同时支持实体 Control 和 Command |
| Ctrl+W | 在 HDL 中加入仿真波形，GV Normal 和 Insert 均可用 |
| Ctrl+Shift+W | 原 Ctrl+W 的“加入模块图”移到此处。macOS 两项操作用 Command 代替 Ctrl |
| Ctrl+F4 | 关闭标签 |

按 `i` 开始输入，Esc 返回 Normal，输入 `:gvoff` 后回车退出当前标签的 GV。切换标签保留手动选择，列编辑期间暂停 GV。内置 GV 只支持部分 Vim 操作。

## Markdown 与默认显示

- 主窗口 Markdown 默认进入只读排版页。点击“编辑”后可修改正文、公式和时序图，点击“阅读”返回只读。阅读页拦截未处理的按键，防止输入传给下层源码。阅读、排版编辑和源码选择按标签保留，切换到其他文档不会沿用前一标签的源码模式。
- 默认主题从浅色改为**护眼米色**，覆盖首次启动、恢复默认和无效主题回退。已有有效主题继续保留。若旧配置仍为浅色，可在“设置 → 显示 → 主题”中选择护眼米色。
- 更新 F1 使用指南、快捷键说明、构建说明和依赖许可清单。源码构建可通过 Cargo 构建解析器，或用 `SVWAVE_READER` 指定目标平台预编译文件。

## 验证范围

- macOS Qt 6 与 CentOS 7.9 基线容器 Qt 5.15 各通过 101 个 CTest 目标，各有 11 个条件子用例跳过。macOS 首轮并行测试中悬浮提示检查失败、主窗口测试超时，在同一构建上串行复跑全部 101 个目标通过，未调整超时门槛。CentOS 可搬运包通过 48 项检查，包括 glibc 2.17 兼容检查。未在独立 RHEL 真机验收。
- 两平台独立 SVWave 测试覆盖 VCD/FST、时钟测量、不同位序、X/Z、进制、短名切换、布局恢复和外部程序参数。nWave 使用模拟启动脚本验证参数传递，未验证商业授权环境。
- 本地 macOS 合成压力样例约 6.84 GB，独立查看器首次绘出一条 1024 位总线约 19.5 秒。测试时有其他任务运行，实际耗时取决于文件和机器。

[波形使用指南](https://github.com/darphee1025/SVEdit/blob/v261215.0/docs/使用指南/48-仿真波形.md) · [GV 操作指南](https://github.com/darphee1025/SVEdit/blob/v261215.0/docs/使用指南/23-GV与拼音.md) · [全部代码差异](https://github.com/darphee1025/SVEdit/compare/v261214.2...v261215.0)
