# The PS5 build image: clang 18 and ps5-payload-dev's SDK (GPL-3 or later), pinned by version and SHA-256.
FROM debian:trixie-slim
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
        ca-certificates curl unzip git make cmake python3 pkg-config clang-18 lld-18 llvm-18 >/dev/null \
    && rm -rf /var/lib/apt/lists/*
ARG SDK_VERSION=v0.50
ARG SDK_SHA256=2993a69e52fea04a32bf1753318fc60b3f918ab635bdf946870e7d1849557bb2
RUN curl -fsSL -o /tmp/sdk.zip "https://github.com/ps5-payload-dev/sdk/releases/download/${SDK_VERSION}/ps5-payload-sdk.zip" \
    && echo "${SDK_SHA256}  /tmp/sdk.zip" | sha256sum -c - \
    && unzip -q /tmp/sdk.zip -d /opt && rm /tmp/sdk.zip
ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
