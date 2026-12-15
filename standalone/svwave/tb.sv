module dut(input clk,input valid,input [7:0] data,output reg [7:0] q);
always @(posedge clk) if (valid) q<=data;
endmodule
`timescale 1ns/1ps
module tb;
reg clk=0,valid=0; reg [7:0] data;wire [7:0] q;
dut u0(.*);
always #5 clk=~clk;
initial begin
 $dumpfile("test.vcd"); $dumpvars(0,tb);
 #12 valid=1; data=8'h55; #10 data=8'haa; #10 data=8'hzz; #20 valid=0; #48 $finish;
end
endmodule
