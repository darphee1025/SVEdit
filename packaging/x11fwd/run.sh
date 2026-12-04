#!/usr/bin/env bash
# 在真 CentOS 7.9 容器里起 sshd，宿主用 `ssh -X` 登进去验证 X11 转发下的行为。
#
#   bash packaging/x11fwd/run.sh                      # CentOS 7.9 基线：只做转发链路与环境检查
#   TARGET=ubuntu2404 BUNDLE=dist/svedit-deepin25 bash packaging/x11fwd/run.sh   # 真跑产物
#   BUNDLE=dist/svedit-centos7 bash packaging/x11fwd/run.sh   # 顺带把产物拷进去跑就绪检查
#
# 能证明：DISPLAY 形态、键盘路径保护、启动入口判定、就绪脚本在该发行版上的输出、
#         独立候选窗能否穿过隧道显示到宿主 X。
# 不能证明：标准安装基线与"零补依赖"（容器里的包是我们装的）——那必须上真实目标机（AT-17）。
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
# 密钥目录放在仓库 build/ 下并用 uid 后缀：docker 挂载不存在的宿主目录时会以 root 建出来，
# 放在 /tmp 里一旦先被 docker 创建，本用户就再也写不进去了
KEYDIR="${KEYDIR:-$ROOT/build/x11fwd-keys-$(id -u)}"
# TARGET=centos7（真实基线，跑不了本机 Qt6 产物）| ubuntu2404（glibc 够新，可现在就跑 Qt6 产物）
TARGET="${TARGET:-centos7}"
case "$TARGET" in
ubuntu2404) DOCKERFILE="$HERE/Dockerfile.ubuntu"; IMG=svedit-x11fwd-u24; HOSTPORT="${HOSTPORT:-2224}" ;;
*) DOCKERFILE="$HERE/Dockerfile"; IMG=svedit-x11fwd-c7; HOSTPORT="${HOSTPORT:-2223}" ;;
esac
CTR="$IMG"
SSH_OPTS="-X -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o ConnectTimeout=10 -i $KEYDIR/id_ed25519"
# 每个目标用不同宿主端口，两类容器可同时存在（容器内 sshd 固定监听 2222）
RUN="${RUN:-}"

export DISPLAY="${DISPLAY:-:0}"

echo "== 1. 镜像 =="
docker image inspect "$IMG" >/dev/null 2>&1 || \
	docker build -f "$DOCKERFILE" -t "$IMG" "$ROOT/packaging" || exit 2

echo "== 2. 一次性密钥 =="
mkdir -p "$KEYDIR" 2>/dev/null || true
touch "$KEYDIR/.w" 2>/dev/null && rm -f "$KEYDIR/.w" \
	|| { echo "密钥目录不可写：$KEYDIR（docker 可能先以 root 建过它）；换 KEYDIR=... 指定一个可写目录"; exit 2; }
[ -f "$KEYDIR/id_ed25519" ] || ssh-keygen -q -t ed25519 -N '' -f "$KEYDIR/id_ed25519" \
	|| { echo "无法在 $KEYDIR 生成密钥（目录可能被别的用户占有），换个 KEYDIR 再试"; exit 2; }

echo "== 3. 启动容器 =="
docker rm -f "$CTR" >/dev/null 2>&1 || true
docker run -d --name "$CTR" -p 127.0.0.1:$HOSTPORT:2222 -v "$KEYDIR:/keys:ro" "$IMG" >/dev/null || exit 2
trap '[ -n "${RUN:-}" ] || docker rm -f "$CTR" >/dev/null 2>&1' EXIT
SSH_OK=0
for _ in $(seq 1 20); do
	ssh -o BatchMode=yes $SSH_OPTS -p $HOSTPORT tester@localhost true 2>/dev/null && { SSH_OK=1; break; }
	sleep 1
done
if [ "$SSH_OK" != 1 ]; then
	echo "  [失败] 无法以公钥登录容器（sshd 未就绪或公钥未挂载）——后续结论都不成立，先排查这一步"
	docker logs --tail 20 "$CTR" 2>&1 | sed 's/^/    /'
	exit 3
fi

# 兜底：旧镜像的 /etc/machine-id 可能是 0 字节，libdbus 会 abort。
# 新镜像在 setup.sh 里已修；这里保证复用旧镜像时也不会产生假失败。
docker exec "$CTR" bash -c '[ -s /etc/machine-id ] || { head -c 16 /dev/urandom | od -An -tx1 | tr -d " \n" > /etc/machine-id; chmod 644 /etc/machine-id; }' >/dev/null 2>&1 || true

echo "== 4. 转发链路 =="
ssh -o BatchMode=yes $SSH_OPTS -p $HOSTPORT tester@localhost '
	echo "发行版: $(cat /etc/centos-release)"; echo "glibc: $(ldd --version | head -1 | grep -oE "[0-9]+\.[0-9]+")"
	echo "DISPLAY=${DISPLAY:-<未设置>}"; echo "QT_IM_MODULE=${QT_IM_MODULE:-<未设置>}"; echo "用户: $(id -un) uid=$(id -u)"
	echo "xauth: $(command -v xauth || echo 缺)"; echo "会话总线: ${DBUS_SESSION_BUS_ADDRESS:-<无>}"
'

echo "== 5. 窗口能否穿过隧道（xterm 冒烟）=="
# 必须让 ssh 连接在整个观察窗口内保持存活：detached + nohup 的写法会让 sshd 随会话
# 结束销毁远端 xterm，从而出现"转发其实没问题却报看不到窗口"的假阴性（实测踩过）
ssh -o BatchMode=yes $SSH_OPTS -p $HOSTPORT tester@localhost 'xterm -title SVEDIT-XFWD-SMOKE -e sleep 8' >/dev/null 2>&1 &
SMOKE_PID=$!
sleep 3
if xdotool search --name "SVEDIT-XFWD-SMOKE" >/dev/null 2>&1; then
	echo "  [OK] 宿主的 X 上看到了容器里起的窗口 → X11 转发链路可用"
else
	echo "  [失败] 宿主 X 上没看到容器窗口 → 转发未生效，后续 GUI 结论不成立"
fi
import -window root /tmp/x11fwd-smoke.png 2>/dev/null && echo "  截图: /tmp/x11fwd-smoke.png"
kill $SMOKE_PID 2>/dev/null; wait $SMOKE_PID 2>/dev/null

if [ -n "${BUNDLE:-}" ]; then
	BUNDLE_ABS="$(cd "$ROOT/$BUNDLE" 2>/dev/null && pwd || true)"
	[ -n "$BUNDLE_ABS" ] || { echo "找不到包目录 $BUNDLE"; exit 2; }
	echo "== 6. 拷入产物并跑就绪检查 =="
	docker exec "$CTR" bash -c 'mkdir -p /home/tester/pkg && chown -R tester /home/tester/pkg'
	docker cp "$BUNDLE_ABS/." "$CTR:/home/tester/pkg/"
	ssh -o BatchMode=yes $SSH_OPTS -p $HOSTPORT tester@localhost 'cd ~/pkg && ls >/dev/null && ./check_target_ready.sh . ; echo "就绪检查退出码=$?"'
	echo "== 7. 启动入口在转发会话里的键盘路径判定 =="
	docker cp "$HERE/inside_launcher_test.sh" "$CTR:/tmp/launcher_test.sh"
	docker exec "$CTR" chown tester:tester /tmp/launcher_test.sh
	ssh -o BatchMode=yes $SSH_OPTS -p $HOSTPORT tester@localhost 'sh /tmp/launcher_test.sh ~/pkg'
fi

[ -n "$RUN" ] && ssh -o BatchMode=yes $SSH_OPTS -p $HOSTPORT tester@localhost "$RUN"
echo "== 容器仍在运行：$CTR =="
echo "手工进入： ssh -o BatchMode=yes $SSH_OPTS -p $HOSTPORT tester@localhost"
echo "清理：     docker rm -f $CTR"
