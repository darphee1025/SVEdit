# SVEdit v261213.1 · 在 RTL 旁边读手册、看图纸、写设计说明

把文件拖入 SVEdit，再把标签拖到编辑区边缘即可分屏。PDF 和 PNG 只读，SVG 与 Markdown 支持在预览和源码之间切换。

## PDF 数据手册

打开目录可跳转到 PDF 自带的书签。按 Ctrl+F（macOS 为 Command+F）查找寄存器名，按回车查看下一处命中。打开“选取文字”后可以拖选并复制本页文字。恢复会话时，SVEdit 会回到上次查看的页码。

![PDF 目录、翻页与搜索栏](pdf.png)

## SVG 架构图和 PNG 波形截图

用工具栏调整缩放比例，按住左键拖动图纸。点 SVG 工具栏的“源码”修改图形，从“视图 → SVG 预览 / 源码”切回即可预览未保存的修改。脚本重新生成文件后，未修改的标签会自动刷新。SVG 有未保存修改时沿用文本冲突处理流程。

![带中文标签的 SVG 架构图](svg.png)

<details>
<summary>查看 PNG 阅读界面</summary>

![PNG 图片预览](png.png)

</details>

## Markdown 设计说明

打开 Markdown 即可编辑排版后的正文、普通表格和代码块。侧栏可切换标题大纲与已打开文件。Verilog 和 SystemVerilog 代码围栏使用 RTL 语法高亮，文中的本地 PDF、SVG、PNG 链接会在编辑器内打开。

用 Ctrl+Shift+M（macOS 为 Command+Shift+M）切换排版和源码。两种模式共用撤销和保存记录。修改表格结构、嵌套标记或复杂 HTML 时建议切到源码。

![Markdown 标题大纲、寄存器表格与 SystemVerilog 高亮](markdown.png)

## 使用范围

- 扫描版 PDF 可阅读，搜索和复制需要文本层。暂不支持 OCR 或密码保护的 PDF。
- SVG 支持静态图形和内嵌图片，不读取外部图片。嵌入 HTML 的图纸可能缺少部分标签。PNG 上限为 6400 万像素。

## 下载与运行

| 平台 | 下载 | 使用方式 |
|---|---|---|
| macOS Apple Silicon | [DMG](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/SVEdit-v261213.1-macOS-arm64.dmg) | 打开磁盘映像，把 SVEdit 拖入 Applications |
| macOS Apple Silicon | [ZIP](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/SVEdit-v261213.1-macOS-arm64.zip) | 解压后打开 SVEdit.app |
| Windows x64 | [ZIP](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/SVEdit-Windows-x64-v261213.1.zip) | 解压到可写目录，运行 SVEdit.exe |
| CentOS 7.9 / Rocky 8.10 x86_64 | [tar.gz](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/svedit-centos7-v261213.1.tar.gz) | 自带 Qt5，解压后运行 `./svedit` |
| deepin 25 x86_64 | [tar.gz](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/svedit-deepin25-v261213.1.tar.gz) | 自带 Qt6，解压后运行 `./svedit` |
| deepin 25 amd64 | [DEB](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/svedit-deepin25-v261213.1.deb) | 使用系统 Qt6，执行 `sudo apt install ./svedit-deepin25-v261213.1.deb` |

[SHA-256 校验文件](https://github.com/darphee1025/SVEdit/releases/download/v261213.1/SHA256SUMS) · [对应源码](https://github.com/darphee1025/SVEdit/tree/v261213.1)

macOS 应用使用本地临时签名，未公证。Windows 绿色版未签名，使用独立终端。

更多操作见 [PDF、SVG 和 PNG 预览](../../使用指南/45-文档与图片预览.md)和 [Markdown 编辑](../../使用指南/44-Markdown.md)。
