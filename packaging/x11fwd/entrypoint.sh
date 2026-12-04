#!/bin/bash
# 容器入口：把宿主生成的公钥装进 tester 账户，然后前台跑 sshd。
# 公钥通过 -v 挂载到 /keys/id_ed25519.pub，私钥不进镜像也不进容器。
set -eu

if [ -f /keys/id_ed25519.pub ]; then
	cp /keys/id_ed25519.pub /home/tester/.ssh/authorized_keys
	chown -R tester:tester /home/tester/.ssh
	chmod 600 /home/tester/.ssh/authorized_keys
else
	echo "警告: 未挂载 /keys/id_ed25519.pub，将无法公钥登录" >&2
fi

exec /usr/sbin/sshd -D -e -p "${SSHD_PORT:-2222}"
