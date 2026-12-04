#!/usr/bin/env bash
# 兼容性闸门：检查 ELF 产物要求的最高 glibc / libstdc++ 符号版本是否超过目标基线。
#
# 用法：
#   tools/check_glibc.sh <基线名|最高版本> [产物...]
#   基线名：centos7=2.17  rocky8=2.28  deepin25=2.38
# rocky8 的 2.28 已用 rockylinux/rockylinux:8.10 容器实测（GLIBC_2.28 / GLIBCXX_3.4.25）。
# RHEL 系共用一份按 centos7 上限构建的产物即可，因此实际交付以 centos7 判定为准。
# 例：
#   tools/check_glibc.sh centos7 build/bin/svedit
#
# 退出码：0 通过；1 超限（不得宣称可在该目标系统运行）；2 用法或工具错误。
# 说明：本脚本只做静态符号检查，不能替代在真实目标系统上的运行与输入法验收。
set -u

case "${1:-}" in
	centos7|rhel7) MAX="2.17" ;;
	rocky8|rhel8)  MAX="2.28" ;;
	deepin25)      MAX="2.38" ;;
	[0-9]*)        MAX="${1:-}" ;;
	*) echo "用法: $0 <centos7|rocky8|deepin25|最高版本> [产物...]"; exit 2 ;;
esac
shift || true

TARGETS=("$@")
if [ ${#TARGETS[@]} -eq 0 ]; then
	TARGETS=("build/bin/svedit")
fi

command -v objdump >/dev/null || { echo "缺少 objdump"; exit 2; }

ver_le() { [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -n1)" = "$1" ]; }

status=0
for target in "${TARGETS[@]}"; do
	[ -e "$target" ] || { echo "跳过（不存在）: $target"; continue; }

	glibc_max="$(objdump -T "$target" 2>/dev/null | grep -oE 'GLIBC_[0-9.]+' | sed 's/GLIBC_//' | sort -V | tail -1)"
	cxx_max="$(objdump -T "$target" 2>/dev/null | grep -oE 'GLIBCXX_[0-9.]+' | sed 's/GLIBCXX_//' | sort -V | tail -1)"
	cxx_max="${cxx_max:-0}"
	glibc_max="${glibc_max:-0}"

	printf '%-40s glibc<=%s 需要 %s ; libstdc++ GLIBCXX 需要 %s\n' "$target" "$MAX" "$glibc_max" "$cxx_max"

	if ver_le "$glibc_max" "$MAX"; then
		echo "  glibc 符号检查：通过"
	else
		echo "  glibc 符号检查：失败（$glibc_max > $MAX，该产物不能在基线 glibc $MAX 上运行）"
		status=1
	fi

	# libstdc++ 符号版本对照（CentOS 7 系统自带最高 GLIBCXX_3.4.19；Rocky 8 为 3.4.25）
	case "$MAX" in
	2.17) CXX_LIMIT="3.4.19" ;;
	2.28) CXX_LIMIT="3.4.25" ;;
	*)    CXX_LIMIT="99.99" ;;
	esac
	if ver_le "$cxx_max" "$CXX_LIMIT"; then
		echo "  libstdc++ 符号检查：通过（目标系统自带可达 $CXX_LIMIT）"
	else
		echo "  libstdc++ 符号检查：失败（需要 $cxx_max > $CXX_LIMIT，必须随包携带 libstdc++ 或改用更旧工具链）"
		status=1
	fi
done

exit $status
