# 第三方源码本地修改记录

本目录中的上游源码保持版本固定（见 `../docs/m0-环境盘点.md` 第 3 节的哈希）。任何本地改动都在此登记，
上游升级时按本表逐条复核，避免静默漂移。

## scintilla 5.6.9

### 补丁 P01：移除对 Qt6Core5Compat 的依赖

- 原因：Scintilla 的 Qt 端口在非 UTF-8 代码页路径调用 `QTextCodec`（属于 Qt6Core5Compat）。
  ENV-D25 只有该模块的运行库、没有开发头；并且少链接一个 Qt 模块可以缩小随包依赖面。
- 新增文件：`scintilla/qt/ScintillaEditBase/TextCodecCompat.h`
  实现端口实际用到的子集：`codecForName`、`toUnicode`、`fromUnicode`、`canEncode`；
  支持 UTF-8 与 ISO-8859-1/US-ASCII，其余名称退化按 UTF-8 处理且不返回空指针。
- 改动（仅替换 include，共 3 处）：
  - `scintilla/qt/ScintillaEditBase/PlatQt.h`：`#include <QTextCodec>` → `#include "TextCodecCompat.h"`
  - `scintilla/qt/ScintillaEditBase/PlatQt.cpp`：同上
  - `scintilla/qt/ScintillaEditBase/ScintillaQt.cpp`：同上
- 影响面：只影响 `codePage != SC_CP_UTF8` 的分支。编辑器固定使用 UTF-8，产品边界不承诺 GBK 等编码自动识别。
- 不改动上游算法逻辑；若未来需要真正的多代码页支持，改为显式引入 ICU/iconv 并重新评估随包依赖。

### 补丁 P02：子控件的客户端矩形以自身原点为基准

- 原因：主编辑视口是 scroll area 的子控件。给编辑区加顶部边距（转储文件顶部的列号标尺用
  `setViewportMargins(0, h, 0, 0)`）后，`viewport()->frameGeometry()` 带上了这段下移量，
  而 `Window::GetClientPosition()` 原样把它返回。Scintilla 用这个矩形作为**绘制坐标系原点**
  （`Editor::GetClientRectangle()` → `wMain.GetClientPosition()`，文本裁剪区
  `rcTextArea.top` 也取它），于是视口最顶一行的文字被裁掉、只剩行号——滚动到哪一行，
  哪一行就「消失」。Qt 绘制面就在视口自身，坐标必须相对控件左上角。
- 改动（仅 `scintilla/qt/ScintillaEditBase/PlatQt.cpp` 的 `Window::GetClientPosition()`）：
  子控件（`parentWidget()` 非空）返回 `PRectangle(0, 0, w, h) * scale`；顶层窗口
  （calltip / listbox 用 `Qt::ToolTip` 独立窗口）仍返回真实位置，供它们贴边定位。
- 影响面：所有编辑器视口的坐标换算回到正确的局部原点；无顶部边距时两者数值相同，
  非转储视图行为不变。
- 回归证据：`tst_editor_view::dumpRulerDoesNotClipTopVisibleLine`（回退本补丁即失败：
  「视口最顶一行的文字被裁掉了（只剩行号）」）。

### 补丁 P03：编辑器与输入法共用字体列表

SVEdit 在 SCI_STYLESETFONT 的单个 UTF-8 字符串中用 U+001F 分隔有序字体名。Qt 端口 PlatQt.cpp 和 ScintillaEditBase.cpp 同步解码。输入法查询先读取所需字节数，再分配缓冲区，避免长字体列表超出原有的 64 字节。单字体不含分隔符。回归见 tst_editor_view::mixedFontListForEditorAndInputMethod。

### 5.6.7 → 5.6.9 升级记录（2026-11-04）

- 上游 5.6.8（2026-10-31）：行首定位不再强制排版以提速、词素缓存上限 30→40 字节、字符类别与大小写转换升到 Unicode 17、
  修批量删除优化引起的变更历史撤销崩溃（另含 Win32 专属修复）；5.6.9（2026-11-02）：修 5.6.8 的 XPM 图标颜色回归。
- 升级前对原版 5.6.7 tarball 做全量 diff 审计：除 P01 外无未登记本地改动；升级后用 `scintilla569.tgz`
  再复核一遍：`diff -r` 只剩 P01 三处 include 与新增的 `TextCodecCompat.h`。
- P01 三处 include 在 5.6.9 中行号不变（PlatQt.h:36 / PlatQt.cpp:37 / ScintillaQt.cpp:22），原样重放。
- `qt/ScintillaEditBase/ScintillaEditBase.pro` 的 SOURCES 相对 5.6.7 无变化，根 CMakeLists 源清单未动；
  上游删除了 `scripts/FilterPixels.py`（构建辅助脚本，构建不引用），随包移除。

## lexilla 5.5.4

- 无本地修改。`lexers/LexVerilog.cxx` 通过 `SCI_SETLEXERWORDS`（0..4 五组关键字表）与
  `fold.*`、`lexer.verilog.*` 属性在应用侧配置，不改词法器源码。

## 构建方式说明

上游提供 qmake 工程（`ScintillaEditBase.pro`），本仓库不用 qmake 构建，改由根 `CMakeLists.txt`
按 `.pro` 的 `SOURCES` 列表等价地组织静态库目标；源文件清单变更时需同步该列表。

## 许可证与再分发（待落实项）

| 组件 | 上游许可证文件 | 状态 |
|---|---|---|
| Scintilla 5.6.9 | `third_party/scintilla/License.txt` | 已随包保留，需按分发模式核对义务 |
| Lexilla 5.5.4 | `third_party/lexilla/License.txt` | 同上 |
| Qt 6.8（系统安装，最终需随包携带运行库） | LGPL-3.0（含例外条款） | 待确认打包方式与许可证文本、可重链接要求 |
| 霞鹜文楷等宽 Regular | 目录内未附带许可证文件 | **阻塞**：分发前必须取得上游 OFL 文本与版权说明 |
| 拼音引擎与词库 | 未定 | 待选型后落实；原型词库为本项目自生成，不引用第三方词库 |
