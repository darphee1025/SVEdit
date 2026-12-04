// 边界样例 3：超出 R10 第一版支持子集的接口形式。
// 期望行为：例化生成明确拒绝或标记“不完整”，不得提示成功却漏端口。
`define PORT_LIST #(parameter W = 8) \
    input  logic [W-1:0] din, \
    output logic [W-1:0] dout

`ifdef USE_ALT_PORT
module macro_ports (
    `PORT_LIST
);
`else
module macro_ports (
    input logic clk,
    output logic out
);
`endif
endmodule

interface bus_itf (input logic clk);
    logic [7:0] data;
    logic valid;
    modport master (output data, output valid);
    modport slave  (input  data, input  valid);
endinterface

typedef struct packed {
    logic [7:0] addr;
    logic [7:0] wdata;
} req_t;

module uses_typedef (
    input  logic clk,
    input  req_t  req,
    output logic [7:0] rdata
);
    assign rdata = req.addr;
endmodule
