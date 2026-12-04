#!/bin/sh
# 在容器内（转发会话里）验证随包启动入口的键盘路径保护是否真的生效。
# 做法：搭一棵只有启动入口和桩 bin/svedit 的假包树，避免改动真产物。
set -u
PKG="${1:-$HOME/pkg}"
[ -x "$PKG/svedit" ] || { echo "找不到 $PKG/svedit"; exit 2; }

T=$(mktemp -d)
mkdir -p "$T/bin"
printf '#!/bin/sh\necho "  实际生效: QT_IM_MODULE=[${QT_IM_MODULE-<未设置>}] DISPLAY=[${DISPLAY-<未设置>}] 参数=[$*]"\n' > "$T/bin/svedit"
chmod +x "$T/bin/svedit"
cp "$PKG/svedit" "$T/svedit"

echo "  分支 A 转发 DISPLAY + 环境带 ibus（你的真实情形）:"
DISPLAY=localhost:10.0 QT_IM_MODULE=ibus "$T/svedit" file.sv
echo "  分支 B 同上但显式要求系统输入法:"
SVEDIT_USE_SYSTEM_IME=1 DISPLAY=localhost:10.0 QT_IM_MODULE=ibus "$T/svedit"
echo "  分支 C 本机 DISPLAY（不该动环境）:"
DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus DISPLAY=:0 QT_IM_MODULE=ibus "$T/svedit"
echo "  分支 D 本机但无会话总线（ibus 连不上）:"
env -u DBUS_SESSION_BUS_ADDRESS DISPLAY=:0 QT_IM_MODULE=ibus "$T/svedit"
rm -rf "$T"
