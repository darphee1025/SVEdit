# SVEdit v261214.2 · 默认 GV、时序图与 Draw.io

[SVEdit](https://cnb.cool/linshi-2026/svedit) 由 **linshi** 发起。[WaveDrom GUI](https://cnb.cool/linshi-2026/wavedrom-gui) 由 **linshi** 提供，感谢原作者和所有贡献者。[在线时序图工具](https://wave.rtlyes.cn/)为本版交互参考。SVEdit 使用独立实现的原生 Qt 组件，离线处理本地文件。

## 从 v261213.1 升级

- 打开 .sv 或 .svh 自动进入 GV Normal。按 i 插入，Esc 返回，输入 `:gvoff` 回车可关闭当前标签的 GV。列编辑期间暂停 GV。
- 在“工具”里新建时序图，或从选中的 RTL 信号声明生成初始值为 x 的模板。可编辑 WaveJSON、绘制电平、时钟和总线，导出 PNG、SVG 或 Draw.io。模板不代表仿真结果。
- 打开 .drawio 可按页只读查看、查找、缩放和切换图层。右键图元文字可定位已索引的 RTL 模块。复杂图库、布线与原图可能不同。
- Markdown 增加 wavedrom 和 wavejson 围栏、离线 LaTeX 公式以及多行 HTML 合并表格。双击时序图可编辑。时序图使用严格 JSON，支持常用 WaveDrom 子集。
- 增加 XLSX 只读和 CSV 表格查看。Excel 公式依赖缓存，暂不执行计算、宏或图表。

## 下载选择

- Apple Silicon Mac 选择 SVEdit 的 DMG 或 ZIP，二选一。应用使用本地临时签名，未公证。
- CentOS 7 / RHEL 兼容环境选择 svedit-centos7 的 x86_64 tar.gz，解压后运行 `./svedit`。按 CentOS 7.9 和 glibc 2.17 基线构建，未在独立 RHEL 真机验收。
- DiagramTools 为可选的独立工具包，含 WaveEditor 与 DrawioViewer。SVEdit 已内置两项功能，使用主程序无需额外下载。
- Windows 和 deepin 请继续使用 v261213.1。本次只更新 macOS 和 CentOS/RHEL 兼容包。校验值见 SHA256SUMS。

## 跨平台修复与验证

- 修复 macOS 上按回车无法从层次、UVM 和任务树定位源码的问题。目录大小留空，警告图标使用正确的字符编号。模板目录漏发变化通知时，macOS 会按修改时间补查。
- macOS Qt6 全部 101 个 CTest 目标通过。文件树、主窗口、层次、任务、主题和 UVM 面板均已通过复测。需要额外软件、真实工程或指定截图路径的条件用例仍按环境跳过。
- 实窗检查覆盖默认 GV、WaveJSON、Draw.io 和 Markdown 波形与公式混排。图纸测试使用合成示例。
