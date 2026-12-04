# Lint 参数与诊断速查

预设自动参数、额外参数、常见诊断和官方参考。

本文讲 slang 与 Verilator 预设的命令行参数、常见诊断和排查顺序，以及自定义工具的
执行目录/指令/清理模型。工具本身仍在“设置 → Lint 工具”配置；预设的“额外参数”会追加到
SVEdit 已生成的参数之后、文件列表之前，按空格/单双引号拆分，不经过 shell。顶层、包含目录和宏
由工程配置自动传入，通常不需要在额外参数里重复。自定义工具的执行指令整条交给
配置的执行 shell `-c`（默认 `/bin/sh`），SVEdit 不再拼接参数。

## 预设自动传入什么

- slang：`--single-unit --lint-only --diag-json <临时文件>`，以及顶层 `--top`、包含目录 `-I`、宏 `-D`。

- Verilator：`--lint-only -Wall -Wno-fatal -sv --timing`，以及 `--top-module`、`-I`、`-D`。

- 文件列表始终放在最后。重复选项是否覆盖取决于工具本身；不要在额外参数里再堆路径。

## slang 常用参数

| 参数 | 作用 |
|---|---|
| `--error-limit=N` | 最多输出 N 条错误；`0` 表示不限制。 slang 自身默认 64；SVEdit 预设默认 `200`，可改大或改 0。 |
| `-Wnone` | 关闭全部警告（不影响错误）；只适合临时排查错误。 |
| `--ignore-unknown-modules` | 找不到模块/接口/程序定义时不报错； 适合只 lint 局部文件或缺少库的环境。 |
| `--suppress-warnings <路径>` | 只抑制匹配路径里的警告， 不是“关闭全部警告”；要全关用 `-Wnone`。 |
| `--std latest` | 按最新 SystemVerilog 标准解析；旧工程通常不需要。 |

## Verilator 常用参数

| 参数 | 作用 |
|---|---|
| `-Wno-EOFNEWLINE` | 忽略文件末尾缺换行。`-Wall` 会打开这条 本应默认关闭的风格警告；SVEdit 预设默认关闭它。 |
| `-Wno-UNUSEDSIGNAL` | 忽略未使用信号。准备清理时先不要加， 清理完仍要保留的调试信号再局部抑制。 |
| `-Wno-WIDTH` | 忽略位宽组（`WIDTHEXPAND`/`WIDTHTRUNC` 等）；定位真实截断问题期间不建议全局关闭。 |
| `-Wno-fatal` | 警告不升级为致命错误；SVEdit 已默认传入。 |

## 常见诊断怎么处理

- `[TooManyErrors] too many errors emitted, stopping now [--error-limit=]`： slang 达到错误上限。把额外参数改成 `--error-limit=200`（更多）或 `--error-limit=0`（不限制）；错误极多时先修第一批根因，避免一次铺满问题面板。

- `[EOFNEWLINE] Missing newline at end of file (POSIX 3.206)`： Verilator 的换行风格警告。在源码末尾补一个换行，或保留默认参数 `-Wno-EOFNEWLINE`；它不影响仿真/综合结果。

- `%Warning-WIDTH` / `WIDTHEXPAND` / `WIDTHTRUNC`： 运算符两侧位宽不一致。先查真实截断/扩展，确认为风格问题再考虑 `-Wno-WIDTH`， 不要一上来全局关闭。

- `%Warning-UNUSEDSIGNAL`：信号声明后未使用。确认不是遗漏连接后清理源码； 需要暂时保留调试信号时再加 `-Wno-UNUSEDSIGNAL`。

- 问题面板的“来源”会筛成刚运行的 `slang`/`Verilator`；带文件位置的 条目可点击跳转，没有源码位置的问题收进顶部汇总行、展开后不跳转。解析不出的输出行不会伪造位置。

## 排查顺序与官方参考

1. 先确认“设置 → Lint 工具”里安装目录有效，状态行能找到可执行文件。

1. 先跑一次不带额外参数的预设，区分“工程/环境问题”和“参数问题”。

1. 只加最小必要的参数；每次改一项，避免多个 `-Wno-*` 掩盖根因。

1. 涉及宏/包含目录时，先修项目 `-I`/`-D`，不要在额外参数里重复堆路径。

1. 官方完整说明：[slang Command Line Reference](https://sv-lang.com/command-line-ref.html)、 [slang Warning Reference](https://sv-lang.com/warning-ref.html)； [Verilator Errors and Warnings](https://verilator.org/guide/latest/warnings.html)、 [Verilator Executable and Argument Reference](https://verilator.org/guide/latest/exe_verilator.html)。 点击会用系统浏览器打开。

## 自定义工具：执行目录、执行指令与清理

- “执行目录”是本次命令的工作目录；留空用工程目录，支持 `~`、 `{projectdir}`、`{tmpdir}` 与相对路径。目录不存在会在启动前报错。

- “执行 shell”是可编辑下拉，预设 /bin/sh、/bin/bash、/bin/csh、/bin/tcsh，也可直填任意路径； “执行指令”与“清理指令”都经该 shell `-c` 执行，可写管道与重定向。默认 /bin/sh。 csh 语法的 setup 脚本选 /bin/csh 或 /bin/tcsh 能过语法层，但非交互 `-c` 不继承交互 shell 的 `$_`、alias 等上下文（依赖 `$_` 自定位的脚本需在命令里自行补值）。占位符 `{files}`、`{filelist}`、`{incdirs}`、`{defines}`、 `{top}`、`{projectdir}`、`{tmpdir}` 会按单个参数加引号。 点输入框右侧的 `?` 查看同一份列表。

- 没有“可执行文件是否存在”的预检：命令写错时，启动失败或退出码/输出会作为错误进入问题面板 或通知；自定义工具不要求先有 SVEdit 文件集，预设仍需要。

- “清理指令”只由工具栏 Lint 菜单最后一项“清理外部工具”执行：按工具列表顺序，空值跳过， 单个失败不阻断后续，结束在状态栏汇总；失败时弹带详情的警告框。清理输出不进入问题面板。

- 旧配置里的 `{tool}` 在加载时替换为带引号的原可执行文件路径；空命令迁移为 “原路径 + `{files}`”。迁移后不再显示可执行文件字段。

- 关键字规则与预设相同；“模板”菜单可选 VCS、Xcelium 或“编写说明…”。选择模板会替换当前关键字框，先复制留存自定义规则；模板不改执行指令与清理指令。

## 自定义工具：编写关键字模板

关键字规则按工具输出的每一行匹配；命中后生成一条问题，未命中的行仍保留在日志里。
“模板”菜单只提供两种起点：**VCS** 覆盖 `Error-[代码]`、`Warning-[代码]`、`Error!`、`Warning!`、
`Error:`/`Warning:` 与 `UVM_ERROR/UVM_FATAL/UVM_WARNING`；**Xcelium** 覆盖
`xmvlog/xmelab/xmsim` 的 `*E/*W` 与相同 UVM 行。工具版本、启动脚本或自定义诊断可能改变格式，
所以其他工具应照下面的方法编写，而不是直接套用最宽泛的 `.*`。

1. 先运行一次工具，从日志里复制一条错误和一条警告的**完整原文**。
2. 每行写一条规则：`error|正则` 或 `warning|正则`；还支持 `notice|`、`info|`。
   不带档位前缀时按 error；空行与 `#` 开头的行跳过。
3. 在正则里用 `(?<file>…)`、`(?<line>…)`、`(?<col>…)`、`(?<message>…)`
   提取路径、行、列与消息。行、列从 **1** 开始，SVEdit 显示时转成编辑器内部坐标。
4. `file` 写工具实际输出的路径；相对路径按“执行目录”解析。没有命名分组时，
   解析器会尝试从整行提取 `路径:行[:列]`，因此简单工具可以少写几个分组。
5. 先写一条规则并运行验证，再补警告或其他格式。检查正则的括号、转义和前缀是否与原文一致。

例如原文是：

```text
Error: rtl/top.sv:12:4: syntax error
```

对应规则写成：

```text
error|^Error:\s*(?<file>[^:]+):(?<line>\d+):(?<col>\d+):\s*(?<message>.*)$
```

同一格式的警告再写一条，把档位前缀和开头的 `Error` 改成 `Warning`。设置页的
“模板 → 编写说明…”也提供这份步骤与示例。
