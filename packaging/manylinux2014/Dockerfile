# manylinux2014 = CentOS 7 底层（glibc 2.17）+ devtoolset 新编译器，正是本项目 CentOS 7.9 基线需要的构建环境。
# 构建分两步：先在容器里编出 Qt 5.15（这一步很慢，做成镜像层缓存），再编应用并打包。
#
# 构建上下文必须是仓库根目录：
#   docker build -f packaging/manylinux2014/Dockerfile \
#     --build-arg QT_VERSION=5.15.2 \
#     --build-arg QT_SHA256=<官方 sha256> \
#     -t svedit-baseline-c7 .
#
# QT_SHA256 故意没有默认值：未校验来源的源码不参与构建，避免“能跑但来路不明”的产物。

ARG BASE_IMAGE=quay.io/pypa/manylinux2014_x86_64:latest
FROM ${BASE_IMAGE}

ARG QT_VERSION=5.15.2
ARG QT_SHA256=""
ARG QT_URL_BASE=https://download.qt.io/archive/qt/5.15
ARG QT_PREFIX=/opt/qt5

ENV QT_VERSION=${QT_VERSION}
ENV QT_SHA256=${QT_SHA256}
ENV QT_URL_BASE=${QT_URL_BASE}
ENV QT_PREFIX=${QT_PREFIX}

COPY packaging/manylinux2014/build_qt5.sh /usr/local/src/build_qt5.sh
COPY packaging/manylinux2014/fix_centos7_repos.sh /usr/local/src/fix_centos7_repos.sh
RUN chmod +x /usr/local/src/build_qt5.sh /usr/local/src/fix_centos7_repos.sh \
    && /usr/local/src/build_qt5.sh

COPY packaging/manylinux2014/build_app.sh /usr/local/src/build_app.sh
RUN chmod +x /usr/local/src/build_app.sh

# 应用源码通过运行期挂载提供，避免每次改代码都要重建镜像层
CMD ["/usr/local/src/build_app.sh"]
