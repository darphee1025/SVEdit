# 端口驱动追踪示例

这个示例用于验证跨层次的端口驱动追踪：

```text
top
├── A (u_a)
│   └── C (u_c)
└── B (u_b)
```

`top.c_to_b` 连接 `A.c_out` 和 `B.din`；`A.c_out` 直接连到 `A` 内部 `C.dout`。
因此从 `B.din` 追踪驱动，应该能沿下面的链路进入 `C`：

```text
B.din -> top.c_to_b -> A.c_out -> C.dout -> assign dout = stage -> stage
```

## 打开项目

在 SVEdit 中选择 **项目 → 打开项目…**，打开本目录的
`port_driver.svedit-project`，或：

```sh
svedit --project examples/port_driver/port_driver.svedit-project
```

打开后左侧项目层次应显示：

- `top [顶层]`
  - `u_a : A`
    - `u_c : C`
  - `u_b : B`

## 测试步骤

1. 打开 `rtl/top.sv`，把光标放在 `u_b` 实例的端口名 `din`（`.din(c_to_b)` 的 `din`）上。
2. 执行“追踪信号驱动”：
   - 弹窗模式：单击工具栏“驱动”，应列出可进入父层实际信号/子模块的下一跳；
   - 窗口模式：`Ctrl+Shift+D` 打开底部追踪面板。
3. 沿链路继续：
   - `B.din`（形式输入端口）→ 父层 `c_to_b`；
   - `c_to_b` → 实例 `u_a` 的输出 `A.c_out`；
   - 在 `A` 中 `c_out` → 实例 `u_c` 的输出 `C.dout`；
   - 在 `C` 中应看到 `assign dout = stage`，并可继续追踪 `stage` 的过程赋值。
   - 弹窗模式下，菜单的普通项仍跳到连接行；新增的
     “继续追踪 → A.c_out”“继续追踪 → C.dout”子菜单用于逐级进入下一层，
     选择子项后跳到对应行并选中信号。
4. 也可以直接在 `top` 中选中 `u_a` 的端口名 `c_out` 追踪驱动，确认先进入 `A`，
   再进入 `C`，而不是停在实例化行。
5. 反向验证负载：从 `C.dout` 或 `A.c_out` 追踪负载，应能看到它经 `c_to_b` 到 `B.din`。
6. 右键 `.c_out(c_to_b)` 的端口名 `c_out` 选择“跳转到定义”（或按 F3），
   应打开 `rtl/a.sv` 并定位/选中 `output logic [7:0] c_out` 行；`.din`、`.dout`
   等形式端口同理。`top` 自身也有同名 `rst_n`：点 `.rst_n` 应进入 `A`，点括号内的
   `rst_n` 才回到 `top`。
7. 负载验证：打开 `rtl/c.sv`，把光标放在 `assign dout = stage;` 的 `stage` 上，单击
   “负载”。菜单应列出“连续赋值目标”指向 `dout`，选择后跳到 `dout` 并选中；
   展开“继续追踪 → C.dout”可继续看到 `A.c_out → c_to_b → B.din` 的负载链。

本示例是词法级静态层次，不展开宏、generate 或参数化；`A.c_out` 与 `C.dout`
直接相连是为了让端口驱动链清晰可见。需要修改时请复制一份到临时目录，
不要在测试过程中覆盖这个对照示例。
