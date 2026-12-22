# SaveBridge PS3 toolchain: built from the official ps3dev repos (the Docker Hub ps3dev/ps3dev image is a 2020 snapshot with GCC 7.2,
# too old for sbsync). Pinned to the revisions a first prototype built and tested: GCC 13.2.0, newlib 1.20.
FROM debian:12-slim
ENV PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
ENV PATH=${PATH}:${PS3DEV}/bin:${PS3DEV}/ppu/bin:${PS3DEV}/spu/bin
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get -y update && apt-get -y install --no-install-recommends \
    autoconf automake bison build-essential bzip2 ca-certificates flex git libelf-dev libgmp-dev \
    libncurses5-dev libssl-dev libtool-bin pkg-config python3 texinfo wget xz-utils zlib1g-dev patch \
    libmpfr-dev libmpc-dev cmake \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /build
RUN git clone https://github.com/ps3dev/ps3toolchain && git -C ps3toolchain checkout f671e11 && git -C ps3toolchain rev-parse HEAD > /build/ps3toolchain.rev
# PPU and SPU compilers and PSL1GHT (steps 1-8); the libraries are picked below.
RUN cd ps3toolchain && ./toolchain.sh 1 2 3 4 5 6 7 8
RUN git clone https://github.com/ps3dev/ps3libraries && git -C ps3libraries checkout de85d7d && git -C ps3libraries rev-parse HEAD > /build/ps3libraries.rev
# zlib (1), mbedTLS (18), json-c (24, replaced in ps3-libs.Dockerfile), libcurl (28), pthread-emb (32).
RUN cd ps3libraries && ./libraries.sh 1 18 24 28 32
