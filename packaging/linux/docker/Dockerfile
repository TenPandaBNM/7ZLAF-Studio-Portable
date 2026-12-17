# Headless Linux x86_64 builder for 7ZLAF Studio (Slint) — mirrors the
# ubuntu-24.04 CI jobs in .github/workflows/ci-build-self-test.yml and
# release-packages.yml so AppImage builds can be reproduced from Windows hosts.
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      build-essential gcc-14 g++-14 cmake ninja-build pkg-config python3 \
      libfontconfig1-dev libfreetype-dev libxkbcommon-dev libxkbcommon-x11-dev \
      libxcb-shape0-dev libxcb-xfixes0-dev libxcb-render0-dev libxcb1-dev libx11-dev \
      libasound2-dev libcurl4-openssl-dev liblzma-dev libgdk-pixbuf2.0-dev \
      appstream desktop-file-utils file curl xvfb xauth ca-certificates git \
    && rm -rf /var/lib/apt/lists/*
# Libraries winit/Slint dlopen at runtime (preinstalled on GitHub runners, absent from
# minimal images): needed for --self-test under Xvfb and for AppImage smoke runs.
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends \
      libx11-xcb1 libxcursor1 libxrandr2 libxi6 libxkbcommon-x11-0 \
      libegl1 libgl1 libgl1-mesa-dri libwayland-client0 libwayland-cursor0 libwayland-egl1 \
    && rm -rf /var/lib/apt/lists/*

RUN curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs \
      | sh -s -- -y --profile minimal --default-toolchain stable
ENV PATH=/root/.cargo/bin:$PATH

ARG APPIMAGETOOL_VERSION=1.9.1
ARG APPIMAGETOOL_SHA256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
RUN curl -fsSL --retry 3 -o /usr/local/bin/appimagetool \
      "https://github.com/AppImage/appimagetool/releases/download/${APPIMAGETOOL_VERSION}/appimagetool-x86_64.AppImage" \
    && echo "${APPIMAGETOOL_SHA256}  /usr/local/bin/appimagetool" | sha256sum -c - \
    && chmod +x /usr/local/bin/appimagetool

COPY build_in_container.sh /usr/local/bin/zlaf-build
RUN sed -i 's/\r$//' /usr/local/bin/zlaf-build && chmod +x /usr/local/bin/zlaf-build

ENV CC=gcc-14 CXX=g++-14 APPIMAGE_EXTRACT_AND_RUN=1
WORKDIR /work
CMD ["zlaf-build"]
