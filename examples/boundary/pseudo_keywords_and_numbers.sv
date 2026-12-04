// 边界样例 1：注释与字符串中含伪关键字，词法层不应把它们当结构。
module real_one (
    input logic clk
);
    // module fake (input logic notaport);   <-- 注释里的假模块
    // endclass endmodule begin
    string note = "module fake; endclass logic not_keyword";

    always_comb begin
        // 字符串里的 begin/end 不影响折叠
    end
endmodule

module real_two (
    output logic [7:0] q
);
    assign q = 8'hA5;   // 单引号属于数字，不是字符串起始
    assign q[1] = '1;
    assign q[0] = '0;
    assign q = int'(q); // 类型转换的括号不应触发引号成对插入
endmodule
