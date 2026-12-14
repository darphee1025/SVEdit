# WaveEditor 与 DrawioViewer

[SVEdit](https://cnb.cool/linshi-2026/svedit) 由 linshi 发起。[WaveDrom GUI](https://cnb.cool/linshi-2026/wavedrom-gui) 由 linshi 提供。这里的离线组件使用 Qt 独立实现，主程序与独立工具共用同一个库。

WaveEditor 打开 WaveJSON，也可导入带有 WaveJSON 的 PNG 或 SVG，保存为 .wavejson 后可继续编辑。DrawioViewer 只读打开 .drawio 和 Draw.io XML。使用“文件 → 打开”选择文件。独立查看器没有 SVEdit 工程索引，右键定位时只显示图元文字。

## 构建和测试

需要 C++17、CMake 3.22 或以上、Qt Widgets、Xml、Test 和 zlib。从仓库根目录运行以下命令。Qt5 使用 CentOS 7 基线容器，并将参数改为 -DSVEDIT_QT_MAJOR=5。

```sh
cmake -S standalone/diagrams -B build-diagrams -DCMAKE_BUILD_TYPE=Release -DSVEDIT_QT_MAJOR=6
cmake --build build-diagrams -j8
QT_QPA_PLATFORM=offscreen ctest --test-dir build-diagrams --output-on-failure
```

## 命令行示例

在 Linux 解压目录中运行以下命令。macOS 使用对应 .app/Contents/MacOS/ 下的同名程序。命令行导出会覆盖指定目标，请使用新的文件名。

```sh
./WaveEditor --demo --export example.wavejson
./WaveEditor example.wavejson --export example.drawio
./DrawioViewer example.drawio --export example.png
```

支持常见数字时序和基本 Draw.io 图形。复杂布局和特殊图形请在原工具核对。详见 SVEdit 的 F1 使用指南。
