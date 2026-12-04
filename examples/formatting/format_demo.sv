// format_demo.sv — 代码元素较多、缩进故意混乱，用于验证格式化。
`ifdef USE_ASSERTIONS
`define CHECK(cond) assert property (cond)
`endif

module format_child #(
  parameter int WIDTH = 8,
  parameter int DEPTH = 4
) (
  input  logic clk,
  input  logic rst_n,
  input  logic [WIDTH-1:0] din,
  output logic [WIDTH-1:0] dout
);
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      dout <= '0;
    end else begin
      dout <= din;
    end
  end
endmodule

module format_demo #(
      parameter int WIDTH = 8,
      parameter int DEPTH = 4,
      parameter int COUNT = 2
   ) (
   input logic clk,
     input logic rst_n,
  input logic [WIDTH-1:0] din,
   output logic [WIDTH-1:0] dout,
       output logic done
  );

typedef enum logic [1:0] {
      IDLE,
   RUN,
        DONE
    } state_t;

   localparam int HALF = WIDTH / 2;
  state_t state_q, state_d;
  logic [WIDTH-1:0] pipe_q [COUNT];
  logic [WIDTH-1:0] sum_q;
  logic [COUNT-1:0] valid_q;

  // child instances
  format_child #(
    .WIDTH(WIDTH)
  ) u_child (
      .clk(clk),
   .rst_n(rst_n),
        .din(din),
    .dout(dout)
  );

  always_comb begin
    state_d = state_q;
      case (state_q)
      IDLE: begin
        state_d = RUN;
      end
        RUN: begin
          if (valid_q[0]) begin
            state_d = DONE;
          end
        end
      default: state_d = IDLE;
    endcase
  end

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      state_q <= IDLE;
        sum_q <= '0;
      for (int i = 0; i < COUNT; i++) begin
        pipe_q[i] <= '0;
      end
    end else begin
      state_q <= state_d;
        for (int i = 0; i < COUNT; i++) begin
        if (i == 0) begin
          pipe_q[i] <= din;
        end else begin
          pipe_q[i] <= pipe_q[i-1];
        end
      end
      sum_q <= pipe_q[0] + pipe_q[COUNT-1];
    end
  end

  generate
    for (genvar g = 0; g < COUNT; g++) begin : gen_valid
      always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
          valid_q[g] <= 1'b0;
        end else begin
          valid_q[g] <= (pipe_q[g] != '0);
        end
      end
    end
  endgenerate

`ifdef USE_ASSERTIONS
  `CHECK(@(posedge clk) disable iff (!rst_n) (dout == pipe_q[0]));
`endif

  function automatic logic [WIDTH-1:0] add_half(input logic [WIDTH-1:0] value);
    return value + HALF[WIDTH-1:0];
  endfunction

  task automatic report(input string name, input int value);
    $display("%s=%0d", name, value);
  endtask

  assign done = (state_q == DONE);
endmodule
