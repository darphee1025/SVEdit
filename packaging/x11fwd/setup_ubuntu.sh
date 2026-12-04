#!/usr/bin/env bash
# Ubuntu 24.04 容器内一次性安装：sshd + X 客户端 + 产物需要由宿主提供的 GL 库。
# 用途见 x11fwd/Dockerfile 顶部注释（glibc 2.39，能直接跑本机 Qt6 产物）。
set -eu

export DEBIAN_FRONTEND=noninteractive
apt-get -qq update
apt-get -qq install -y --no-install-recommends \
	openssh-server xauth xterm \
	libgl1 libegl1 libglvnd0 libglx0 libopengl0 libglx-mesa0 libgl1-mesa-dri \
	libxkbcommon0 libxkbcommon-x11-0 libsystemd0 libxcb1 libx11-6 \
	libc6 fonts-liberation
apt-get clean

useradd -m -s /bin/bash tester
mkdir -p /home/tester/.ssh /run/sshd
chmod 700 /home/tester/.ssh
ssh-keygen -A
{
	echo "Port 2222"
	echo "X11Forwarding yes"
	echo "X11DisplayOffset 10"
	echo "X11UseLocalhost yes"
	echo "UseDNS no"
	echo "PasswordAuthentication no"
	echo "PubkeyAuthentication yes"
	echo "PermitEmptyPasswords no"
} >> /etc/ssh/sshd_config
chown -R tester:tester /home/tester
echo "容器基线就绪：$(grep PRETTY /etc/os-release | cut -d'"' -f2)，glibc $(ldd --version | head -1 | grep -oE '[0-9]+\.[0-9]+')"
