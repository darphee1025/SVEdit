// 端口驱动追踪示例。
// c_to_b 连接 A 的输出 c_out（来自 A 内部 C.dout）和 B 的输入 din。
module top (
  input  logic       clk,
  input  logic       rst_n,
  input  logic [7:0] din,
  output logic [7:0] dout
);

  logic [7:0] c_to_b;

  A u_a (
    .clk  (clk),
    .rst_n(rst_n),
    .din  (din),
    .c_out(c_to_b)   // A.C 的输出
  );

  B u_b (
    .clk  (clk),
    .rst_n(rst_n),
    .din  (c_to_b),  // 与 A.C 相连
    .dout (dout)
  );

endmodule
