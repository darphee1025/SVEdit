#!/usr/bin/env bash
# 容器内一次性安装：CentOS 7 EOL 源改写 + sshd/X 客户端库 + 普通用户。
# 由 x11fwd/Dockerfile 里 COPY 后执行（不在 RUN 里塞 heredoc——传统构建器会把
# 多行 RUN 的续行处理掉，导致 here-document 读不到正文而静默不执行）。
set -eu

if ! grep -q "CentOS Linux release 7" /etc/centos-release; then
	echo "非 CentOS 7，跳过"; exit 1
fi
REL="$(grep -oE 'release 7\.[0-9]+\.[0-9]+' /etc/centos-release | awk '{print $2}')"
[ -n "$REL" ] || REL=7.9.2009

MIRROR="${VAULT_MIRROR:-https://mirrors.tuna.tsinghua.edu.cn/centos-vault}"
if [ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 25 "$MIRROR/$REL/os/x86_64/repodata/repomd.xml" || echo 000)" != 200 ]; then
	for alt in http://archive.kernel.org/centos-vault https://linuxsoft.cern.ch/centos-vault https://vault.centos.org/centos; do
		if [ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 25 "$alt/$REL/os/x86_64/repodata/repomd.xml" || echo 000)" = 200 ]; then
			MIRROR="$alt"; break
		fi
	done
fi
echo "使用 vault 镜像：$MIRROR（$REL）"

mkdir -p /etc/yum.repos.d/disabled
for f in /etc/yum.repos.d/CentOS-*.repo; do
	[ -e "$f" ] && mv -f "$f" /etc/yum.repos.d/disabled/ || true
done
cat > /etc/yum.repos.d/zz-vault.repo <<EOF
[base-vault]
name=CentOS 7 base (vault)
baseurl=$MIRROR/$REL/os/x86_64/
gpgcheck=1
gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-CentOS-7
enabled=1
[updates-vault]
name=CentOS 7 updates (vault)
baseurl=$MIRROR/$REL/updates/x86_64/
gpgcheck=1
gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-CentOS-7
enabled=1
EOF

yum -y install openssh-server openssh-clients xorg-x11-xauth xterm \
	mesa-libGL mesa-libEGL libxkbcommon libxkbcommon-x11 libxcb libX11
yum clean all
rpm -q openssh-server xorg-x11-xauth xterm >/dev/null

useradd -m -s /bin/bash tester
mkdir -p /home/tester/.ssh /var/run/sshd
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
# centos:7 基础镜像里的 /etc/machine-id 是 0 字节，libdbus 遇到空 machine-id 会
# 直接 abort（实测会让 Qt5 产物启动即 core dump，看起来像应用缺陷）。真实 systemd
# 系统必有非空值，所以这里补一个，避免测试台产生假失败。
if [ ! -s /etc/machine-id ]; then
	dbus-uuidgen > /etc/machine-id 2>/dev/null \
		|| head -c 16 /dev/urandom | od -An -tx1 | tr -d ' \n' > /etc/machine-id
	chmod 644 /etc/machine-id
fi

chown -R tester:tester /home/tester
echo "容器基线就绪：$(cat /etc/centos-release)，glibc $(ldd --version | head -1 | grep -oE '[0-9]+\.[0-9]+')"
