module fifo #(
    parameter int WIDTH = 8,
    parameter int DEPTH = 16
) (
    input  logic             clk,
    input  logic             rst_n,
    input  logic [WIDTH-1:0] din,
    input  logic             wr_en,
    output logic [WIDTH-1:0] dout
);
    localparam int PTR_W = $clog2(DEPTH);
    logic [PTR_W-1:0] ptr;
    // 中文注释：复位后清零，端口和参数不应遗漏。
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            ptr  <= '0;
            dout <= '0;
        end else if (wr_en) begin
            ptr  <= ptr + 1'b1;
            dout <= din;
        end
    end
endmodule
