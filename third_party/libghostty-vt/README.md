# libghostty-vt（完整终端后端）

[libghostty-vt](https://lib.ghostty.org/) 是 Ghostty 终端抽出的无界面终端内核：VT 解析、
屏幕/光标/样式、resize 重排、scrollback、键鼠编码、选择与搜索状态。它**不负责渲染**，
由宿主自绘（SVEdit 用 Qt 画单元格网格）。MIT 许可，依赖树无 copyleft。

- 版本：**1.0.1**（C ABI 1.0 起稳定）
- 上游源码：`https://release.files.ghostty.org/libghostty-vt/1.0.1/libghostty-vt-1.0.1.tar.gz`
- 上游依赖包：`https://release.files.ghostty.org/libghostty-vt/1.0.1/libghostty-vt-1.0.1-deps.tar.gz`
- 源码 tarball SHA-256：`333dfce97641ef9b536bb9e08907ad86abaaada50e8f7417b70d9284adef37aa`
- 依赖 tarball SHA-256：`91a4e10960a52bf5bf4b15aa2a2cddaff8a89d6cd903d3055bda4fd17de3356d`
- 本目录静态库 SHA-256：`e4bbd03fdaf4760a8e666df951690bdbcebdd403940e1fbd3969772d2aca3752`

## 为什么随仓库带预编译静态库

仓库同一份源码要同时服务 Qt 6（deepin 25）与 Qt 5.15 / glibc 2.17（CentOS 7.9、Rocky 8.10）。
libghostty-vt 用 Zig 0.17.x 构建，开发机与基线容器都没有 Zig；把 Zig 拉进每次构建不划算。
因此这里只提交：

- `include/`：上游安装树里的 C 头文件（未修改）；
- `lib/libghostty-vt.a`：按下面的参数预编译的静态库（已 strip 调试信息）；
- `LICENSE`：上游 MIT 许可原文。

许可证随包清单见 `packaging/bundle/LICENSES-INDEX.md`；静态链接，不引入运行期 .so 依赖。

## 重新生成

要求：**Zig 0.17.x**（0.17.0 与 0.17.1 均可；大版本必须匹配上游 `minimum_zig_version`）。
脚本 `rebuild.sh` 会下载并校验 tarball；Zig 需自行提供（`ZIG=/path/to/zig`）。

```sh
ZIG=/path/to/zig ./rebuild.sh
```

实际使用的构建参数：

```sh
zig build \
  --prefix "$PWD/install" \
  --system "$PWD/libghostty-vt-1.0.1-deps" \
  -Doptimize=ReleaseFast -Dcpu=baseline -Dstrip=true \
  -Dtarget=x86_64-linux-gnu.2.17
```

- `-Dtarget=x86_64-linux-gnu.2.17`：让静态库只引用 glibc 2.17 已有的符号，满足 CentOS 7 基线；
- `-Dcpu=baseline`：不假定新 CPU 指令；SIMD 走库内运行期分派；
- `-Dstrip=true`：去掉调试信息（未 strip 时 .a 约 22 MB）。

## 链接注意

- 静态库需要 `-lm`；glibc < 2.34 上 `shm_open`/`shm_unlink` 在 `librt`，CMake 会探测后链接 `rt`。
- libghostty-vt 自己会做运行期 CPU 分派（Google Highway / simdutf），旧 CPU 不会执行 AVX 路径。
- C ABI 从 1.0 起稳定；升级时替换 `include/` 与 `lib/` 并更新本文件版本/哈希。
## macOS

在本目录运行 `ZIG=/absolute/path/to/zig ./rebuild.sh`。Darwin 使用 native 目标，生成到仓库根目录的 `build-ghostty-macos/`，保留随仓库提供的 Linux 库。需 Zig 0.17.x 和 Xcode Command Line Tools。
