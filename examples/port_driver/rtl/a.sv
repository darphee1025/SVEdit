// A 内部只例化 C；C 的 dout 直接接到 A 的输出端口 c_out。
// 用于测试从 A.c_out 继续追踪到 C.dout，再进入 C 的驱动。
module A (
  input  logic       clk,
  input  logic       rst_n,
  input  logic [7:0] din,
  output logic [7:0] c_out
);

  C u_c (
    .clk  (clk),
    .rst_n(rst_n),
    .din  (din),
    .dout (c_out)
  );

endmodule
