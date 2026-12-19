# SVEdit v261219.0

本次更新集中在 RTL 追踪、仿真波形联动和编辑体验。已有项目继续使用原双击设置。

## 从信号找到驱动

- 新建向导默认开启“项目 → 双击信号追踪驱动”。已有项目可单独开启，选择保存在本机。双击实例进入定义，双击信号沿简单端口连接查找最近赋值，Shift + 双击查看负载。多处赋值可选，未解析时保留选词。
- 在路径栏用「 和 」逐层查看追踪路径，或在“追踪”菜单中直接选一层。Alt + Left 返回。日志记录驱动和负载历史，点击位置回到源码。查看波形时追踪只追加日志。
- 右键“固定高亮”可同时标记多个名称，以当前标签为范围。跨模块的同名标识符可能同时高亮。

## RTL 与波形

- 从未分栏的 HDL 页打开 VCD/FST，源码在上、波形在下。默认收起实例树，可切换独立窗口或移回标签栏。手动展开底栏会暂时收起下方波形。
- Ctrl + W 将光标信号或选区中的多个信号加入波形，macOS 也支持 Command + W。重名实例可选完整路径。双击波形名或曲线返回 RTL，优先回到添加位置。FSDB 仍需外部 nWave。
- 测量可选左键配合中键或右键。支持跳变、X/Z、边沿查找、游标吸附和缩放返回。独立 SVWave 同步更新波形操作，工程联动在 SVEdit 内使用。

## 编辑与安装

- 优化拼音候选查询，改善 Qt 6 输入延迟。Markdown 排版页可单独切换主题，不修改文本。
- macOS Apple Silicon 选择 DMG 或 ZIP，应用为本地临时签名，未公证。Linux x86_64 解压 svedit-centos7 压缩包后运行 ./svedit。按 CentOS 7.9 基线构建，未在独立 RHEL 桌面验收。
- DiagramTools 为可选独立工具包，含 SVWave、WaveEditor 和 DrawioViewer。下载后可对照 SHA256SUMS 校验。Windows 和 deepin 专包沿用旧版。

感谢 [linshi 等上游贡献者](https://cnb.cool/linshi-2026/svedit) 和 [WaveDrom GUI](https://cnb.cool/linshi-2026/wavedrom-gui) 作者。第三方组件沿用各自许可。
