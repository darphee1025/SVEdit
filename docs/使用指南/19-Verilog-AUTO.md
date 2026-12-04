# Verilog AUTO

内置生成器、AUTO 库与模板、Emacs 可选后端。

## 内置生成器

- 右键“Verilog AUTO”可生成/刷新、删除或注入；支持 `AUTOARG`、`AUTOINPUT`、`AUTOOUTPUT`、`AUTOINOUT`、`AUTOWIRE`、`AUTOREG`、`AUTOREGINPUT`、`AUTOINST`、`AUTOINSTPARAM`、`AUTOOUTPUTEVERY`、`AUTOTIEOFF`、`AUTORESET`、`AUTOSENSE/AS`、`AUTOUNUSED`、`AUTOUNDEF`、`AUTOINOUTMODULE`、`AUTOINOUTPARAM`、`AUTOINST .*`、`AUTOINJECT`。

- 在 HDL 文件里输入 `/*AUTO` 后按 `Ctrl+Space`，可直接补全这些注释指令（带 `*/`）；`AUTOINOUTMODULE/PARAM` 会留下模块名 Tab 停靠点，不需要记完整拼写。

- AUTO 库与模板：识别 `verilog-library-directories/files/extensions/flags`（`-y`、`+incdir+`、`+libext+`、`-v`、`-f/-F`），跟随 include 传播 define/module；`AUTO_TEMPLATE` 支持多模块、`@`、端口正则、`[]`/`[].[@]`、`AUTONOHOOKUP` 和常用算术 Lisp 子集。

- AUTOWIRE 合并总线切片/拼接；AUTOSENSE 排除 memory；AUTORESET 支持 blocking-in-non、reset-widths、assignment-delay 并跳过 struct/memory；AUTOINST 支持 param-value 与 interface/modport。

## Emacs 后端（可选）

- 右键“Verilog AUTO → 用 Emacs 生成/刷新”由用户显式选择，调用系统 `emacs` 的 verilog-mode 展开；默认仍走内置实现，不自动优先。未安装 Emacs 时明确提示，不会静默回退到内置实现。

- `AUTO_TEMPLATE` 里的 Lisp 表达式按 Emacs 原样求值，因此比内置的算术 Lisp 子集更完整。`SVEDIT_EMACS` 可指定可执行文件；子进程继承项目 `-env`（已展开，含 `PROJECT_DIR`），文件尾 `verilog-library-directories` 里的 `$PROJ_ROOT` 等引用可用。

- 展开在源文件同目录的隐藏临时副本上进行，相对 `-y`/`+incdir+` 库路径按副本所在目录解析，结束即删。源文件不被 Emacs 改写；成功后结果一次性替换文档，一次 `Ctrl+Z` 整体还原。

- 超过 400 ms 才显示可取消的进度框；进度框出现前文档又发生变化，则本次结果作废并告知。命令行输出（成功摘要、失败原因与完整 backtrace）进入通知中心。

- 文件尾 Local Variables 只取安全项（库目录、文件、扩展名与 flags），`eval:` 中的 Lisp 不执行。
