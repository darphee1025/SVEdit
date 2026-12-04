// 边界样例 2：未完成代码。缺少 end / endmodule，编辑器不得卡死或伪造层次。
module unfinished (
    input logic clk,
    output logic valid
);
    always_ff @(posedge clk) begin
        valid <= ~valid;
    // 故意缺少 end 与 endmodule
