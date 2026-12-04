// B 的输入 din 来自 top.c_to_b（A.C 的输出）。
module B (
  input  logic       clk,
  input  logic       rst_n,
  input  logic [7:0] din,
  output logic [7:0] dout
);

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n)
      dout <= '0;
    else
      dout <= din;
  end

endmodule
