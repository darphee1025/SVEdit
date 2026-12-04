// fork 之前把给子进程的东西全部编码好：程序名、目录、环境变量。
//
// 为什么需要它：终端用 forkpty 起 shell，而 svedit 是多线程的 Qt 程序。fork 之后**只能**调用
// async-signal-safe 的函数——子进程里如果再碰 QString/QByteArray 的转换（分配内存、可能撞上
// 其他线程持有的堆锁），轻则卡死、重则 abort。真机上就见过 forkpty 子进程留下 SIGABRT core
// （execfn 仍是测试程序，说明死在 exec 之前）。
//
// 于是改成：父进程准备好一段连续的 NUL 分隔缓冲区与指向它的 argv/envp，子进程只调一次
// execve()，全程不分配内存。
#pragma once

#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <QVector>

namespace svedit {

class TerminalSpawn {
public:
	/// 在 fork 之前调用；返回的对象只在同一个线程里构造、在子进程里读。
	static TerminalSpawn prepare(const QString &program, const QString &directory,
		const QProcessEnvironment &environment);

	/// 只在 fork 出来的子进程里调用：execve 成功不返回，失败 _exit(127)。
	void exec() const;

private:
	const char *program() const { return m_buffer.constData() + m_programOffset; }
	const char *directory() const { return m_buffer.constData() + m_directoryOffset; }

	// 所有字符串（程序名、目录、KEY=VALUE…）都放在这一块连续内存里，以 '\0' 分隔；
	// QByteArray 隐式共享，对象被复制时数据指针不变，所以 m_argv / m_envp 里的指针仍然有效。
	QByteArray m_buffer;
	int m_programOffset = 0;
	int m_directoryOffset = 0;
	QVector<char *> m_argv;
	QVector<char *> m_envp;
};

} // namespace svedit
