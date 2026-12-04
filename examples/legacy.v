module legacy(clk, rst_n, a, y);
    parameter WIDTH = 8;
    input clk, rst_n;
    input [WIDTH-1:0] a;
    output [WIDTH-1:0] y;
    assign y = a;
endmodule
