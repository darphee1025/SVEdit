# SVEdit v261214.0 · Markdown 合并单元格

在排版模式打开带 HTML 表格的 Markdown，版本记录和规格清单可以直接按表格阅读。支持多行表格、表头、单元格内的段落，以及用 `rowspan` 和 `colspan` 合并行列。修改表格后面的正文时，原始表格标签保持不变。

使用 Ctrl+Shift+M（macOS 上为 Command+Shift+M）切换排版和源码。修改合并范围或表格结构请切到源码模式。代码围栏中的 HTML 示例仍按原文显示。

## 使用限制

表格应独立成块，合并跨度上限为 1000。表格内的 CSS 样式和图片不会导入。复杂嵌套表格建议使用源码模式检查。

## 安装与校验

- Apple 芯片 Mac 可打开 DMG，将 SVEdit 拖到“应用程序”，或解压 ZIP。应用采用本地临时签名，未经 Apple 公证。
- CentOS 7.9 和 Rocky Linux 8.10 x86_64 共用同一份包。解压 tar.gz，进入 svedit-centos7 目录后运行 `./svedit`。
- 将 SHA256SUMS 与安装包放在同一目录，macOS 使用 `shasum -a 256`、Linux 使用 `sha256sum` 计算下载文件的摘要，与清单中同名文件核对。
