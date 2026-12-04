# quickjs 2025-04-26

- 来源：https://bellard.org/quickjs/quickjs-2025-04-26.tar.xz（MIT，LICENSE 随目录分发）。
- 用途：模块图 ELK 布局引擎的宿主解释器（运行 resources/elk/elk.bundled.js）。
- 只取库文件：quickjs.c/h、quickjs-atom.h、quickjs-opcode.h、libregexp.c/h、
  libregexp-opcode.h、libunicode.c/h、libunicode-table.h、cutils.c/h、dtoa.c/h、list.h。
  未包含 quickjs-libc（嵌入引擎不提供 std/os 模块）与 qjs/qjsc 工具。
- 本地修改：无。
- 构建由根 CMakeLists.txt 的 quickjs 静态库目标组织（-D_GNU_SOURCE -DCONFIG_VERSION，-fwrapv）。
