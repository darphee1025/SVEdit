# SVEdit v261214.1 · 表格查看与 Markdown 数学公式

在编辑区拖入 XLSX 或 CSV，再把标签拖到窗口边缘，可与 RTL 对照查看。按 Ctrl+F（macOS 用 Command+F）搜索当前工作表，选中区域后复制到其他工具。可冻结首行或首列。

- XLSX 只读，保留常见合并单元格、列宽和部分格式。公式显示缓存结果，缺少缓存时显示公式。缓存可能过时。暂不支持 XLS、加密工作簿、图表和宏。
- CSV 支持 UTF-8，非 UTF-8 字节尝试按 GBK 预览。UTF-8 文件可通过“源码”编辑，从“视图 → CSV 表格 / 源码”返回表格。排序和筛选只改变显示。
- Markdown 支持行内和独立数学公式。单击公式编辑内容。公式由内置的 MathJax 基础和 AMS 数学模块离线排版，无需安装 LaTeX。代码示例保留原文。

## 公式示例

对于 $N$ 位 DAC，理想输出为

$$
V_{OUT}=V_{REF}\times\frac{D}{2^N-1}
$$

## 安装

Apple 芯片 Mac 可将 DMG 中的 SVEdit 拖入“应用程序”，或解压 ZIP。应用采用本地临时签名，未公证。CentOS 7.9 x86_64 解压 tar.gz 后进入 svedit-centos7 目录，运行 `./svedit`。详细限制见 F1 中的“Excel 和 CSV 表格查看”及“Markdown 排版编辑”。
