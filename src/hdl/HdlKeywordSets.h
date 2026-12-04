// HDL 关键字表：通过 SCI_SETKEYWORDS 注入 Lexilla 的 Verilog 词法器，不改词法器源码。
//
// 实测前提（third_party/lexilla/lexers/LexVerilog.cxx）：词法器不自带默认关键字表，
// 五张表初始为空，必须由应用侧提供，否则没有任何关键字着色。表索引与样式映射：
//   0 -> SCE_V_WORD(5)          1 -> SCE_V_WORD2(7)
//   2 -> SCE_V_WORD3(8)         3 -> SCE_V_USER(19)
//   4 -> SCE_V_COMMENT_WORD(20)（注释内文档关键字）
// UVM 宏以反引号开头，词法器按 SCE_V_PREPROCESSOR(9) 着色；表 3 只用于宏名的补充标识符着色。
//
// 覆盖范围：Verilog 表按 IEEE 1364-2001、SV 表按 IEEE 1800-2017 保留字整理。
// 2026-11-09 对照标准逐项核对，补齐 randcase/randsequence/rand/randc/fork/priority/
// inside/wildcard/soft 等 SV 词与 automatic/iff/uwire/supply0 等 Verilog 词；
// 增删词时同步 tests/tst_editor_view.cpp 的 keywordTablesCoverStandardReservedWords。
#pragma once

namespace svedit::hdl {

/// 表 0：Verilog-2001 关键字。
inline constexpr char kVerilogKeywords[] =
	"always and assign attribute automatic begin buf bufif0 bufif1 case casex "
	"casez cell cmos config deassign default defparam design disable edge else "
	"end endcase endconfig endfunction endmodule endprimitive endspecify "
	"endtable endtask event for force forever function generate genvar highz0 "
	"highz1 if iff ifnone incrange initial inout input instance integer join "
	"large liblist library localparam macromodule medium module nand negedge "
	"nmos nor noshowcancelled not notif0 notif1 or output parameter pmos "
	"posedge primitive pull0 pull1 pulldown pullup pulsestyle_onevent "
	"pulsestyle_ondetect rcmos real realtime reg release repeat rnmos rpmos "
	"rtran rtranif0 rtranif1 showcancelled signed small specify specparam "
	"strong0 strong1 supply0 supply1 table task timescale tran tranif0 tranif1 "
	"tri tri0 tri1 triand trior trireg unsigned use uwire wait wand weak0 weak1 "
	"while wire wor xnor xor";

/// 表 1：SystemVerilog 关键字（含 always_ff / always_comb / logic / class 等）。
inline constexpr char kSystemVerilogKeywords[] =
	"accept_on alias always_comb always_ff always_latch assert assume before "
	"bind bins binsof bit break byte chandle class clocking const constraint "
	"context continue cover covergroup coverpoint cross dist do else enum event "
	"eventually expect export extends extern final first_match foreach fork "
	"forkjoin endchecker endclass endclocking endgroup endinterface endpackage "
	"endprogram endproperty endsequence endgenerate "
	"checker program "
	"global ignore_bins illegal_bins implements implies import include inside "
	"int interconnect interface intersect "
	"join_any join_none let local logic longint matches modport nettype new "
	"nexttime null package packed priority property protected pure rand randc "
	"randcase randsequence ref reject_on restrict return "
	"s_always s_eventually s_nexttime s_until s_until_with scalared sequence "
	"shortint shortreal soft solve static string strong struct super "
	"sync_accept_on sync_reject_on tagged this through throughout time "
	"timeprecision timeunit typedef type union unique unique0 until until_with "
	"var vectored virtual void wait wait_order weak wildcard with within";

/// 表 2：系统任务与函数（不含反引号）。
inline constexpr char kSystemTasks[] =
	"$bitstoreal $countones $display $displayb $displayh $displayo $dumpall "
	"$dumpfile $dumpoff $dumpvars $error $exit $fclose $fdisplay "
	"$fdisplayb $fdisplayh $fdisplayo $fatal $fflush $finish $fmonitor "
	"$fopen $fread $fscanf $fseek $fstrobe $fwrite $fwriteb $fwriteh $fwriteo "
	"$info $itor $monitor $monitorb $monitorh $monitoro $monitoroff "
	"$monitoron $onehot $onehot0 $printtimescale $readmemb $readmemh "
	"$realtime $realtobits $recovery $random $record $replay $rewind $root "
	"$rtoi $setup $sformatf $size $sscanf $stop $strobe $stime $swrite "
	"$swriteb $swriteh $swriteo $system $time $timeformat $typename "
	"$test$plusargs $unsigned $urandom $urandom_range $value$plusargs "
	"$warning $width $writememb $writememh";

/// 表 3：常见 UVM 宏名（宏本身由词法器按预处理样式着色）。
inline constexpr char kUvmMacros[] =
	"uvm_component_utils uvm_component_utils_begin uvm_component_utils_end "
	"uvm_object_utils uvm_object_utils_begin uvm_object_utils_end "
	"uvm_field_int uvm_field_object uvm_field_enum uvm_field_string "
	"uvm_field_array_int uvm_field_queue_int uvm_info uvm_warning uvm_error "
	"uvm_fatal uvm_config_db uvm_declare_p_sequencer uvm_do uvm_do_with "
	"uvm_create_on uvm_send uvm_top uvm_report_server uvm_test_top "
	"uvm_objection uvm_event uvm_analysis_port uvm_seq_item_pull_port";

/// 表 3 补充：UVM 常用全局任务/函数与 phase 回调。
/// 这些名字不是 SystemVerilog 保留字，但仍按 UVM 用户样式（SCE_V_USER）着色，
/// 便于在 `uvm_hdl_read(...)`、`uvm_report_info(...)` 或 phase 方法体中快速辨认。
inline constexpr char kUvmFunctions[] =
	"uvm_hdl_read uvm_hdl_deposit uvm_hdl_force uvm_hdl_release "
	"uvm_hdl_release_and_read uvm_hdl_check_path "
	"uvm_report_info uvm_report_warning uvm_report_error uvm_report_fatal "
	"uvm_report_enabled "
	"uvm_re_match uvm_is_match uvm_glob_to_re "
	"uvm_string_to_bits uvm_bits_to_string "
	"build_phase connect_phase end_of_elaboration_phase start_of_simulation_phase "
	"run_phase extract_phase check_phase report_phase final_phase "
	"configure_phase pre_reset_phase reset_phase post_reset_phase "
	"pre_configure_phase post_configure_phase pre_main_phase post_main_phase "
	"pre_shutdown_phase shutdown_phase post_shutdown_phase";

/// UVM 基类名：用于编辑器里给 UVM 类型名单独一条颜色，与用户类名区分。
inline constexpr char kUvmBaseClasses[] =
	"uvm_component uvm_env uvm_phase uvm_object uvm_test uvm_sequence "
	"uvm_sequence_item uvm_driver uvm_monitor uvm_agent uvm_scoreboard "
	"uvm_subscriber uvm_reg uvm_mem uvm_config_db uvm_factory uvm_root "
	"uvm_report_server uvm_objection uvm_event uvm_analysis_port "
	"uvm_seq_item_pull_port uvm_sequencer uvm_sequence_base uvm_reg_block";

/// 表 4：注释文档关键字。
inline constexpr char kDocKeywords[] =
	"brief param params return returns throws deprecated note warning todo "
	"author date version see example details";

} // namespace svedit::hdl
