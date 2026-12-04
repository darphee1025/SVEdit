# 构建与打包说明

第一版按系统分别构建（目标计划 4.4）。两条构建线共用同一份源码与同一套测试。
发布 tag 时，同一条 CNB 流水线产出 Qt5 与 Qt6 两份便携目录包、deepin 25 DEB，以及各自的 SHA-256。
所有 `.tar.gz` 都是包含依赖、解压即运行的目录包；DEB 则尽量使用系统包。

## 路线 A：本机 Qt6（deepin 25，已验证）

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DSVEDIT_QT_MAJOR=6
cmake --build build -j16
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
bash tools/make_bundle.sh --build build --out dist/svedit-deepin25 --baseline deepin25
```

打包机制已在本机实测：`ldd dist/svedit-deepin25/bin/svedit` 显示 Qt6 与 libstdc++ 全部解析到
`dist/.../lib`（rpath 生效），包内 `./svedit` 可启动，`tools/check_glibc.sh deepin25` 通过。
`verify_bundle.sh` 会核对全部随包 ELF 的依赖闭包，并拒绝 Qt 或 C++ 运行时回落到构建机。

## 路线 C：deepin 25 DEB（使用系统 Qt）

在 deepin 25 构建镜像内运行 `packaging/deepin25/build_app.sh`，会依次完成 Qt6 编译、全量测试、
便携目录包及 DEB 打包。DEB 使用 `$BUILD/bin` 中未打便携 rpath 的二进制，资源复制自已校验的目录包，
不携带 `lib/` 或 Qt `plugins/`；依赖由 `dpkg-shlibdeps` 推导，并显式覆盖动态加载的 Qt 平台插件。

```sh
docker build -f packaging/deepin25/Dockerfile -t svedit-deepin25-builder .
docker run --rm --user 1000:1000 -e HOME=/home/svedit \
  -e SVEDIT_VERSION="$(git describe --tags --abbrev=0)" \
  -v "$PWD:/src/svedit" svedit-deepin25-builder
# dist/ 下生成 svedit-deepin25/、对应 tar.gz、deb 与两份 sha256
```

DEB 的安装布局为 `/usr/lib/svedit/bin/` 放真实程序和拼音索引生成器，`/usr/bin/svedit` 是指向共享
启动器的符号链接，资源位于 `/usr/share/svedit/`。图标按 `hicolor/<N>x<N>/apps/` 标准目录安装；DEB 自带
`postinst` 与 dpkg trigger，安装或升级后刷新 desktop 数据库和 `/usr/share/icons/hicolor` 图标缓存。
`verify_deb.sh` 在解包目录中验证启动与资源根目录；`smoke_install.sh` 只用于一次性 clean deepin 25 容器，
通过 apt 安装本地 DEB 并再次启动验证。

## 路线 B：manylinux2014 容器 Qt5（一份产物同时覆盖 CentOS 7.9 与 Rocky 8.10，已跑通）

```sh
# 取官方校验值（脚本强制要求，避免用未验证源码构建可分发产物）
curl -s https://download.qt.io/archive/qt/5.15/5.15.2/single/qt-everywhere-src-5.15.2.tar.xz.sha256

packaging/manylinux2014/run_container_build.sh <上面得到的 sha256>
```

镜像底层是 CentOS 7（glibc 2.17），自带 devtoolset 新编译器，解决“CentOS 7 自带 gcc 4.8 编不动
Qt 5.15/C++17”的问题。Qt 配置使用 **system FreeType + fontconfig**（Qt 5.15 的 fontconfig
特性同时要求 system-freetype），因此能直接用平台字体库发现系统字体；首次构建会编译 Qt 5.15
（几十分钟量级，作为镜像层缓存），之后挂载源码增量构建，产物落在 `dist/svedit-centos7`，并自动
执行 `tools/check_glibc.sh centos7` 闸门。

**Rocky 8.10 不需要单独构建**（2026-10-19 用 `rockylinux/rockylinux:8.10` 实测：glibc 2.28 /
最高 `GLIBC_2.28`、libstdc++ 最高 `GLIBCXX_3.4.25`、`CXXABI_1.3.11`，均高于 CentOS 7 上限，
glibc 与 libstdc++ 对消费方向前兼容）。所以这一条构建线同时服务两套 RHEL 系环境，闸门按最严的
`centos7` 判定即可。但**仍要在 Rocky 8.10 真机上跑一次免管理员验证**（AT-17）与输入法路由探针
（`tools/ime_probe/run.sh`）——符号上限达标不等于桌面会话、Mesa 驱动与输入法框架组合一致。

## 先跑预检，再跑完整构建

CentOS 7 已 EOL：`mirrorlist.centos.org` 停服、`vault.centos.org` 对部分网络返回 403，
容器里 `yum install` 会直接失败。`fix_centos7_repos.sh` 会自动探测可用镜像
（当前实测：清华 TUNA 可用，vault.centos.org 403）并改写仓库；`build_qt5.sh` 在依赖安装
失败时会自动调用它重试一次。

先跑预检（几分钟，把源、缺包、configure 选项这类失败模式提前暴露）：

```sh
packaging/manylinux2014/preflight_qt5.sh          # 校验值自动从官方 .sha256 获取
```

通过后再跑完整构建（编译 Qt 5.15，几十分钟量级，做成可缓存的镜像层）：

```sh
packaging/manylinux2014/run_container_build.sh <同一个 sha256>
```

源码包缓存在 `build/qt-cache/`，预检和完整构建共用，不重复下载 1 GB。

实操中省时间的一步：Qt 编译完成后把容器 `docker commit` 成基线镜像
（`docker commit svedit-qt5build svedit-baseline-c7`，约 2 GB），之后改代码只需
`docker run --rm -u $(id -u):$(id -g) -v $PWD:/src/svedit svedit-baseline-c7 bash -lc 'cd /src/svedit && bash packaging/manylinux2014/build_app.sh'`
增量重链应用，不必重编 Qt。源码树在挂载卷里，不会被烘进镜像层。

预检结果（Qt 5.15.2，manylinux2014）：依赖 21 个包全部装上（含自动改写 vault 源那条链路）、
源码 sha256 校验通过、configure 选项自校验通过（58 项）、配置生成成功；解压后源码占 3.8 GB，
编译预计还需同等量级。

**打包取舍**：便携包只带 `platforms/libqxcb.so` 和 `imageformats/libqgif.so`、`libqico.so`、
`libqjpeg.so`。minimal/offscreen/eglfs/wayland/vnc 等插件不进入目录包；其中 vnc 会引入
QtNetwork/OpenSSL，其余不是桌面启动所需。Qt5 与 Qt6 共用这份白名单，`verify_bundle.sh` 会拦截
任何链接网络栈的随包组件。Qt5 还排除 libgcrypt/libgpg-error，改由宿主提供成对版本，避免在
Rocky 8.10 上用包内旧 libgpg-error 劫持宿主 libgcrypt（`gpgrt_lock_lock` 未定义）导致 xcb
插件加载失败。当前本机 Qt6 目录包为 58 个随包库，自检 47 项通过、0 失败。

**一处待编译后才能定论的疑点**：配置摘要里 `EGL = no`、`EGL on X11 = no` 符合预期，
但 `OpenGL: Desktop OpenGL = yes` —— 我们无法从摘要判断 `-no-opengl` 是否真的把 libGL 依赖去掉了
（摘要那行可能反映的是"构建机能找到 libGL"而不是"最终会链接"）。判据已经做成硬闸门：
构建后用 `ldd libqxcb.so` 检查是否还依赖 `libEGL/libGL`，仍依赖就报错退出。
若闸门失败，下一个要试的选项是 `-no-feature-opengl`。

## 目标机就绪检查（随包携带）

`tools/check_target_ready.sh` 会被复制进包根目录。用法：把包拷到目标服务器后，
**用实际使用的普通账户**在该机上执行 `./check_target_ready.sh .`。它检查五组内容：
架构与账户、glibc/GLIBCXX 是否满足产物要求、从包内 ELF 推导出的"必须由宿主提供的库"能否解析
（`ldd` 的 not found 是权威判据，不靠猜清单）、图形会话与**键盘路径**（`QT_IM_MODULE` 指向连不上的
输入法会导致键盘完全失效，见 `docs/输入法路由实测.md` 第 7 节）、随包资源与状态目录可写性。
退出码 0 才算通过；失败时把完整输出贴回来。

## 脚本清单

| 脚本 | 作用 | 本机验证状态 |
|---|---|---|
| `tools/check_glibc.sh` | 检查产物最高 `GLIBC_`/`GLIBCXX_` 符号版本是否超基线 | 已验证：对当前 Qt6 产物，centos7 判定失败（2.38/3.4.29），deepin25 判定通过 |
| `tools/make_bundle.sh` | 组装免安装目录包（可执行 + 非基线库 + Qt 插件 + 资源 + qt.conf + 启动入口） | 已验证：Qt6 包内依赖闭合、可启动 |
| `tools/capture_m0_evidence.sh` | 真实 X11 会话的输入/字体取证 | 已验证（见 docs/m0-验证结果.md） |
| `packaging/manylinux2014/build_qt5.sh` | 容器内构建最小 Qt 5.15（`-system-freetype`/`-fontconfig`、自带 xcb/第三方库） | 已完整编译（先做成 `svedit-baseline-c7` 基线镜像层，CNB 侧按哈希复用） |
| `packaging/manylinux2014/build_app.sh` | 容器内配置/构建/测试/打包 | 已执行通过（产出 dist/svedit-centos7） |
| `packaging/manylinux2014/run_container_build.sh` | 宿主机入口（完整构建） | 未执行 |
| `packaging/manylinux2014/preflight_qt5.sh` | **预检**：依赖 + 源码校验 + configure，不编译（几分钟） | 已执行并通过（2026-10-19） |
| `packaging/manylinux2014/fix_centos7_repos.sh` | 把 CentOS 7 的 yum 源改写到可用 vault 镜像（EOL 后必需） | 已在真 CentOS 7.9 验证 |
| `packaging/x11fwd/run.sh` | 起一个跑 sshd 的容器，宿主 `ssh -X` 进去验证转发链路（`TARGET=centos7` 真基线 / `TARGET=ubuntu2404` 可跑本机产物） | 已执行并通过 |
| `tools/verify_bundle.sh` | 离线包自检：结构/许可证/资源哈希/rpath/全部 ELF 闭包/Qt 来源/glibc/无网络栈/启动入口保护 | 本机 Qt6 与 Qt5/CentOS 7 均已执行，47 项通过、0 失败 |
| `packaging/deepin25/build_app.sh` | Qt6 全量构建、测试、目录包、DEB、tar.gz 与 SHA-256 的一体化入口 | 已实现 |
| `packaging/deepin25/build_deb.sh` | 生成使用系统 Qt 的 deepin 25 DEB | 本机已验证内容与解包启动 |
| `packaging/deepin25/verify_deb.sh` | 校验 DEB 元数据、系统依赖边界、安装路径与解包启动 | 本机已执行通过 |
| `packaging/deepin25/smoke_install.sh` | 一次性 clean 容器内用 apt 安装 DEB 并启动 | 已在干净 deepin 25 镜像执行通过 |

「在 Qt5 真窗口里跑产物并取证」的完整步骤（替换二进制、保持 ssh 存活、截图与颜色断言、
常见坑）见 `packaging/x11fwd/README.md`；`run.sh` 只覆盖转发链路与就绪检查。

## 随包范围：哪些库故意不带

`make_bundle.sh` 默认把"非基线依赖"全部收进 `lib/`（rpath `$ORIGIN/../lib`），
但**图形栈与输入栈中与宿主版本强耦合的库一律排除**，由目标系统提供：

| 排除项 | 原因 |
|---|---|
| `libGL/libGLX/libGLdispatch/libOpenGL/libEGL*/libGLESv*/libdrm/libgbm/libgallium*/libvulkan/libnvidia*` | Mesa/驱动用户态与内核 DRM、`dri/*.so` 驱动目录绑定；把构建机的 Mesa 拷进包里，到别的发行版代际就是"包内 libEGL 配宿主 DRI 驱动"，会 GL 初始化失败甚至启动即崩 |
| `libwayland-*` | 与正在运行的合成器版本耦合（只在原生 Wayland 会话下才需要） |

判据是**耦合方式**而不是"看起来像系统库"：`libxkbcommon` / `libxkbcommon-x11` 是纯协议库，
与随包携带的 `libX11`/`libxcb` 同级，所以**成对随包**（早先排除它们会造成"带 libxcb 却不带
libxkbcommon"的自相矛盾切分，而只做 X 转发的计算节点可能根本没装，产物会连启动都做不到）。
实测：包内 185 个库，进程加载的是 `lib/libxkbcommon*.so`（同源成对），
GL 仍取宿主副本；宿主最终只需提供 glibc、GL/DRI 用户态与 `libsystemd`。

这不算"要求用户补依赖"：图形栈属于目标系统提供的运行前提（桌面会话必然带这些库），
免管理员约束针对的是不允许要求用户为应用额外安装 Qt/输入引擎/字体等应用依赖。

实测（2026-10-19，deepin 25 Qt6 包）：排除生效，随包库 193 → 185（排除 GL/Wayland 8 个，收回 xkbcommon 2 个）；包内 `./svedit` 正常启动并渲染
（`/tmp` 快照，见 `docs/m0-验证结果.md` 的取证方式），`/proc/<pid>/maps` 证实进程加载的是
宿主的 `libEGL.so.1.1.0`、`libGLX.so.0.0.0`、`libwayland-client.so.0.26.0`，而不是包内副本。
脚本会打印一行"故意不随包携带：…"便于人工核对；`ldd` 结果里非包内路径的库就是目标机必须提供的清单。

## 已知取舍与待办

- **Qt5 分支已在容器里常态编译验证**（每次发版前跑，见下方「发版 checklist」）。移植层把版本差异
  收进 `src/compat/QtCompat`（UTF-8 校验自实现，不用 QTextCodec/Qt6Core5Compat）。历史教训：
  Qt6-only 的 `QMouseEvent::globalPosition()`（Qt 6.0 才有）曾让 tag `v261030.6` 的远程构建在
  Qt5 上直接编译失败；优先用两版通用写法（`globalPos()`），新增 Qt 调用先在容器编一次。
- 便携包体积主要由 Qt 及其非基线依赖构成；通过平台/图片格式白名单避免把主题、图标、Wayland、
  VNC 等无关插件及网络栈带入。DEB 不复制这些库，交由 deepin 25 的 apt 依赖体系统一管理。
- 打包脚本只搬运依赖，不改变依赖要求：在 glibc 2.38 上构建的产物打包后仍然不能在 CentOS 7.9 运行，
  最后一步的 glibc 闸门会直接判失败，这是有意设计。
- “内置拼音输入”是唯一开关，默认关闭 = 键盘完全交给系统输入法/基础键盘（目标计划 5.3）。
  开启后靠 `Qt::ImhHiddenText` 让系统输入法让路，该条件是否成立需在每台目标机用 `tools/ime_probe/run.sh` 确认。
- 容器能验证符号与依赖闭合、跑 offscreen 测试，但**不能**验证输入法隔离、字体渲染与真实桌面行为，
  这些必须在 CentOS 7.9 / Rocky 桌面环境按 AT-13/AT-15/AT-17 取证。
- Qt5 线以 `-no-opengl -no-egl` 构建（`build_qt5.sh` 已加），并在构建后硬检查 `libqxcb.so` 不再依赖
  `libEGL/libGL`：目标机可能只是经 `ssh -X` 使用的计算节点，未必装了 mesa，而 GL 用户态又不能随包携带。
  编辑器全走 QPainter 光栅，不需要 GL。**Qt5 已用 fontconfig 做 configure preflight，完整编译/打包仍以
  首个 CNB tag 为准**。
- CentOS 7 已 EOL，容器内 `yum` 需要指向 vault 源；脚本在缺包时会打印这一提示而不是静默失败。

## CNB tag 发版流水线（.cnb.yml）

推送发版 tag 时，CNB 会在同一条 `tag_push` 流水线中完成两条构建线：Qt5/CentOS 7 目录包、
Qt6/deepin 25 目录包，以及 deepin 25 DEB。两套 Qt 都运行全部 `ctest` 目标；目录包完成依赖闭包、
Qt 来源、glibc 与无网络栈校验；DEB 在干净 deepin 25 镜像中由 apt 安装并完成 offscreen 启动。
Release 挂载六个附件：三个产物与三个 `.sha256`。push/PR 不触发这条重流水线。

```sh
git tag -a v261030.7 -m "<与 resources/changelog.txt 同一句摘要>"
git push origin main v261030.7
```

tag 名正则接受任意 `v数字.数字…`（`^v[0-9]+(\.[0-9]+)*([.-][0-9A-Za-z]+)?$`），本仓库实际使用
日期序号式 `vYYMMDD.N`（同日多次发版递增 `N`）。

首次发版会在 CNB 的 Docker 服务里构建 `packaging/manylinux2014/Dockerfile`（编译 Qt 5.15.2，
几十分钟量级），并按 Dockerfile 与 `build_qt5.sh` 的哈希缓存。deepin 25 镜像固定到
`linuxdeepin/deepin:25` 的 digest，按 `packaging/deepin25/` 下构建脚本哈希缓存；应用源码变化
不会重建这两套基础镜像。应用构建/测试容器均以 UID 1000 运行，避免 root 绕过 `chmod 444`
只读判据（`tst_perforce`）。Qt 源码仍从清华镜像下载并用固定 SHA-256 校验。
制品库登录使用 CNB 内置 `$CNB_TOKEN`；登录或拉取失败会在“准备两套构建镜像”阶段明确报错。
若仓库未开启 Docker 制品库或 token 无推送权限，镜像仍可在本次流水线的 Docker 服务内使用，
但会输出警告，后续执行无法复用缓存。

「准备两套构建镜像」阶段先 `docker image inspect`，节点上已有同标签镜像就跳过拉取——镜像标签即
内容哈希，命中说明不需要重建也不需要重新下载。Qt5 侧另有一层只加 ccache 的薄派生镜像
（`packaging/manylinux2014/Dockerfile.ccache`，ccache 3.7.7 取自 EPEL7 镜像站并校验 SHA-256）；
它故意与 Qt5 基线镜像分开哈希，改缓存层不会触发 Qt 5.15 整包重编。deepin 25 构建镜像的 apt
列表已含 ccache（4.10.2）。

编译缓存通过流水线级 `docker.volumes` 的 `/opt/svedit-ccache:copy-on-write` 卷持久化：作业容器
与嵌套 `docker run` 以同一路径把它挂成 `/ccache`，两条构建脚本检测目录可写后传入
`CMAKE_C/CXX_COMPILER_LAUNCHER`；目录不可写时打印提示并退回全量编译，不阻塞发版。**该卷是
节点本地缓存，不跨节点共享**；每次构建日志末尾的 `ccache -s` 统计可用于确认命中（首跑全 miss，
热跑应接近 100% direct hit）。本地手工验证同一机制：

```sh
docker run --rm --user 1000:1000 -e HOME=/tmp -v "$PWD:/src/svedit" \
  -v /tmp/svedit-ccache:/ccache -e CCACHE_DIR=/ccache svedit-baseline-c7:ccache-test \
  bash -lc 'cd /src/svedit && source /opt/rh/devtoolset-10/enable \
            && bash packaging/manylinux2014/build_app.sh'
```

两条构建脚本的测试统一 `ctest -j4`（各用例本就用独立状态目录，并发不改变语义），存在 `ld.gold`
时链接用 `-fuse-ld=gold`。2026-12-03 本机实测：Qt5 归零缓存后全量重编 487/487 direct hit，
脚本全程（配置+编译+ctest+打包）74 秒；deepin 侧冷跑 240 秒、热跑 116 秒（488/488 direct hit，
含 88 个测试、目录包与 DEB 的打包及校验）。

**跨节点复用靠 ccache 快照镜像**（v261204.0 之后）：节点卷为空时，「准备两套构建镜像」阶段先
`docker pull` 制品库里的 `svedit:ccache-snapshot`，用 `docker create` + `docker cp` 把缓存恢复
到卷里（快照是 `FROM scratch` + `ADD` 打进镜像的 tar 包）；卷里已有 `ccache.conf`（同节点二次
发版）就跳过往返。构建成功后由「更新 ccache 快照镜像」阶段（`allowFailure: true`）重新打包并
推送，缓存按 `CCACHE_MAXSIZE=2G` 上限轮换，快照体积随缓存走（实测约 0.1GB）。任何一步失败都只
打印提示、退回全量编译，不影响发版；构建日志里能看到「已从快照镜像恢复 ccache」或「节点卷已有 ccache，跳过快照恢复」。快照只存
编译产物、不含源码或凭据。本机按同一套 `tar → FROM scratch+ADD → docker create/cp` 往返实测：
Qt5 冷编译 88 秒填出 57MB 缓存，恢复到全新目录后全量重编 **488/488 命中、配置+编译 14 秒**
（按 CI 冷段约 100 秒估算，冷节点单线可省 80–90 秒）。

流水线发布的三类文件为：

- `svedit-centos7-<tag>.tar.gz`（含依赖的 Qt5 目录包）
- `svedit-deepin25-<tag>.tar.gz`（含依赖的 Qt6 目录包）
- `svedit-deepin25-<tag>.deb`（使用系统 Qt 的 amd64 DEB）

release 说明里的自动变更日志来自 `cnbcool/changelog`，首个 tag 或浅克隆历史不足时允许为空。

## 发版 checklist（人工约定）

流水线只做“tag 之后”的事，下面这些是**人在打 tag 之前 / 之后必须做的动作**，与 `AGENTS.md` 一致。

1. **基线闸门（打 tag 前，不可省）**：进容器把 Qt5 线编译 + 测试跑通。
   ```sh
   docker run --rm --user 1000:1000 -e HOME=/tmp -v "$PWD:/src/svedit" svedit-baseline-c7:latest \
     bash -lc 'cd /src/svedit && source /opt/rh/devtoolset-10/enable \
               && cmake --build build-c7 -j8 -- -k && ctest --test-dir build-c7'
   ```
   `-- -k` 让它报出**全部**编译错误而不是第一个。只在宿主跑 Qt6 不算验证过基线：
   `v261030.6` 就是这么把 Qt6-only 的 `QMouseEvent::globalPosition()` 带上 Release，远程 stage-2
   44 秒即失败（同一次修复后 stage-2 用 143 秒走完全绿）。
2. **changelog 先行**：在 `resources/changelog.txt` 顶部追加一行 `vYYMMDD.N <摘要>`；摘要与下一步的
   tag 消息逐字相同（文件头部注释就是这个要求）。
3. **只提交本次发布相关的跟踪文件**：未跟踪的计划类笔记（`AI功能计划.md`、
   `Excalidraw预览编辑计划.md`）保持原样，不要用 `git add -A` 扫进来；`目标计划.md`、
   `输入法体验优化计划.md`、`验收指南.md` 属正常跟踪文件，随改动一并更新提交。
4. **annotated tag 并推送**：`git tag -a vYYMMDD.N -m "<摘要>"` → `git push origin main vYYMMDD.N`。
   验证远端 refs：`git ls-remote origin refs/heads/main refs/tags/vYYMMDD.N`（tag 对象与
   `vYYMMDD.N^{}` 指向的提交都应对得上）。
5. **确认流水线**：`cnb build get-build-logs --repo linshi-2026/svedit --sourceRef <tag>` 取 `sn`，
   再用 `cnb build get-build-status --repo linshi-2026/svedit --sn <sn>` 看各 stage；失败时
   `cnb build get-build-stage --repo … --sn … --pipelineId … --stageId stage-N` 直接取该 stage 日志。
6. **以流水线产物为准**：tag 后流水线会生成带正确版本串的两份 tar.gz、DEB 与 SHA-256，并完成
   clean deepin 25 DEB 安装冒烟。若还需要本地 `dist/`，可分别重跑
   `packaging/manylinux2014/build_app.sh`（传 `SVEDIT_VERSION=<tag>`）和
   `packaging/deepin25/build_app.sh`；版本串是 UTF-16，用
   `strings -el dist/<目录>/bin/svedit | grep '^v26'` 核对。
7. **已推送的 tag 不改写**：不 `--force` 更新 tag、不 `git tag -f` 重打。发现问题走新提交 + 新 tag，
   由用户决定是否发。
8. **目标机验收无法被流水线替代**：容器能验符号与依赖闭合、跑 offscreen 测试，但字体渲染、
   输入法隔离（AT-15）与免管理员真机运行（AT-17）仍需在 CentOS 7.9 / Rocky 8.10 桌面按
   `验收指南.md` 取证。

