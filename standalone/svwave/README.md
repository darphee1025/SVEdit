# SVWave

独立程序和 SVEdit 的仿真波形标签共用 WaveView。Qt 负责界面，配套进程 svwave-reader 使用 Wellen 解析 VCD/FST。双方经标准输入输出交换逐行 JSON，时间戳使用十进制字符串。解析器持有索引和当前选择的信号，按显示时间范围返回画图所需的跳变和 A 点数值。大文件仍需预留解析内存。

## 独立构建

需要 CMake、Qt 6 或 Qt 5.15、支持 2024 edition 的 Rust 工具链。首次 Cargo 构建需要下载 Cargo.lock 中的依赖。使用 Rust 1.92 验证。

```sh
cmake -S standalone/svwave -B build-wave -DCMAKE_BUILD_TYPE=Release
cmake --build build-wave -j4
QT_QPA_PLATFORM=offscreen ctest --test-dir build-wave --output-on-failure
```

Qt 5 加上 `-DSVEDIT_QT_MAJOR=5`。可在启动参数中传入文件路径和若干信号全名，例如 `SVWave test.fst tb.clk 'tb.q[7:0]'`。测试样例由 tb.sv 经 Icarus Verilog 仿真后用 vcd2fst 转换。指定环境变量 SVWAVE_STRESS 可另测包含 stress.data[1023:0] 且初值低 32 位为 CAFEBABE 的压力波形。

## 集成构建

在仓库根目录构建时，检测到 Cargo 会自动构建解析器。离线构建或交叉编译可传入 `-DSVWAVE_READER=/absolute/path/to/svwave-reader` 指定目标平台的预编译文件。构建后确认解析器位于主程序旁，macOS 在应用内 Contents/MacOS。缺少解析器时可用外部 Surfer 或 GTKWave。

CentOS 7 x86_64 的解析器可使用已安装 x86_64-unknown-linux-musl 目标的 Rust 工具链生成，Qt 5 界面仍需在基线容器构建。

```sh
cd standalone/svwave
CARGO_TARGET_X86_64_UNKNOWN_LINUX_MUSL_LINKER=rust-lld cargo build --locked --release --target x86_64-unknown-linux-musl
```

依赖版本见 Cargo.lock，许可文本见 ../../resources/licenses/SVWave-reader.txt。更换依赖时同步更新清单。
