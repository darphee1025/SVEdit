module auto_top (/*AUTOARG*/);
  parameter int WIDTH = 8;

  output done;

  /*AUTOINPUT*/
  /*AUTOOUTPUT*/
  /*AUTOWIRE*/
  /*AUTOREG*/

  always @* done = (dout != '0);

  // AUTO_TEMPLATE 示例：valid 在父模块里改名为 valid_in；[] 对标量会自动去掉
  /* auto_child AUTO_TEMPLATE (
       .valid (valid_in[]),
       );
  */
  // 子模块只在 rtl/lib 下，靠文件末尾的 Local Variables 解析
  auto_child #(/*AUTOINSTPARAM*/) u_child (/*AUTOINST*/);
endmodule

// Local Variables:
// verilog-library-directories:("." "lib")
// verilog-library-files:()
// verilog-library-extensions:(".v" ".sv")
// End:
