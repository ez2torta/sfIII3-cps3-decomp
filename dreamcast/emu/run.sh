#!/bin/sh
# run.sh <image> <seconds> : headless Flycast, serial log on stdout, screenshots in /shot
export HOME=/tmp/h XDG_RUNTIME_DIR=/tmp SDL_AUDIODRIVER=${AUDIO:-dummy} SDL_DISKAUDIOFILE=/shot/sound.raw LIBGL_ALWAYS_SOFTWARE=1 LD_LIBRARY_PATH=/opt/squashfs-root/usr/lib
mkdir -p $HOME/.config/flycast $HOME/.local/share/flycast
Xvfb :9 -screen 0 1280x960x24 >/dev/null 2>&1 & sleep 1
export DISPLAY=:9
cd /opt/squashfs-root/usr/bin
timeout $2 ./flycast -config config:Debug.SerialConsoleEnabled=yes -config config:Dreamcast.HLEBIOS=yes -config config:pvr.rend=0 -config config:rend.vsync=no -config audio:backend=$([ "$AUDIO" ] && echo sdl2 || echo null) "$1" > /shot/log.txt 2>&1 &
i=0; while [ $i -lt $2 ]; do sleep 5; i=$((i+5)); import -window root /shot/s$i.png 2>/dev/null; done
grep -aE 'PROTO|rror|xception|assert' /shot/log.txt | head -40; echo ---; tail -5 /shot/log.txt | cut -c1-300
