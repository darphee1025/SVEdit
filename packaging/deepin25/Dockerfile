ARG BASE_IMAGE=linuxdeepin/deepin:25@sha256:1f988aeed0675f2c594d253095dfda4e9f0242d2110f8a8618d9336695df66e1
FROM ${BASE_IMAGE}

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential \
        cmake \
        ninja-build \
        ccache \
        qt6-base-dev \
        qt6-base-dev-tools \
        qt6-qpa-plugins \
        libqt6test6 \
        patchelf \
        dpkg-dev \
        desktop-file-utils \
        fonts-dejavu-core \
        ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --create-home --uid 1000 --user-group svedit

COPY --chown=1000:1000 packaging/deepin25/build_app.sh /usr/local/src/build_app.sh
COPY --chown=1000:1000 packaging/deepin25/build_deb.sh /usr/local/src/build_deb.sh
COPY --chown=1000:1000 packaging/deepin25/verify_deb.sh /usr/local/src/verify_deb.sh
COPY --chown=1000:1000 packaging/deepin25/svedit.desktop /usr/local/src/svedit.desktop
RUN chmod 755 /usr/local/src/build_app.sh /usr/local/src/build_deb.sh /usr/local/src/verify_deb.sh

ENV HOME=/home/svedit
USER 1000:1000
WORKDIR /src/svedit
CMD ["/usr/local/src/build_app.sh"]
