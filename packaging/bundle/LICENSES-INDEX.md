# 随包组件与许可证清单（R19）

本文件随可搬运目录包分发。列出的许可证文本均在本目录内；"来源"给出可核对的出处与版本。
包内**不含网络功能**：可执行文件与平台插件未链接 QtNetwork / libcurl / OpenSSL。
模块图的 ELK 布局引擎在**进程内嵌的解释器**中运行，不产生任何网络访问。

| 组件 | 版本 | 许可证 | 许可证文件 | 来源与说明 |
|---|---|---|---|---|
| SVWave 解析器依赖 | Wellen 0.25.7 等 | BSD-3-Clause、MIT、Unicode 等 | `SVWave-reader.txt` | 内置波形功能随包提供时适用，各依赖版本见许可文本 |
| Qt（Core/Gui/Widgets/Xml/DBus/Test） | 5.15.2 / 6.8.0 | LGPL-3.0（也可选 GPL-3.0/商业许可） | `Qt-LGPLv3.txt`、`Qt-GPLv3.txt` | Qt5 由 manylinux2014 容器自 CentOS 7 基线构建；Qt6 使用 deepin 25 的 Qt 6.8.0 开发包构建。目录包均以**动态库**形式随包提供（`lib/libQt*.so*`），用户可自行替换同名库；Qt5 源码可从 <https://download.qt.io/archive/qt/5.15/5.15.2/single/> 获取，Qt6 源码可从 <https://download.qt.io/archive/qt/6.8/6.8.0/single/> 获取 |
| Scintilla | 5.6.9 | HPND（Historical Permission Notice and Disclaimer） | `Scintilla-License.txt` | 第三方源码，本地补丁说明见 `PATCHES.md` |
| Lexilla | 5.5.4 | HPND | `Lexilla-License.txt` | 提供 Verilog/SystemVerilog 词法器 |
| 霞鹜文楷等宽（LXGW WenKai Mono） | Medium | SIL Open Font License 1.1 | `OFL-LXGWWenKai.txt` | <https://github.com/lxgw/LxgwWenKai>；随包字体文件 SHA-256 见下 |
| SVEdit Latin Mono | Regular | SIL Open Font License 1.1 | `OFL-LXGWWenKai.txt` | 从随包霞鹜文楷等宽提取并重命名的西文子集，用于中英文分别选字 |
| Ubuntu Mono | 0.80 | Ubuntu Font Licence 1.0 | `UbuntuFontLicence-1.0.txt` | <https://fonts.google.com/specimen/Ubuntu+Mono>；Copyright 2011 Canonical Ltd.；四个字重随包，SHA-256 见下 |
| 拼音词库（词条） | — | MIT | `phrase-pinyin-data-MIT.txt` | <https://github.com/mozillazg/phrase-pinyin-data> |
| 拼音词库（单字读音） | — | MIT | `pinyin-data-MIT.txt` | <https://github.com/mozillazg/pinyin-data> |
| 拼音词库（词频） | — | MIT | `jieba-MIT.txt` | <https://github.com/fxsjy/jieba> |
| MathJax | 3.2.2 | Apache-2.0 | `mathjax-Apache-2.0.txt` | mathjax-full 的基础和 AMS TeX 输入、SVG 输出，随程序嵌入 |
| PDFium | 151.0.7891.0 | BSD 及各组件许可证 | `reader/BUILD_LICENSES/` | 从 pypdfium2 5.10.1 提取的原生动态库，未启用 V8/XFA |
| LunaSVG / PlutoVG | 3.5.0 / 1.3.1 | MIT、FreeType License | `reader/lunasvg.txt`、`reader/plutovg.txt`、`reader/FTL.TXT` | 静态链接，关闭外部图片读取 |
| QuickJS | 2025-04-26 | MIT | `quickjs-MIT.txt` | <https://bellard.org/quickjs/>；模块图 ELK 布局引擎的宿主解释器，静态链接进主程序；源码随仓库 `third_party/quickjs/`，本地修改见 `PATCHES.md` |
| libghostty-vt | 1.0.1 | MIT | `libghostty-vt-MIT.txt` | <https://lib.ghostty.org/>；完整终端后端（输出坞“终端后端”可选），静态链接进主程序；版本/源码 tarball 哈希/构建参数见 `third_party/libghostty-vt/README.md` |
| elkjs（Eclipse Layout Kernel 的 GWT 转译） | 0.12.1 | EPL-2.0 | `elkjs-EPL-2.0.txt` | <https://github.com/kieler/elkjs>；随包脚本 `elk/elk.bundled.js`，未修改；上游源码 <https://github.com/eclipse/elk> |

`data/pinyin_full.index` 可由构建期或目标机从上述 MIT 词库数据生成，不含用户学习或导入词；
权威 TSV 另含本项目自建的 `tools/domain_terms.tsv` 领域词组，用于 HDL/UVM 注释、接口描述与视频编解码。
许可证随对应词库数据一并保留。**正式随包不预置该索引**，只带权威 TSV；
`bin/svedit_pinyin_index` 是本项目同一拼音引擎的 QtCore 独立构建，用于目标机离线重建该索引，
不引入额外第三方代码或数据。

## 资源哈希（用于核对包内容未被替换）

```text
字体  LXGWWenKaiMono-Medium.ttf  2a5e5c09d65225ad6619c7f4799d824b00c3239921b9e44245c079ad07941b33
字体  SVEditLatinMono-Regular.ttf  ec2952c747d4e90263b7b24f1e5fac2eaacdc9d5b108c292558adeb7d181c754
字体  UbuntuMono-Regular.ttf     b35dd9d2131d5d83a9b87fe9ad22c6288fa3d17688d43302c14da29812417d63
字体  UbuntuMono-Bold.ttf        11f15c3a6bbd998a8695fdefb3475931c3789aa035d7546f2efe78e83b352f6b
字体  UbuntuMono-Italic.ttf      960b2bc286c2ff7d49073303858c65e1fc9013c17a971b61123b02c39454ef75
字体  UbuntuMono-BoldItalic.ttf  bd255784bb87b5c41513a12a86f0f9cf061bce4e8256d3bfe7234611002e8f48
词库  data/pinyin_full.tsv          9e2f769fea004dfd7efa5bacc5b602ab0747290b6af213b093a25e129b0adfa3
```

## 随包库的构成

- `lib/` 内是目录包运行所需的非基线依赖（Qt、ICU、xcb 相关等），以 `$ORIGIN` 相对 rpath 定位。
  DEB 不携带该目录，Qt 与基础运行库由 deepin 25 的系统包提供。
- **不随包**：glibc/ld-linux、Mesa/GL/EGL/DRM（GPU 用户态，必须与宿主驱动配套）、libwayland-*、
  `libsystemd`（由系统提供）。这些属于目标系统桌面的运行前提，不是要求用户补装的应用依赖。
- Qt5 包以 `-no-opengl -no-egl` 构建，不要求 mesa；Qt6/deepin 25 包仍使用桌面的 Mesa/GL 用户态，
  `check_target_ready.sh` 会检查并报告缺失。两份包都要求对应基线的 glibc、可用 X11 会话；
  不需要系统输入法（内置拼音自带词库，默认关闭）。

## 已知许可事项

- Qt 使用 LGPL-3.0 动态链接；再分发时保留本清单与许可证文本，并允许用户替换 Qt 库（本包未做任何
  阻止替换的处理）。
- 字体为 OFL-1.1：允许嵌入与再分发，保留版权声明与许可证；若修改字体文件需改用不同名称。
- 词库数据为 MIT：保留版权与许可声明。
