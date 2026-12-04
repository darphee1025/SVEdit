#!/usr/bin/env bash
# CentOS 7 已 EOL：mirrorlist.centos.org 停服、vault.centos.org 对部分网络返回 403，
# 容器里 `yum install` 会直接失败。本脚本把仓库改写到可访问的 vault 镜像并验证元数据。
#
#   bash fix_centos7_repos.sh            # 自动挑选可用镜像
#   SVEDIT_MIRROR=https://... bash fix_centos7_repos.sh   # 指定镜像前缀
#
# 镜像前缀指向 centos-vault 的根，需含 7.9.2009/{os,updates,extras}/x86_64 结构。
# 只在构建容器内使用；目标机不装任何东西（免管理员交付的前提）。
set -eu

CANDIDATES=(
	"https://mirrors.tuna.tsinghua.edu.cn/centos-vault"
	"http://archive.kernel.org/centos-vault"
	"https://linuxsoft.cern.ch/centos-vault"
	"https://vault.centos.org/centos"
)
[ -n "${SVEDIT_MIRROR:-}" ] && CANDIDATES=("$SVEDIT_MIRROR" "${CANDIDATES[@]}")

if ! grep -q "CentOS Linux release 7" /etc/centos-release 2>/dev/null; then
	echo "不是 CentOS 7（$(cat /etc/centos-release 2>/dev/null || echo 未知发行版)），不改写仓库"
	exit 0
fi

REL="$(grep -oE 'release 7\.[0-9]+\.[0-9]+' /etc/centos-release | awk '{print $2}')"
[ -n "$REL" ] || REL=7.9.2009
echo "CentOS 7 版本 $REL，寻找可用的 vault 镜像…"

PICKED=""
for base in "${CANDIDATES[@]}"; do
	url="$base/$REL/os/x86_64/repodata/repomd.xml"
	code="$(curl -s -o /dev/null -w '%{http_code}' --max-time 25 "$url" || echo 000)"
	if [ "$code" = 200 ]; then
		echo "  可用：$base"
		PICKED="$base"
		break
	fi
	echo "  跳过（HTTP $code）：$base"
done
[ -n "$PICKED" ] || { echo "错误: 没有可访问的 vault 镜像。用 SVEDIT_MIRROR 指定一个后重试。"; exit 1; }

mkdir -p /etc/yum.repos.d/disabled
for f in /etc/yum.repos.d/CentOS-*.repo; do
	[ -e "$f" ] || continue
	mv -f "$f" /etc/yum.repos.d/disabled/ 2>/dev/null || true
done

cat > /etc/yum.repos.d/zz-svedit-vault.repo <<EOF
# 由 packaging/manylinux2014/fix_centos7_repos.sh 生成（CentOS 7 EOL 后的 vault 源）
[base-vault]
name=CentOS 7.9 base (vault)
baseurl=$PICKED/$REL/os/x86_64/
gpgcheck=1
gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-CentOS-7
enabled=1

[updates-vault]
name=CentOS 7.9 updates (vault)
baseurl=$PICKED/$REL/updates/x86_64/
gpgcheck=1
gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-CentOS-7
enabled=1

[extras-vault]
name=CentOS 7.9 extras (vault)
baseurl=$PICKED/$REL/extras/x86_64/
gpgcheck=1
gpgkey=file:///etc/pki/rpm-gpg/RPM-GPG-KEY-CentOS-7
enabled=1
EOF

yum -q clean all >/dev/null 2>&1 || true
if ! yum -q makecache >/dev/null 2>&1; then
	echo "提示: 元数据已改写但 makecache 失败；若报 GPG 检查错误，可在确认来源后加 --nogpgcheck 重试"
	ls -l /etc/pki/rpm-gpg/ | grep -i centos || echo "（镜像内没有 CentOS GPG 公钥文件）"
	exit 1
fi
echo "仓库已指向 $PICKED/$REL，元数据可用"
