// 需要真实 pty 的用例的环境预检。
//
// pty 是「伪终端」：forkpty() 打开 /dev/ptmx 拿一对 master/slave，slave 落在 /dev/pts/N。
// 受限执行环境（沙箱、精简容器的 /dev）只给 null/zero/urandom 这几个节点，没有 /dev/ptmx，
// forkpty 返回 -1，终端面板 running() 恒为 false——那是环境缺设备，不是代码坏了。
//
// 用法：在启动 shell 的测试函数第一行加 REQUIRE_PTY();，没有 pty 时该用例记为 skipped。
// 真实桌面与 svedit-baseline-c7 容器都有 pty，所以这层预检不会掩盖真正的失败。
#pragma once

#include <QtTest>

#include <fcntl.h>
#include <unistd.h>

namespace svedit_test {

inline bool ptyAvailable()
{
	static const bool available = [] {
		const int fd = ::open("/dev/ptmx", O_RDWR | O_NOCTTY);
		if (fd < 0)
			return false;
		::close(fd);
		return true;
	}();
	return available;
}

} // namespace svedit_test

#define REQUIRE_PTY() \
	do { \
		if (!svedit_test::ptyAvailable()) \
			QSKIP("环境没有 /dev/ptmx（受限沙箱），跳过需要 pty 的终端用例"); \
	} while (false)
