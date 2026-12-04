// C 的 dout 由内部 stage 驱动；用于观察跨 A -> C 的端口驱动链。
module C (
  input  logic       clk,
  input  logic       rst_n,
  input  logic [7:0] din,
  output logic [7:0] dout
);

  logic [7:0] stage;

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n)
      stage <= '0;
    else
      stage <= din + 8'd1;
  end

  assign dout = stage;

endmodule
