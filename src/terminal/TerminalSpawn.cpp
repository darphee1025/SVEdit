#include "terminal/TerminalSpawn.h"

#include <unistd.h>

#include <utility>

namespace svedit {

TerminalSpawn TerminalSpawn::prepare(const QString &program, const QString &directory,
	const QProcessEnvironment &environment)
{
	TerminalSpawn spawn;

	QByteArray buffer;
	QVector<int> argvOffsets;
	QVector<int> envOffsets;
	const auto append = [&buffer](const QByteArray &text) {
		const int offset = buffer.size();
		buffer.append(text);
		buffer.append('\0');
		return offset;
	};

	argvOffsets.append(append(program.toLocal8Bit()));
	argvOffsets.append(append(QByteArrayLiteral("-i")));
	spawn.m_programOffset = argvOffsets.first();
	spawn.m_directoryOffset = append(directory.toLocal8Bit());

	// 环境变量按 KEY=VALUE 拼好，交给 execve 的 envp；子进程不必再 setenv。
	const QStringList keys = environment.keys();
	for (const QString &key : keys) {
		QByteArray entry = key.toLocal8Bit();
		entry.append('=');
		entry.append(environment.value(key).toLocal8Bit());
		envOffsets.append(append(entry));
	}

	spawn.m_buffer = std::move(buffer);
	// 缓冲区定稿后才取指针：此后只读，不再 append，指针一直有效。
	char *base = spawn.m_buffer.data();
	spawn.m_argv.reserve(argvOffsets.size() + 1);
	for (int offset : argvOffsets)
		spawn.m_argv.append(base + offset);
	spawn.m_argv.append(nullptr);
	spawn.m_envp.reserve(envOffsets.size() + 1);
	for (int offset : envOffsets)
		spawn.m_envp.append(base + offset);
	spawn.m_envp.append(nullptr);
	return spawn;
}

void TerminalSpawn::exec() const
{
	if (::chdir(directory()) != 0)
		::chdir("/");
	::execve(program(), m_argv.constData(), m_envp.constData());
	::_exit(127);
}

} // namespace svedit
