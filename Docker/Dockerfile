# Build from the repository root.
ARG CEF_RUNTIME_PACKAGES="util-linux libnss3 libatk1.0-0 libatk-bridge2.0-0 libx11-6 libxcomposite1 libxdamage1 libxext6 libxfixes3 libxrandr2 libgbm1 libasound2 libglib2.0-0 libcups2 libdrm2 libxkbcommon0 libpango-1.0-0 libcairo2 libdbus-1-3"
FROM node:22-bookworm-slim AS builder
ARG CEF_RUNTIME_PACKAGES
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake ninja-build git curl zip unzip tar pkg-config ca-certificates python3 linux-libc-dev autoconf automake libtool patch libx11-dev ${CEF_RUNTIME_PACKAGES} \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
ENV VCPKG_ROOT=/opt/vcpkg
# Use the same immutable revision as the manifest's baseline.
RUN baseline="$(node -p "require('./vcpkg.json')['builtin-baseline']")" && \
    test -n "$baseline" && test "$baseline" != undefined && \
    git clone https://github.com/microsoft/vcpkg.git "$VCPKG_ROOT" && \
    git -C "$VCPKG_ROOT" checkout "$baseline" && \
    "$VCPKG_ROOT/bootstrap-vcpkg.sh" -disableMetrics
RUN cmake --preset release && cmake --build --preset release && \
    cmake --install build/release --prefix /opt/scriptorium

FROM debian:bookworm-slim AS runtime
ARG CEF_RUNTIME_PACKAGES
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates libstdc++6 ${CEF_RUNTIME_PACKAGES} \
    && rm -rf /var/lib/apt/lists/* \
    && groupadd --system --gid 10001 scriptorium && useradd --system --uid 10001 --gid scriptorium --home-dir /opt/scriptorium scriptorium \
    && mkdir -m 0750 -p /Config /Library /Cache \
    && chown -R scriptorium:scriptorium /Config /Library /Cache
COPY --from=builder /opt/scriptorium /opt/scriptorium
WORKDIR /tmp
EXPOSE 8787
USER scriptorium
ENTRYPOINT ["/opt/scriptorium/bin/scriptorium"]
