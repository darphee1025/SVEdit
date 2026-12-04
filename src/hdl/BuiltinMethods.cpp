#include "hdl/BuiltinMethods.h"

namespace svedit::hdl {
namespace {

QVector<BuiltinMethod> buildTable() {
	QVector<BuiltinMethod> table;
	table.reserve(64);
	auto add = [&table](const char *name, const char *receiver, const char *signature,
		const char *returnType, const char *summary) {
		table.append({QString::fromUtf8(name), QString::fromUtf8(receiver),
			QString::fromUtf8(signature), QString::fromUtf8(returnType),
			QString::fromUtf8(summary)});
	};

	// string 内建方法。
	add("len", "string", "len()", "int", "返回字符串的字符数。");
	add("getc", "string", "getc(input int i)", "byte",
		"返回第 i 个字符；越界返回 0。");
	add("putc", "string", "putc(input int i, input byte c)", "",
		"把第 i 个字符替换为 c。");
	add("substr", "string", "substr(input int i, input int j)", "string",
		"返回下标 i 到 j（含两端）的子串；越界或 i>j 时返回空串。");
	add("compare", "string", "compare(input string s)", "int",
		"按字典序比较：小于返回负数，相等返回 0，大于返回正数。");
	add("icompare", "string", "icompare(input string s)", "int",
		"同 compare，但忽略大小写。");
	add("atoi", "string", "atoi()", "int", "把字符串按十进制转成整数。");
	add("atohex", "string", "atohex()", "int", "把字符串按十六进制转成整数。");
	add("atooct", "string", "atooct()", "int", "把字符串按八进制转成整数。");
	add("atobin", "string", "atobin()", "int", "把字符串按二进制转成整数。");
	add("atoreal", "string", "atoreal()", "real", "把字符串转成实数。");
	add("itoa", "string", "itoa(input int i, input int size = 0)", "string",
		"把整数转成十进制字符串；size 为最小宽度。");
	add("hextoa", "string", "hextoa(input int i, input int size = 0)", "string",
		"把整数转成十六进制字符串。");
	add("octtoa", "string", "octtoa(input int i, input int size = 0)", "string",
		"把整数转成八进制字符串。");
	add("bintoa", "string", "bintoa(input int i, input int size = 0)", "string",
		"把整数转成二进制字符串。");
	add("realtoa", "string",
		"realtoa(input real r, input int size = 0, input int precision = 6)", "string",
		"把实数转成字符串；precision 为小数位数。");
	add("toupper", "string", "toupper()", "string", "返回全大写的副本。");
	add("tolower", "string", "tolower()", "string", "返回全小写的副本。");

	// 数组 / 队列 / 关联数组的常用内建方法。
	add("size", "array/queue", "size()", "int", "返回数组、队列或字符串的元素个数。");
	add("delete", "array/queue/associative", "delete([input index])", "",
		"删除指定元素；无参数时清空整个容器。");
	add("push_back", "queue", "push_back(input element)", "", "把元素压入队列尾部。");
	add("pop_back", "queue", "pop_back()", "element", "弹出并返回队列尾部元素。");
	add("push_front", "queue", "push_front(input element)", "", "把元素压入队列头部。");
	add("pop_front", "queue", "pop_front()", "element", "弹出并返回队列头部元素。");
	add("insert", "array/queue", "insert(input int index, input element)", "",
		"在指定下标前插入元素。");
	add("exists", "associative", "exists(input index)", "int",
		"关联数组存在该下标时返回 1。");
	add("num", "associative/enum/mailbox", "num()", "int",
		"返回关联数组条目数、枚举值个数或邮箱消息数。");
	add("first", "enum/associative", "first([ref index])", "enum/int",
		"枚举：返回第一个枚举值；关联数组：把 index 设为第一个下标。");
	add("last", "enum/associative", "last([ref index])", "enum/int",
		"枚举：返回最后一个枚举值；关联数组：把 index 设为最后一个下标。");
	add("next", "enum/associative", "next([ref index])", "enum/int",
		"枚举：返回下一个枚举值；关联数组：把 index 移到下一个已有下标。");
	add("prev", "enum/associative", "prev([ref index])", "enum/int",
		"枚举：返回上一个枚举值；关联数组：把 index 移到上一个已有下标。");
	add("name", "enum", "name()", "string", "返回当前枚举值的名字。");
	add("find", "array", "find() with (item)", "queue",
		"返回满足 with 条件的元素队列。");
	add("find_index", "array", "find_index() with (item)", "queue",
		"返回满足条件的元素下标队列。");
	add("find_first", "array", "find_first() with (item)", "queue",
		"返回第一个满足条件的元素。");
	add("find_first_index", "array", "find_first_index() with (item)", "queue",
		"返回第一个满足条件的元素下标。");
	add("find_last", "array", "find_last() with (item)", "queue",
		"返回最后一个满足条件的元素。");
	add("find_last_index", "array", "find_last_index() with (item)", "queue",
		"返回最后一个满足条件的元素下标。");
	add("min", "array", "min()", "element", "返回数组中的最小值。");
	add("max", "array", "max()", "element", "返回数组中的最大值。");
	add("unique", "array", "unique()", "queue", "返回去重后的元素队列。");
	add("unique_index", "array", "unique_index()", "queue", "返回去重元素的下标队列。");
	add("sort", "array", "sort()", "", "原地升序排序。");
	add("rsort", "array", "rsort()", "", "原地降序排序。");
	add("reverse", "array", "reverse()", "", "原地反转元素顺序。");
	add("shuffle", "array", "shuffle()", "", "原地随机打乱元素顺序。");
	add("sum", "array", "sum()", "element", "返回所有元素之和。");
	add("product", "array", "product()", "element", "返回所有元素之积。");
	add("and", "array", "and()", "element", "返回所有元素的按位与。");
	add("or", "array", "or()", "element", "返回所有元素的按位或。");
	add("xor", "array", "xor()", "element", "返回所有元素的按位异或。");
	add("join", "array", "join(input string separator = \"\")", "string",
		"把字符串数组用分隔符连接成一个字符串。");

	// 类：构造、随机化与约束开关。
	add("new", "class", "new(input ... args)", "class handle",
		"构造对象；参数由类的 new 函数声明决定。");
	add("randomize", "class", "randomize() [with { ... }]", "int",
		"按 rand/constraint 随机化对象；成功返回 1。");
	add("pre_randomize", "class", "pre_randomize()", "",
		"randomize 前自动调用的用户回调。");
	add("post_randomize", "class", "post_randomize()", "",
		"randomize 后自动调用的用户回调。");
	add("srandom", "class/process", "srandom(input int seed)", "",
		"设置对象或进程的随机数种子。");
	add("get_randstate", "class", "get_randstate()", "string",
		"返回当前随机数状态，可传给 set_randstate。");
	add("set_randstate", "class", "set_randstate(input string state)", "",
		"恢复 get_randstate 保存的随机数状态。");
	add("rand_mode", "class", "rand_mode(input bit on)", "int",
		"打开/关闭对象的随机化；无参数时查询当前状态。");
	add("constraint_mode", "class", "constraint_mode(input bit on)", "int",
		"打开/关闭约束；无参数时查询当前状态。");

	// 进程。
	add("self", "process", "self()", "process", "返回当前进程的句柄。");
	add("status", "process", "status()", "process::state",
		"返回进程状态（FINISHED/KILLED/RUNNING/WAITING/SUSPENDED）。");
	add("kill", "process", "kill()", "", "强制结束进程。");
	add("await", "process", "await()", "", "等待进程结束。");
	add("suspend", "process", "suspend()", "", "挂起进程。");
	add("resume", "process", "resume()", "", "恢复被挂起的进程。");

	// mailbox / semaphore。
	add("put", "mailbox/semaphore", "put(input item_or_keyCount)", "",
		"邮箱：放入一条消息；信号量：释放 keyCount 个钥匙。");
	add("try_put", "mailbox", "try_put(input item)", "int",
		"尝试放入消息；成功返回 1。");
	add("get", "mailbox/semaphore", "get(ref item_or_keyCount)", "",
		"邮箱：取出一条消息；信号量：取得 keyCount 个钥匙。");
	add("try_get", "mailbox/semaphore", "try_get(ref item_or_keyCount)", "int",
		"非阻塞取消息/钥匙；成功返回 1。");
	add("peek", "mailbox", "peek(ref item)", "",
		"查看 mailbox 中最早的消息但不取出。");
	add("try_peek", "mailbox", "try_peek(ref item)", "int",
		"非阻塞查看 mailbox 消息；成功返回 1。");

	// event。
	add("triggered", "event", "triggered()", "bit",
		"事件在当前时间步被触发过时返回 1。");
	add("wait_trigger", "event", "wait_trigger()", "",
		"等待事件被触发（边沿敏感）。");
	add("wait_ptrigger", "event", "wait_ptrigger()", "",
		"等待事件被触发（持久敏感）。");
	add("wait_on", "event", "wait_on()", "", "等待事件变为 on 状态。");
	add("wait_off", "event", "wait_off()", "", "等待事件变为 off 状态。");

	// covergroup。
	add("sample", "covergroup", "sample()", "", "立即采样一次覆盖组。");
	add("start", "covergroup", "start()", "", "启动覆盖组采样。");
	add("stop", "covergroup", "stop()", "", "停止覆盖组采样。");
	add("set_inst_name", "covergroup", "set_inst_name(input string name)", "",
		"设置覆盖组实例名。");
	add("get_coverage", "covergroup", "get_coverage()", "real",
		"返回该覆盖组类型所有实例的总覆盖率。");
	add("get_inst_coverage", "covergroup", "get_inst_coverage()", "real",
		"返回当前覆盖组实例的覆盖率。");

	return table;
}

} // namespace

const QVector<BuiltinMethod> &builtinMethods() {
	static const QVector<BuiltinMethod> table = buildTable();
	return table;
}

const BuiltinMethod *findBuiltinMethod(const QString &name) {
	for (const BuiltinMethod &method : builtinMethods()) {
		if (method.name == name)
			return &method;
	}
	return nullptr;
}

} // namespace svedit::hdl
