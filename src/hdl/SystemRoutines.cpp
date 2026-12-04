#include "hdl/SystemRoutines.h"

namespace svedit::hdl {
namespace {

QVector<SystemRoutine> buildTable() {
	QVector<SystemRoutine> table;
	table.reserve(128);
	auto add = [&table](const char *name, const char *kind, const char *signature,
		const char *returnType, const char *summary, const char *returnNote = "") {
		table.append({QString::fromUtf8(name), QString::fromUtf8(kind),
			QString::fromUtf8(signature), QString::fromUtf8(returnType),
			QString::fromUtf8(summary), QString::fromUtf8(returnNote)});
	};

	// 打印：$display / $write / $strobe / $monitor 及进制后缀。
	add("$display", "task", "$display(input string format, input ... args)", "",
		"按格式输出到标准输出，行尾自动换行。");
	add("$displayb", "task", "$displayb(input string format, input ... args)", "",
		"同 $display，整数默认按二进制打印。");
	add("$displayh", "task", "$displayh(input string format, input ... args)", "",
		"同 $display，整数默认按十六进制打印。");
	add("$displayo", "task", "$displayo(input string format, input ... args)", "",
		"同 $display，整数默认按八进制打印。");
	add("$write", "task", "$write(input string format, input ... args)", "",
		"按格式输出，不自动换行。");
	add("$writeb", "task", "$writeb(input string format, input ... args)", "",
		"同 $write，整数默认按二进制打印。");
	add("$writeh", "task", "$writeh(input string format, input ... args)", "",
		"同 $write，整数默认按十六进制打印。");
	add("$writeo", "task", "$writeo(input string format, input ... args)", "",
		"同 $write，整数默认按八进制打印。");
	add("$strobe", "task", "$strobe(input string format, input ... args)", "",
		"在当前时间步结束时输出一次，适合看稳定后的值。");
	add("$strobeb", "task", "$strobeb(input string format, input ... args)", "",
		"同 $strobe，整数默认按二进制打印。");
	add("$strobeh", "task", "$strobeh(input string format, input ... args)", "",
		"同 $strobe，整数默认按十六进制打印。");
	add("$strobeo", "task", "$strobeo(input string format, input ... args)", "",
		"同 $strobe，整数默认按八进制打印。");
	add("$monitor", "task", "$monitor(input string format, input ... args)", "",
		"信号变化时自动打印；同一时刻只保留一个 $monitor。");
	add("$monitorb", "task", "$monitorb(input string format, input ... args)", "",
		"同 $monitor，整数默认按二进制打印。");
	add("$monitorh", "task", "$monitorh(input string format, input ... args)", "",
		"同 $monitor，整数默认按十六进制打印。");
	add("$monitoro", "task", "$monitoro(input string format, input ... args)", "",
		"同 $monitor，整数默认按八进制打印。");
	add("$monitoron", "task", "$monitoron", "",
		"恢复 $monitor 的自动打印。");
	add("$monitoroff", "task", "$monitoroff", "",
		"暂停 $monitor 的自动打印。");

	// 文件 I/O。
	add("$fopen", "function", "$fopen(input string filename, input string mode = \"w\")", "int",
		"打开文件，返回文件描述符。",
		"0 = 打开失败；非 0 = 多通道描述符（bit 0 置位表示该通道有效）。");
	add("$fclose", "task", "$fclose(input int fd)", "",
		"关闭 $fopen 打开的文件描述符。");
	add("$fflush", "task", "$fflush(input int fd = 0)", "",
		"把缓冲区写入文件；fd 为 0 时刷新全部输出。");
	add("$fdisplay", "task", "$fdisplay(input int fd, input string format, input ... args)", "",
		"按格式写入文件并换行。");
	add("$fdisplayb", "task", "$fdisplayb(input int fd, input string format, input ... args)", "",
		"同 $fdisplay，整数默认按二进制写入。");
	add("$fdisplayh", "task", "$fdisplayh(input int fd, input string format, input ... args)", "",
		"同 $fdisplay，整数默认按十六进制写入。");
	add("$fdisplayo", "task", "$fdisplayo(input int fd, input string format, input ... args)", "",
		"同 $fdisplay，整数默认按八进制写入。");
	add("$fwrite", "task", "$fwrite(input int fd, input string format, input ... args)", "",
		"按格式写入文件，不自动换行。");
	add("$fwriteb", "task", "$fwriteb(input int fd, input string format, input ... args)", "",
		"同 $fwrite，整数默认按二进制写入。");
	add("$fwriteh", "task", "$fwriteh(input int fd, input string format, input ... args)", "",
		"同 $fwrite，整数默认按十六进制写入。");
	add("$fwriteo", "task", "$fwriteo(input int fd, input string format, input ... args)", "",
		"同 $fwrite，整数默认按八进制写入。");
	add("$fstrobe", "task", "$fstrobe(input int fd, input string format, input ... args)", "",
		"在当前时间步结束时写入文件一次。");
	add("$fstrobeb", "task", "$fstrobeb(input int fd, input string format, input ... args)", "",
		"同 $fstrobe，整数默认按二进制写入。");
	add("$fstrobeh", "task", "$fstrobeh(input int fd, input string format, input ... args)", "",
		"同 $fstrobe，整数默认按十六进制写入。");
	add("$fstrobeo", "task", "$fstrobeo(input int fd, input string format, input ... args)", "",
		"同 $fstrobe，整数默认按八进制写入。");
	add("$fmonitor", "task", "$fmonitor(input int fd, input string format, input ... args)", "",
		"信号变化时自动写入文件。");
	add("$fmonitorb", "task", "$fmonitorb(input int fd, input string format, input ... args)", "",
		"同 $fmonitor，整数默认按二进制写入。");
	add("$fmonitorh", "task", "$fmonitorh(input int fd, input string format, input ... args)", "",
		"同 $fmonitor，整数默认按十六进制写入。");
	add("$fmonitoro", "task", "$fmonitoro(input int fd, input string format, input ... args)", "",
		"同 $fmonitor，整数默认按八进制写入。");
	add("$fgetc", "function", "$fgetc(input int fd)", "int",
		"从文件读取一个字符。",
		"返回读到的字符；EOF（-1）= 已到文件末尾或读取失败。");
	add("$ungetc", "function", "$ungetc(input int c, input int fd)", "int",
		"把字符退回文件流。",
		"0 = 退回成功；EOF（-1）= 失败。");
	add("$fgets", "function", "$fgets(output string str, input int fd)", "int",
		"从文件读取一行到 str。",
		"返回实际读到的字符数；0 = 未读到（已到末尾）。");
	add("$feof", "function", "$feof(input int fd)", "int",
		"判断文件是否已到末尾。",
		"非 0 = 已到末尾；0 = 未到末尾。");
	add("$ferror", "function", "$ferror(input int fd, output string str)", "int",
		"把上一次文件错误写入 str。",
		"0 = 无错误；非 0 = 错误码（同时把说明写入 str）。");
	add("$fscanf", "function", "$fscanf(input int fd, input string format, output ... args)", "int",
		"按格式从文件读取并赋值给参数。",
		"返回成功匹配并赋值的参数个数；0 = 无匹配；EOF（-1）= 读取前已到文件末尾。");
	add("$sscanf", "function", "$sscanf(input string str, input string format, output ... args)", "int",
		"按格式从字符串读取并赋值给参数。",
		"返回成功匹配并赋值的参数个数；0 = 无匹配；EOF（-1）= 读取前已到字符串末尾。");
	add("$fread", "function",
		"$fread(output integral data, input int fd, input int start = 0, input int count = -1)",
		"int", "从文件读取二进制数据到变量/存储器。",
		"返回实际读到的字节数；0 = 未读到。");
	add("$fseek", "function", "$fseek(input int fd, input int offset, input int whence)", "int",
		"定位文件读写位置；whence 为 0/1/2（起始/当前/末尾）。",
		"0 = 成功；非 0 = 失败。");
	add("$ftell", "function", "$ftell(input int fd)", "int", "返回当前文件读写位置。",
		"返回相对文件开头的字节偏移；-1 = 出错。");
	add("$rewind", "task", "$rewind(input int fd)", "", "把文件读写位置移到开头。");
	add("$sformat", "task", "$sformat(output string str, input string format, input ... args)", "",
		"按格式生成字符串写入 str。");
	add("$sformatf", "function", "$sformatf(input string format, input ... args)", "string",
		"按格式生成并返回字符串。");
	add("$swrite", "task", "$swrite(output string str, input ... args)", "",
		"把参数按默认格式写入字符串 str。");
	add("$swriteb", "task", "$swriteb(output string str, input ... args)", "",
		"同 $swrite，整数默认按二进制写入。");
	add("$swriteh", "task", "$swriteh(output string str, input ... args)", "",
		"同 $swrite，整数默认按十六进制写入。");
	add("$swriteo", "task", "$swriteo(output string str, input ... args)", "",
		"同 $swrite，整数默认按八进制写入。");

	// 结束、报告与外部命令。
	add("$finish", "task", "$finish(input int finish_number = 0)", "",
		"结束仿真；0 不打印统计，1/2 打印不同详细程度的统计。");
	add("$stop", "task", "$stop(input int finish_number = 0)", "",
		"暂停仿真并进入交互调试。");
	add("$exit", "task", "$exit", "", "退出当前进程（仿真器相关）。");
	add("$fatal", "task", "$fatal(input int finish_number = 1, input string format, input ... args)",
		"", "报致命错误并结束仿真。");
	add("$error", "task", "$error(input string format, input ... args)", "",
		"报错误信息，不结束仿真。");
	add("$warning", "task", "$warning(input string format, input ... args)", "",
		"报警告信息。");
	add("$info", "task", "$info(input string format, input ... args)", "",
		"输出提示信息。");
	add("$system", "function", "$system(input string command)", "int",
		"调用外部 shell 命令。",
		"返回与 C system() 相同的状态值，不是命令自身的退出码；-1 = 无法启动 shell。");

	// 时间与时间格式。
	add("$time", "function", "$time", "time", "返回当前仿真时间（64 位整数）。");
	add("$stime", "function", "$stime", "time", "返回当前仿真时间（32 位整数）。");
	add("$realtime", "function", "$realtime", "realtime", "返回当前仿真时间（实数）。");
	add("$timeformat", "task",
		"$timeformat(input int unit_number, input int precision, input string suffix, "
		"input int min_width)", "", "设置 %t 的时间单位、精度、后缀与最小宽度。");
	add("$printtimescale", "task", "$printtimescale(input string hierarchical_name = $root)", "",
		"打印指定层次模块的时间单位与精度。");

	// 随机数与分布。
	add("$random", "function", "$random(inout int seed)", "int",
		"返回 32 位有符号随机数，seed 会被更新。");
	add("$urandom", "function", "$urandom(inout int seed)", "int",
		"返回 32 位无符号随机数。");
	add("$urandom_range", "function", "$urandom_range(input int max, input int min = 0)", "int",
		"返回 [min, max] 范围内的无符号随机数。");
	add("$dist_uniform", "function", "$dist_uniform(inout int seed, input int start, input int end)",
		"int", "均匀分布随机数。");
	add("$dist_normal", "function", "$dist_normal(inout int seed, input int mean, input int std_dev)",
		"int", "正态分布随机数。");
	add("$dist_exponential", "function", "$dist_exponential(inout int seed, input int mean)", "int",
		"指数分布随机数。");
	add("$dist_poisson", "function", "$dist_poisson(inout int seed, input int mean)", "int",
		"泊松分布随机数。");
	add("$dist_chi_square", "function",
		"$dist_chi_square(inout int seed, input int degree_of_freedom)", "int", "卡方分布随机数。");
	add("$dist_t", "function", "$dist_t(inout int seed, input int degree_of_freedom)", "int",
		"t 分布随机数。");
	add("$dist_erlang", "function",
		"$dist_erlang(inout int seed, input int k_stage, input int mean)", "int",
		"爱尔朗分布随机数。");

	// 类型转换。
	add("$bitstoreal", "function", "$bitstoreal(input bit [63:0] bits)", "real",
		"把 64 位位模式解释成实数。");
	add("$realtobits", "function", "$realtobits(input real value)", "bit [63:0]",
		"把实数转成 64 位位模式。");
	add("$shortrealtobits", "function", "$shortrealtobits(input shortreal value)", "bit [31:0]",
		"把 shortreal 转成 32 位位模式。");
	add("$bitstoshortreal", "function", "$bitstoshortreal(input bit [31:0] bits)", "shortreal",
		"把 32 位位模式解释成 shortreal。");
	add("$itor", "function", "$itor(input int value)", "real", "整数转实数。");
	add("$rtoi", "function", "$rtoi(input real value)", "int", "实数截断转整数。");
	add("$signed", "function", "$signed(input expression)", "同参数类型", "按有符号数解释参数。");
	add("$unsigned", "function", "$unsigned(input expression)", "同参数类型", "按无符号数解释参数。");
	add("$cast", "function", "$cast(output type dest, input type src)", "int",
		"类型转换/向下转型。",
		"1 = 转换成功；0 = 失败（源对象与目标类型不兼容）。");

	// 位宽与数组查询。
	add("$bits", "function", "$bits(expression)", "int", "返回表达式或类型的总位数。");
	add("$clog2", "function", "$clog2(expression)", "int", "返回以 2 为底的上取整对数。",
		"0 返回 0；其余返回不小于 log2(值) 的最小整数。");
	add("$countones", "function", "$countones(expression)", "int", "统计 1 的个数。");
	add("$onehot", "function", "$onehot(expression)", "bit", "判断是否恰好一位为 1。",
		"1 = 恰好一位为 1；0 = 其它情况。");
	add("$onehot0", "function", "$onehot0(expression)", "bit", "判断是否至多一位为 1。",
		"1 = 没有或只有一位为 1；0 = 多于一位为 1。");
	add("$countbits", "function", "$countbits(expression, input bit [3:0] control)", "int",
		"按 control 选择统计 0/1/x/z 的个数。");
	add("$isunknown", "function", "$isunknown(expression)", "bit", "判断表达式是否含未知值。",
		"1 = 含 x 或 z；0 = 不含。");
	add("$isunbounded", "function", "$isunbounded(expression)", "bit", "判断参数是否为无界队列/数组。",
		"1 = 无界；0 = 有界或定长。");
	add("$typename", "function", "$typename(expression)", "string", "返回表达式的类型名。");
	add("$size", "function", "$size(array, input int dimension = 1)", "int",
		"返回指定维度的元素个数。");
	add("$dimensions", "function", "$dimensions(array)", "int", "返回数组的总维数。");
	add("$unpacked_dimensions", "function", "$unpacked_dimensions(array)", "int",
		"返回数组的非打包维数。");
	add("$left", "function", "$left(array, input int dimension = 1)", "int", "返回维度左边界。");
	add("$right", "function", "$right(array, input int dimension = 1)", "int", "返回维度右边界。");
	add("$low", "function", "$low(array, input int dimension = 1)", "int", "返回维度下界。");
	add("$high", "function", "$high(array, input int dimension = 1)", "int", "返回维度上界。");
	add("$increment", "function", "$increment(array, input int dimension = 1)", "int",
		"返回维度方向：+1 或 -1。");
	add("$width", "task", "$width(input time reference_event, input time limit, "
		"input time threshold = 0)", "", "SDF 脉冲宽度检查。");

	// 命令行参数。
	add("$test$plusargs", "function", "$test$plusargs(input string plusarg)", "int",
		"测试命令行是否存在指定 +plusarg。",
		"1 = 找到匹配的 plusarg；0 = 没找到。");
	add("$value$plusargs", "function", "$value$plusargs(input string format, output ... args)",
		"int", "读取 +name=value 形式的命令行参数并转换类型。",
		"1 = 找到且转换成功；0 = 未找到或转换失败。");

	// 断言中的采样函数。
	add("$past", "function", "$past(expression, input int num_ticks = 1)", "同参数类型",
		"返回前 num_ticks 个采样时刻的表达式值。");
	add("$rose", "function", "$rose(expression)", "bit", "判断采样值是否出现上升沿。",
		"1 = 上一采样为 0、当前为 1；0 = 其它。");
	add("$fell", "function", "$fell(expression)", "bit", "判断采样值是否出现下降沿。",
		"1 = 上一采样为 1、当前为 0；0 = 其它。");
	add("$stable", "function", "$stable(expression)", "bit", "判断相邻采样值是否不变。",
		"1 = 不变；0 = 变化。");
	add("$changed", "function", "$changed(expression)", "bit", "判断相邻采样值是否变化。",
		"1 = 变化；0 = 不变。");
	add("$sampled", "function", "$sampled(expression)", "同参数类型", "返回当前采样时刻的值。");
	add("$assertoff", "task", "$assertoff(input int levels = 0, input ... modules)", "",
		"关闭断言检查。");
	add("$asserton", "task", "$asserton(input int levels = 0, input ... modules)", "",
		"重新打开断言检查。");
	add("$assertkill", "task", "$assertkill(input int levels = 0, input ... modules)", "",
		"终止正在执行的断言线程。");
	add("$assertcontrol", "task",
		"$assertcontrol(input int control_type, input int directive_type, input int levels = 0, "
		"input ... modules)", "", "统一控制断言/覆盖率的开关与动作。");

	// VCD 波形与存储器文件。
	add("$dumpfile", "task", "$dumpfile(input string filename)", "",
		"指定 VCD 波形文件名。");
	add("$dumpvars", "task", "$dumpvars(input int levels = 0, input ... modules)", "",
		"开始记录指定层次的波形，levels=0 表示全部。");
	add("$dumpoff", "task", "$dumpoff", "", "暂停波形记录。");
	add("$dumpon", "task", "$dumpon", "", "恢复波形记录。");
	add("$dumpall", "task", "$dumpall", "", "立即写出所有变量的当前值。");
	add("$dumpflush", "task", "$dumpflush", "", "把波形缓冲区写入文件。");
	add("$readmemb", "task",
		"$readmemb(input string filename, output memory mem, input int start = 0, "
		"input int finish = -1)", "", "把二进制文本读入存储器。");
	add("$readmemh", "task",
		"$readmemh(input string filename, output memory mem, input int start = 0, "
		"input int finish = -1)", "", "把十六进制文本读入存储器。");
	add("$writememb", "task",
		"$writememb(input string filename, input memory mem, input int start = 0, "
		"input int finish = -1)", "", "把存储器按二进制文本写出。");
	add("$writememh", "task",
		"$writememh(input string filename, input memory mem, input int start = 0, "
		"input int finish = -1)", "", "把存储器按十六进制文本写出。");

	// SDF 时序检查与回放。
	add("$setup", "task", "$setup(input time data_event, input time reference_event, "
		"input time limit)", "", "SDF 建立时间检查：数据事件早于时钟事件时报告违例。");
	add("$hold", "task", "$hold(input time reference_event, input time data_event, "
		"input time limit)", "", "SDF 保持时间检查：数据事件早于时钟事件时报告违例。");
	add("$setuphold", "task", "$setuphold(input time reference_event, input time data_event, "
		"input time setup_limit, input time hold_limit)", "",
		"同时做建立与保持时间检查。");
	add("$recovery", "task", "$recovery(input time reference_event, input time data_event, "
		"input time limit)", "", "SDF 恢复时间检查。");
	add("$removal", "task", "$removal(input time reference_event, input time data_event, "
		"input time limit)", "", "SDF 移除时间检查。");
	add("$recrem", "task", "$recrem(input time reference_event, input time data_event, "
		"input time recovery_limit, input time removal_limit)", "",
		"同时做恢复与移除时间检查。");
	add("$skew", "task", "$skew(input time reference_event, input time data_event, "
		"input time limit)", "", "SDF 偏斜检查。");
	add("$timeskew", "task", "$timeskew(input time reference_event, input time data_event, "
		"input time limit, input bit event_based = 0)", "", "SDF 时间偏斜检查。");
	add("$fullskew", "task", "$fullskew(input time reference_event, input time data_event, "
		"input time limit1, input time limit2)", "", "SDF 双向偏斜检查。");
	add("$period", "task", "$period(input time reference_event, input time limit)", "",
		"SDF 周期检查。");
	add("$nochange", "task", "$nochange(input time reference_event, input time data_event, "
		"input time start_edge_offset, input time end_edge_offset)", "",
		"SDF 电平不变检查。");
	add("$record", "task", "$record(input string filename)", "", "记录 SDF 时序信息。");
	add("$replay", "task", "$replay(input string filename)", "", "回放 SDF 时序信息。");
	add("$sdf_annotate", "task", "$sdf_annotate(input string sdf_file, input ... args)", "",
		"把 SDF 文件反标到时序检查。");

	// 数学函数（IEEE 1800 §20.8）。
	add("$ln", "function", "$ln(input real x)", "real", "自然对数。");
	add("$log10", "function", "$log10(input real x)", "real", "以 10 为底的对数。");
	add("$exp", "function", "$exp(input real x)", "real", "自然指数。");
	add("$sqrt", "function", "$sqrt(input real x)", "real", "平方根。");
	add("$pow", "function", "$pow(input real base, input real exponent)", "real",
		"幂运算 base^exponent。");
	add("$floor", "function", "$floor(input real x)", "real", "向下取整。");
	add("$ceil", "function", "$ceil(input real x)", "real", "向上取整。");
	add("$sin", "function", "$sin(input real x)", "real", "正弦（弧度）。");
	add("$cos", "function", "$cos(input real x)", "real", "余弦（弧度）。");
	add("$tan", "function", "$tan(input real x)", "real", "正切（弧度）。");
	add("$asin", "function", "$asin(input real x)", "real", "反正弦。");
	add("$acos", "function", "$acos(input real x)", "real", "反余弦。");
	add("$atan", "function", "$atan(input real x)", "real", "反正切。");
	add("$atan2", "function", "$atan2(input real y, input real x)", "real",
		"按象限返回 y/x 的反正切。");
	add("$hypot", "function", "$hypot(input real x, input real y)", "real",
		"返回 sqrt(x*x + y*y)。");
	add("$sinh", "function", "$sinh(input real x)", "real", "双曲正弦。");
	add("$cosh", "function", "$cosh(input real x)", "real", "双曲余弦。");
	add("$tanh", "function", "$tanh(input real x)", "real", "双曲正切。");
	add("$asinh", "function", "$asinh(input real x)", "real", "反双曲正弦。");
	add("$acosh", "function", "$acosh(input real x)", "real", "反双曲余弦。");
	add("$atanh", "function", "$atanh(input real x)", "real", "反双曲正切。");

	// 断言 pass/fail/vacuous 控制。
	add("$assertpasson", "task", "$assertpasson(input int levels = 0, input ... modules)", "",
		"断言成功时继续执行 pass 动作。");
	add("$assertpassoff", "task", "$assertpassoff(input int levels = 0, input ... modules)", "",
		"断言成功时不执行 pass 动作。");
	add("$assertfailon", "task", "$assertfailon(input int levels = 0, input ... modules)", "",
		"断言失败时继续执行 fail 动作。");
	add("$assertfailoff", "task", "$assertfailoff(input int levels = 0, input ... modules)", "",
		"断言失败时不执行 fail 动作。");
	add("$assertnonvacuouson", "task",
		"$assertnonvacuouson(input int levels = 0, input ... modules)", "",
		"仅非空成功（non-vacuous success）时执行 pass 动作。");
	add("$assertvacuousoff", "task",
		"$assertvacuousoff(input int levels = 0, input ... modules)", "",
		"空成功（vacuous success）时不执行 pass 动作。");

	// 覆盖率控制/查询。
	add("$coverage_control", "function",
		"$coverage_control(input int control, input int coverage_type, input int scope, "
		"input string name)", "int", "控制覆盖率采集、报告与数据库操作。");
	add("$coverage_get_max", "function",
		"$coverage_get_max(input int coverage_type, input int scope, input string name)", "int",
		"返回指定覆盖组的最大覆盖率。");
	add("$coverage_get", "function",
		"$coverage_get(input int coverage_type, input int scope, input string name)", "int",
		"返回指定覆盖组的当前覆盖率。");
	add("$coverage_merge", "function",
		"$coverage_merge(input int coverage_type, input string name)", "int",
		"合并覆盖率数据库。");
	add("$coverage_save", "function",
		"$coverage_save(input int coverage_type, input string name)", "int",
		"保存覆盖率数据库。");
	add("$get_coverage", "function", "$get_coverage()", "real",
		"返回当前所有覆盖组的总覆盖率。",
		"0–100 的百分比；没有覆盖数据时为 0。");
	add("$set_coverage_db_name", "task", "$set_coverage_db_name(input string name)", "",
		"设置覆盖率数据库文件名。");
	add("$load_coverage_db", "task", "$load_coverage_db(input string name)", "",
		"加载覆盖率数据库。");

	// 全局时钟采样函数。
	add("$future_gclk", "function", "$future_gclk(expression)", "同参数类型",
		"返回表达式在下一个全局时钟沿的采样值。");
	add("$rising_gclk", "function", "$rising_gclk(expression)", "bit",
		"表达式在全局时钟沿上升时返回 1。");
	add("$falling_gclk", "function", "$falling_gclk(expression)", "bit",
		"表达式在全局时钟沿下降时返回 1。");
	add("$steady_gclk", "function", "$steady_gclk(expression)", "bit",
		"表达式在全局时钟沿保持不变时返回 1。");
	add("$changing_gclk", "function", "$changing_gclk(expression)", "bit",
		"表达式在全局时钟沿发生变化时返回 1。");
	add("$global_clock", "function", "$global_clock()", "clocking event",
		"返回全局时钟事件。");

	// 随机队列/统计分析（Verilog-2001 继承）。
	add("$q_initialize", "function",
		"$q_initialize(input int q_id, input int q_type, input int max_length)", "int",
		"初始化随机队列。",
		"0 = 成功；非 0 = 错误码（队列已存在、参数非法、内存不足等）。");
	add("$q_add", "function", "$q_add(input int q_id, input int job_id, input int inform_id)",
		"int", "向随机队列加入一个作业。",
		"0 = 成功；非 0 = 错误码（队列已满、队列不存在等）。");
	add("$q_remove", "function",
		"$q_remove(input int q_id, input int job_id, input int inform_id)", "int",
		"从随机队列取出一个作业。",
		"0 = 成功；非 0 = 错误码（队列为空、队列不存在等）。");
	add("$q_full", "function", "$q_full(input int q_id)", "int",
		"判断随机队列是否已满。",
		"1 = 已满；0 = 未满。");
	add("$q_exam", "function",
		"$q_exam(input int q_id, input int statistic, output int value)", "int",
		"读取随机队列统计信息并写入 value。",
		"0 = 成功；非 0 = 错误码（队列或统计项不存在等）。");

	// Verilog-2001 组合逻辑建模任务（$async$* / $sync$*）。
	add("$async$and$array", "task",
		"$async$and$array(output memory out, input memory in1, input memory in2)", "",
		"异步与：逐元素 out = in1 & in2。");
	add("$async$nand$array", "task",
		"$async$nand$array(output memory out, input memory in1, input memory in2)", "",
		"异步与非：逐元素 out = ~(in1 & in2)。");
	add("$async$or$array", "task",
		"$async$or$array(output memory out, input memory in1, input memory in2)", "",
		"异步或：逐元素 out = in1 | in2。");
	add("$async$nor$array", "task",
		"$async$nor$array(output memory out, input memory in1, input memory in2)", "",
		"异步或非：逐元素 out = ~(in1 | in2)。");
	add("$async$and$plane", "task",
		"$async$and$plane(output reg out, input reg in1, input reg in2)", "",
		"异步与：按位 out = in1 & in2。");
	add("$async$nand$plane", "task",
		"$async$nand$plane(output reg out, input reg in1, input reg in2)", "",
		"异步与非：按位 out = ~(in1 & in2)。");
	add("$async$or$plane", "task",
		"$async$or$plane(output reg out, input reg in1, input reg in2)", "",
		"异步或：按位 out = in1 | in2。");
	add("$async$nor$plane", "task",
		"$async$nor$plane(output reg out, input reg in1, input reg in2)", "",
		"异步或非：按位 out = ~(in1 | in2)。");
	add("$sync$and$array", "task",
		"$sync$and$array(output memory out, input memory in1, input memory in2)", "",
		"同步与：在时钟沿逐元素 out = in1 & in2。");
	add("$sync$nand$array", "task",
		"$sync$nand$array(output memory out, input memory in1, input memory in2)", "",
		"同步与非：在时钟沿逐元素 out = ~(in1 & in2)。");
	add("$sync$or$array", "task",
		"$sync$or$array(output memory out, input memory in1, input memory in2)", "",
		"同步或：在时钟沿逐元素 out = in1 | in2。");
	add("$sync$nor$array", "task",
		"$sync$nor$array(output memory out, input memory in1, input memory in2)", "",
		"同步或非：在时钟沿逐元素 out = ~(in1 | in2)。");
	add("$sync$and$plane", "task",
		"$sync$and$plane(output reg out, input reg in1, input reg in2)", "",
		"同步与：在时钟沿按位 out = in1 & in2。");
	add("$sync$nand$plane", "task",
		"$sync$nand$plane(output reg out, input reg in1, input reg in2)", "",
		"同步与非：在时钟沿按位 out = ~(in1 & in2)。");
	add("$sync$or$plane", "task",
		"$sync$or$plane(output reg out, input reg in1, input reg in2)", "",
		"同步或：在时钟沿按位 out = in1 | in2。");
	add("$sync$nor$plane", "task",
		"$sync$nor$plane(output reg out, input reg in1, input reg in2)", "",
		"同步或非：在时钟沿按位 out = ~(in1 | in2)。");

	// VCD/EVCD 控制补充。
	add("$dumplimit", "task", "$dumplimit(input int limit)", "",
		"限制 VCD 文件最大字节数。");
	add("$dumpports", "task", "$dumpports(input string filename, input ... modules)", "",
		"记录端口电平变化（EVCD）。");
	add("$dumpportsoff", "task", "$dumpportsoff(input ... modules)", "",
		"暂停端口变化记录。");
	add("$dumpportson", "task", "$dumpportson(input ... modules)", "",
		"恢复端口变化记录。");
	add("$dumpportsall", "task", "$dumpportsall(input ... modules)", "",
		"立即写出所有端口当前值。");
	add("$dumpportsflush", "task", "$dumpportsflush", "",
		"把 EVCD 缓冲区写入文件。");
	add("$dumpportslimit", "task", "$dumpportslimit(input int limit)", "",
		"限制 EVCD 文件最大字节数。");

	return table;
}

} // namespace

const QVector<SystemRoutine> &systemRoutines() {
	static const QVector<SystemRoutine> table = buildTable();
	return table;
}

const SystemRoutine *findSystemRoutine(const QString &name) {
	for (const SystemRoutine &routine : systemRoutines()) {
		if (routine.name == name)
			return &routine;
	}
	return nullptr;
}

} // namespace svedit::hdl
