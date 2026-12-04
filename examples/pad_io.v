module pad_io #(
    parameter WIDTH = 8
) (
    input  wire             clk,
    input  wire             drive_en,
    input  wire [WIDTH-1:0] data_i,
    inout  wire [WIDTH-1:0] pad,
    output reg  [WIDTH-1:0] sampled
);
    assign pad = drive_en ? data_i : {WIDTH{1'bz}};
    always @(posedge clk) begin
        sampled <= pad;
    end
endmodule
