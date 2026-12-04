# 仓库协作约定（SVEdit）

面向在本仓库工作的编码代理与贡献者。只收录**从代码里看不出来、但违反就会返工或伤及用户数据**的约定；
实现细节请直接读代码与 `docs/`。

> 本机私有内容（个人环境地址、截图与分享通道、协作与 UI 决策偏好）记在 `AGENTS.local.md`，
> 该文件在 `.gitignore` 内、不会随仓库分发。若它存在，一并遵循。

## 构建与验证：两条线都要跑

同一份源码同时服务 Qt 6（deepin 25 宿主）与 Qt 5.15（CentOS 7.9 / Rocky 8.10 基线）。
**Qt5 线必须进基线容器编**：宿主只有 Qt5 运行库、没有 dev 包（`pkg-config --exists Qt5Core` 失败），
且只有容器里的 glibc 2.17 才能让 `tools/check_glibc.sh centos7` 闸门有意义。只在宿主跑 Qt6，
等于没验证基线。

```sh
# A. 宿主 Qt6
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DSVEDIT_QT_MAJOR=6
cmake --build build -j8 && QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure

# B. 基线容器 Qt5（增量，不重编 Qt、不重打包）
docker run --rm --user 1000:1000 -e HOME=/tmp -v "$PWD:/src/svedit" svedit-baseline-c7:latest \
  bash -lc 'cd /src/svedit && source /opt/rh/devtoolset-10/enable \
            && cmake --build build-c7 -j8 && ctest --test-dir build-c7'
```

- 容器 `build-c7` 缓存登记的是容器内路径 `/src/svedit`，在宿主直接 `cmake -S . -B build-c7` 会报
  CMakeCache 目录不一致——只能在容器里构建。
- 想看**全部** Qt5 编译错误而不是第一个，给 `cmake --build` 追加 `-- -k`。
- 测试目标数量随功能增长（2026-10-30 为 60 个），文档里不要固化数字，以 `ctest` 汇总行为准。
- 需要真实 pty 的终端用例统一在函数首行调用 `REQUIRE_PTY()`（`tests/PtyGuard.h`）：宿主环境没有
  `/dev/ptmx`（受限沙箱、精简容器的 `/dev`）时这些用例记 skipped 而不是 failed。桌面与
  `svedit-baseline-c7` 容器都有 pty，那两层仍按真实结果判定，不会掩盖失败。
- 容器只能证明符号、依赖闭合与 offscreen 逻辑；字体渲染、输入法隔离与真实桌面行为必须在目标机
  按 `验收指南.md` 的 AT 条目取证。界面改动还要启动 `dist/svedit-centos7/svedit` 实窗看一遍，
  Qt6 上调好的固定宽/最大宽在 Qt5 字体下可能截断中文标签。本机想先看 Qt5 实窗，
  用 `packaging/x11fwd/README.md` 的容器 + `ssh -X` 流程（步骤、交互与常见坑都在那份文档里）。

## Qt 版本兼容：只用两版都能编译的 API

`.cnb.yml` **只在 `tag_push` 触发**，push/PR 不构建；首次远程构建仍是 Qt5/Qt6 的首次编译——
混进 Qt6-only API 会直接把 Release 卡住（`v261030.6` 即因 `QMouseEvent::globalPosition()` 失败，
该接口 Qt 6.0 才有，Qt5.15 用 `globalPos()`）。

- 优先选两版通用的写法（如 `globalPos()`、`QPoint`），保持单一代码路径。
- 确实只有在另一版本不存在的接口时，才把差异吸收进 `src/compat/QtCompat.h/.cpp`；该头文件的原则是
  「只吸收版本差异，不放业务逻辑」，且不引入 `Qt6Core5Compat`/`QTextCodec`。
- 新增 Qt 调用前，先在容器里编一次，别留给流水线发现。

## 发版：闸门在前，约定在后

完整步骤见 `packaging/README.md` 的「发版 checklist」。要点：

1. **先在容器里跑 B 线（编译 + ctest）通过**，才允许打 tag。
2. `resources/changelog.txt` 顶部追加一行 `vYYMMDD.N <摘要>`，摘要与 tag 消息逐字一致。
3. annotated tag：`git tag -a vYYMMDD.N -m "<摘要>"`，然后 `git push origin main vYYMMDD.N`。
4. tag 流水线自动产出 Qt5/Qt6 两份含依赖的 tar.gz、deepin 25 DEB 与各自 SHA-256，并做 clean
   deepin 25 DEB 安装冒烟；若还需本地 `dist/`，用相同 `SVEDIT_VERSION=<tag>` 重跑两条 build_app.sh。
5. 已推送的 tag 不改写、不强制更新；后续修复用新提交 + 新 tag，由用户决定。
6. 只提交与本次发布相关的跟踪文件；未跟踪的计划类笔记（`AI功能计划.md`、
   `Excalidraw预览编辑计划.md`）保持原样，不要 `git add -A` 扫进来
   （`目标计划.md`、`输入法体验优化计划.md`、`验收指南.md` 是正常跟踪文件，随改动更新并提交）。

## 文档同步：可见改动即文档改动

**改动已有面板/动作的可见行为之前，先查 `docs/行为契约.md`**：那里记录了用户确认过、不得静默回退的边界
（每条都带来由和测试函数名证据）。新增的同类约定往那份文件补，不要只留在对话或注释里。

**涉及颜色之前，先查 `docs/语义色档位.md`**：错误/警告/提示/信息四档的定义、各主题实色与底色推导规则
都在那里。状态色走 `semanticColorHtml()` / `statusIconHtml()`，不要在面板里硬编码 `#rrggbb`；
改锚点会同时移动 9 个主题的实色，先改文档再改代码，`tst_theme_semantic` 是这道护栏。

一批用户可见的改动落地后，同一次文档 pass 内更新：

- `docs/使用指南/*.md`（F1 唯一内容源）——新菜单/按钮/快捷键/默认值/模板格式；每份只讲一个主题；
- `README.md` 特性清单；
- `验收指南.md`——扩展或修正对应 AT 用例，保持「操作/预期/证据」结构，证据引用真实测试函数名；
- 随包副本 `dist/svedit-centos7/share/svedit/usage-guide.html`（重打包时自动带上）。

`build/resources/usage-guide.html` 由纯 CMake 脚本在构建时生成，不手工编辑；发布包校验会逐文件重算
Markdown 指纹，源文件变更后必须重新构建。生成器支持标题、段落、列表、表格、围栏代码、引用提示及
行内代码/粗体/链接；内部链接只允许指向本目录 Markdown 或其标题。新文档必须恰好一个一级标题。

## 测试输入与工作目录

- 用户提供的真实 EDA 工程/文件列表是**只读测试输入**：不写回、不改权限、不提交。
- 验证一律用 `/tmp` 下的 scratch 目录与 `SVEDIT_STATE_DIR` 独立状态目录；`.svedit-project`
  临时件也放 scratch。
- 不读写 `P4PASSWD` 等凭据；Perforce 相关测试只碰本地假环境。
- 调试用的应用实例自己启动自己收；不要杀不属于自己的 `svedit` 进程。

## 提交信息

中文、`type:` 前缀（`feat:`/`fix:`），正文用 `-` 列点说明改了什么与为什么。行为契约的边界
（例如「GV模式」是受限子集而非完整 Vim、内置拼音默认关闭且模糊音按需）在描述时不要夸大。
