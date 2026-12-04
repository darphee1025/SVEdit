# Qt5 实窗验证（CentOS 7.9 容器 + `ssh -X`）

容器里的 `ctest` 只能证明符号、依赖闭合与 offscreen 逻辑；**字体渲染、缩放、颜色、键盘路径**
必须看真窗口。本流程用 `packaging/x11fwd/` 的测试台，把 Qt5 产物跑在宿主 X 上（窗口经
`ssh -X` 转发过来），用于本地阶段验证 Qt5 UI；正式交付仍按 `验收指南.md` 在真实目标机取证。

## 能证明 / 不能证明

能证明：X11 转发链路、启动入口的输入法判定、真实字体下的布局、控件与颜色、键盘输入、
窗口交互（编辑/保存/撤销）、截图证据。

不能证明：目标机的标准安装基线与"零补依赖"（容器里的包是我们装的）；真实网络 RTT 下的
输入延迟；Rocky 8.10 真机行为。

## 前置

- 宿主有可用 X（`echo $DISPLAY` 非空）与 docker；
- `xdotool`（交互）与 ImageMagick `import`（截图），颜色断言可用 python3 + Pillow；
- 镜像 `svedit-x11fwd-c7` 由 `run.sh` 自动构建（首次构建要能访问 CentOS vault 镜像）。

## 步骤

### 1. 准备要验证的产物

正式包用 `dist/svedit-centos7`（发版前由 `packaging/manylinux2014/build_app.sh` 刷新）。
开发期验证未发布的改动时，不必重打包：复制 dist 后替换 `bin/svedit` 即可。

```sh
stage=$(mktemp -d)
cp -a dist/svedit-centos7/. "$stage"/
cp -a build-c7/bin/svedit "$stage"/bin/svedit
```

替换二进制要加 `LD_LIBRARY_PATH`，原因见「常见坑」1。

### 2. 起容器并保活

```sh
# BUNDLE 必须是仓库相对路径（run.sh 内部拼 $ROOT/$BUNDLE）
RUN=true BUNDLE=<相对路径，如 build/qv5-bundle> bash packaging/x11fwd/run.sh
```

- `RUN` 非空时脚本退出不删容器，后续手工 ssh 进来；
- 结束务必 `docker rm -f svedit-x11fwd-c7`；
- `BUNDLE` 模式会顺带跑 `check_target_ready.sh`。若换过二进制，它可能因库路径报 Qt 库缺失，
  属预期（见坑 2），不影响后续实窗验证。

### 3. 拷样例、准备独立状态目录

```sh
docker cp examples/F-A_fifo.sv svedit-x11fwd-c7:/tmp/fixture.sv
```

真实 EDA 工程/文件列表是只读测试输入，不要拷进容器修改；用 `examples/` 或 `/tmp` 下的 scratch 文件。

### 4. 启动（必须保持 ssh 存活）

```sh
KEY=build/x11fwd-keys-$(id -u)/id_ed25519
ssh -X -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
    -i "$KEY" -p 2223 tester@localhost \
    'cd ~/pkg && mkdir -p ~/state && LD_LIBRARY_PATH=$HOME/pkg/lib \
     SVEDIT_STATE_DIR=$HOME/state ./svedit /tmp/fixture.sv' &
```

- **不要 detached/nohup**：X11 通道随 ssh 会话建立和销毁，ssh 一结束窗口就消失；
- 每次用新的 `SVEDIT_STATE_DIR`，否则会话恢复上次的标签，干扰窗口识别；
- 转发会话里启动入口会自动设 `QT_IM_MODULE=none`（见 `docs/输入法路由实测.md` 第 7 节），
  键盘直接进编辑器。

### 5. 定位窗口并截图

```sh
xdotool search --onlyvisible --name "SVEdit"
xdotool getwindowname <wid>            # 取标题里带文件名的那个
xdotool getwindowgeometry <wid>
import -window <wid> /tmp/x11fwd-shot.png
```

- 会有 `Qt Selection Owner for svedit` 与 1×1 的 `SVEdit` 辅助窗，**按标题挑带文件名的窗口**；
- 共享桌面环境只截自己的窗口，不要截 root；
- Qt5 通常按 1× 缩放渲染（与宿主 Qt6 的 DPR 不同），坐标一律从本窗口截图重新量。

### 6. 交互

```sh
xdotool windowactivate --sync <wid>
xdotool mousemove --window <wid> 700 300 click 1    # 点进编辑区
xdotool key --clearmodifiers ctrl+Home
xdotool key --clearmodifiers Down Down Down          # 定位到目标行
xdotool key --clearmodifiers End
xdotool key --clearmodifiers x                       # 制造一次修改
xdotool key --clearmodifiers ctrl+s                  # 保存
xdotool key --clearmodifiers ctrl+z                  # 撤销
```

- 每次按键后用 `xdotool getwindowname` 确认标题脏标记（`!`）变化，别"以为点上了"；
- 首次按键偶尔不生效：先点击文本区并回车或敲一个字符，出现 `!` 后再继续；
- 菜单动作（如设置对话框）同样用 `xdotool` 点，但坐标要按当前截图重新推导。

### 7. 断言与取证

- 颜色：用 Pillow 在页边最左列取样，比对精确 `#RRGGBB`（例如改动脉条 3px 宽）；
- 几何：行号、折行列等不应被色块覆盖；
- 记录窗口尺寸与缩放，截图文件名带日期与序号（同名覆盖会被缓存）。

```py
from PIL import Image
im = Image.open('/tmp/x11fwd-shot.png').convert('RGB')
print(im.getpixel((428, 570)))   # 例：脉条位置，按实际截图量
```

### 8. 清理

```sh
kill <sshpid>
docker rm -f svedit-x11fwd-c7
rm -rf "$stage"
```

## 常见坑

1. **替换二进制后启动失败**：`libQt5Widgets.so.5: cannot open shared object file`。
   `build-c7/bin/svedit` 的 RPATH 是 `/opt/qt5/lib`（基线构建目录），要设
   `LD_LIBRARY_PATH=$HOME/pkg/lib`；正式包 RPATH 是 `$ORIGIN/../lib`，不需要该变量。
2. **`check_target_ready.sh` 报 Qt 库缺失**：同上，是没走启动入口/没设库路径导致的解析问题，
   不是产物缺库。
3. **窗口一闪即消失**：ssh 会话结束会销毁远端窗口；保持 ssh 存活或前台运行。
4. **截到旧窗口/辅助窗**：状态目录会恢复标签；用含文件名的标题挑窗口，并每次换新状态目录。
5. **同一操作在 Qt6/Qt5 颜色不同**：Scintilla 的改动脉条可能同时给出 bit21+22
   （已保存段 + 回退段），22 后绘制 → 显示绿色。验证"回退蓝"要用单段修改：
   改一个字符 → 保存 → 撤销。
6. **宿主直接跑容器二进制**：宿主的 Qt5 运行库可能与容器内 5.15.2 的 ABI 不匹配
   （常见 `undefined symbol ... version Qt_5`），一律经 `ssh -X` 进容器或目标机运行。

## 相关

- `packaging/x11fwd/run.sh` 只负责转发链路/就绪/启动入口判定；本文是"真跑产物 + UI 取证"的补充。
- `docs/m1-进度.md` §117（改动脉条）与 `验收指南.md` AT-160 是最近一次使用本流程的实例。
