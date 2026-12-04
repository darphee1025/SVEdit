module auto_child #(
  parameter int WIDTH = 8
) (
  input  logic [WIDTH-1:0] din,
  input  logic             valid,
  output logic [WIDTH-1:0] dout,
  inout  wire              pad
);
endmodule
