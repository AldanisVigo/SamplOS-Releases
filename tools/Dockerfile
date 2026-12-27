FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ make git ca-certificates pkg-config python3 patch \
    curl xz-utils libssl-dev libasound2-dev libsystemd-dev dbus libdrm-dev libfreetype6-dev libfontconfig1-dev \
    fonts-liberation libmp3lame-dev \
    && rm -rf /var/lib/apt/lists/*
COPY build_plugin_curl.sh /tmp/build_plugin_curl.sh
RUN curl --fail --location --silent --show-error https://curl.se/download/curl-8.24.0.tar.xz -o /tmp/curl-8.24.0.tar.xz \
    && echo "fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174  /tmp/curl-8.24.0.tar.xz" | sha256sum -c \
    && sh /tmp/build_plugin_curl.sh /opt/samplos-curl /tmp/curl-8.24.0.tar.xz \
    && rm /tmp/build_plugin_curl.sh /tmp/curl-8.24.0.tar.xz
ENV SAMPLOS_CURL_PREFIX=/opt/samplos-curl
WORKDIR /work
