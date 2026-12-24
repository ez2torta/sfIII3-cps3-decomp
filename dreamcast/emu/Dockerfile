FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends xvfb xauth libgl1 libgl1-mesa-dri libglx-mesa0 libegl1 libgles2 libx11-6 libxi6 libxext6 libxcursor1 libxrandr2 libxss1 libasound2t64 libpulse0 libudev1 libcurl4t64 libgomp1 libao4 liblua5.3-0 libminiupnpc18 zlib1g libzip5 libvulkan1 imagemagick x11-utils libgpg-error0 && rm -rf /var/lib/apt/lists/*
# flycast.AppImage: flycast-x86_64-2.7.AppImage from github.com/flyinghead/flycast/releases
COPY flycast.AppImage /opt/f.AppImage
RUN cd /opt && ./f.AppImage --appimage-extract >/dev/null && rm f.AppImage && ls squashfs-root squashfs-root/usr/bin
RUN ldd /opt/squashfs-root/usr/bin/flycast | grep 'not found' || true
