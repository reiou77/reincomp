# Images for building and testing bunker-window. tests/run.sh builds and uses them.
#   build: Ubuntu 24.04 with the GTK 3 and WebKitGTK 4.1 development files; the bundle is made here.
#   bare:  Ubuntu 24.04 with an X server and Mesa but neither GTK 3 nor WebKitGTK; the bundle must run here.
ARG OTHER=debian:trixie-slim
FROM ubuntu:24.04 AS build
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      gcc libc6-dev pkg-config libgtk-3-dev libwebkit2gtk-4.1-dev glib-networking libglib2.0-bin \
      gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-alsa \
      patchelf binutils file python3 ca-certificates \
      xvfb openbox xdotool x11-utils x11-xserver-utils imagemagick libgl1-mesa-dri libegl1 fonts-dejavu-core procps \
    && rm -rf /var/lib/apt/lists/*

FROM ubuntu:24.04 AS bare
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      python3 xvfb openbox xdotool x11-utils x11-xserver-utils imagemagick procps \
      libgl1 libegl1 libgl1-mesa-dri libgbm1 fonts-dejavu-core libasound2t64 libpulse0 \
    && rm -rf /var/lib/apt/lists/*

# Another distribution, for the report on what the bundle needs from its host.
FROM ${OTHER} AS other
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      python3 xvfb openbox xdotool x11-utils x11-xserver-utils imagemagick procps \
      libgl1 libegl1 libgl1-mesa-dri libgbm1 fonts-dejavu-core libasound2t64 libpulse0 \
    && rm -rf /var/lib/apt/lists/*

# A distribution of another family: its libraries are in /usr/lib64 and it has no apt.
FROM fedora:42 AS fedora
RUN dnf install -y python3 xorg-x11-server-Xvfb openbox xdotool xwininfo xprop ImageMagick procps-ng \
      mesa-libGL mesa-libEGL mesa-dri-drivers mesa-libgbm dejavu-sans-fonts alsa-lib pulseaudio-libs && dnf clean all
