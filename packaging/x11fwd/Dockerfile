# ssh -X 测试台：真 CentOS 7.9 最小系统 + sshd，供宿主用 `ssh -X` 登进来验证
# X11 转发下的行为（键盘路径、启动入口、就绪检查、独立候选窗能否穿过隧道）。
#
# 它**不是**交付验收环境：容器里的包是我们装的，只能证明转发链路本身的行为；
# "标准安装基线 + 零补依赖"必须在真实目标机上做（AT-17）。
#
# 构建上下文必须是 packaging/，入口脚本见 x11fwd/run.sh：
#   bash packaging/x11fwd/run.sh
FROM centos:7

COPY x11fwd/setup.sh /tmp/setup.sh
RUN bash /tmp/setup.sh && rm -f /tmp/setup.sh

# 公钥运行时挂载到 /keys/id_ed25519.pub，私钥不进镜像也不进容器
COPY x11fwd/entrypoint.sh /usr/local/bin/entrypoint.sh
RUN chmod +x /usr/local/bin/entrypoint.sh
EXPOSE 2222
ENTRYPOINT ["/usr/local/bin/entrypoint.sh"]
