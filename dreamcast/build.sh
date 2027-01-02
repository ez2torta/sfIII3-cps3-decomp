#!/bin/sh
# Builds the Dreamcast discs with Docker; nothing else is needed on the computer. ./build.sh ayuda
set -eu

usage() {
    cat <<'U'
Uso: dreamcast/build.sh [qué]

  normal        el disco para jugar (por defecto)
  medidor       con el medidor de rendimiento en pantalla
  diagnostico   comprueba sus propias copias y muestra contadores
  todos         los tres
  pc            el juego en PC, sin pantalla, para las comprobaciones
  probar        compila lo anterior y corre todas las comprobaciones cortas (un minuto, más compilar)
  probar todo   también las largas: los 21 escenarios y finales, peleas pesadas y juegos completos
  revisar       solo revisa las ROMs y Docker
  limpiar       borra lo compilado (deja los discos ya armados)

Los discos quedan en build/dreamcast/discos/sf3-<qué>.cdi (y .elf).
Variables: IMAGE (imagen de KallistiOS), J (tareas en paralelo).
U
}

ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMAGE=${IMAGE:-kallistios/dc-kos-toolchain:15.1.0-dev-amd64}
PC_IMAGE=${PC_IMAGE:-sf3-pc}
J=${J:-$(nproc 2>/dev/null || echo 4)}
what=${1:-normal}

# ---- what runs inside the containers

# make, with its output in a log that is shown only if it fails
logged() {
    if ! make "$@" > "$log" 2>&1; then
        grep -E 'rror|\*\*\*' "$log" | head -30
        echo "FALLÓ. El registro completo: build/dreamcast/build.log"
        exit 1
    fi
}

if [ "$what" = inner-dc ]; then
    out=${OUT:-/repo/build/dreamcast}      # web/hacer.py gives others, and ROMS
    export OUT="$out"
    log=$out/build.log
    mkdir -p "$out/discos"
    cd /repo/dreamcast/game
    logged -s HOST=dc prep
    shift
    for v in "$@"; do
        case $v in
            normal) flags= ;;
            medidor) flags=PERF=1 ;;
            diagnostico) flags=DIAG=1 ;;
        esac
        echo "== disco $v"
        rm -f "$out/obj-dc/plat/dc.o"      # the only file that the variants change
        logged -s -j"$J" HOST=dc cdi $flags
        cp "$out/game-dc.cdi" "$out/discos/sf3-$v.cdi"
        cp "$out/game-dc" "$out/discos/sf3-$v.elf"
    done
    rm -f "$out/obj-dc/plat/dc.o"          # a plain make afterwards must not keep a variant
    exit 0
fi

if [ "$what" = inner-pc ] || [ "$what" = inner-probar ]; then
    log=/repo/build/dreamcast/build.log
    mkdir -p /repo/build/dreamcast
    cd /repo/dreamcast/game
    [ "$what" = inner-pc ] && hosts=le || hosts="le be san"
    for h in $hosts; do
        echo "== compilando $h"
        logged -s HOST="$h" prep
        logged -s -j"$J" HOST="$h"
    done
    [ "$what" = inner-pc ] && exit 0
    shift
    exec python3 -B ../tools/probar.py "$@"
fi

# ---- on the computer

check() {
    command -v docker >/dev/null || { echo "Falta Docker."; exit 1; }
    missing=0
    for z in sfiii3 sfiii3nr1; do
        [ -f "$ROOT/rom/$z.zip" ] || { echo "Falta rom/$z.zip"; missing=1; }
    done
    [ "$missing" = 0 ] || exit 1
    [ -f "$ROOT/rom/sfiii2.zip" ] || echo "Sin rom/sfiii2.zip: no habrá escenarios ni música de 2nd Impact."
    [ -f "$ROOT/rom/sfiii.zip" ] || echo "Sin rom/sfiii.zip: no habrá escenarios de New Generation."
}

run() {
    docker run --rm --network none -e J="$J" -v "$ROOT:/repo" "$@"
}

# the image of the PC bench, made the first time (needs the network)
pc_image() {
    docker image inspect "$PC_IMAGE" >/dev/null 2>&1 || docker build -t "$PC_IMAGE" - < "$ROOT/dreamcast/tools/Dockerfile.pc"
}

case $what in
    normal | medidor | diagnostico | todos)
        check
        [ "$what" = todos ] && list="normal diagnostico medidor" || list=$what
        # shellcheck disable=SC2086
        run "$IMAGE" sh /repo/dreamcast/build.sh inner-dc $list
        echo
        ls -l "$ROOT"/build/dreamcast/discos/*.cdi
        ;;
    pc)
        check
        pc_image
        run "$PC_IMAGE" sh /repo/dreamcast/build.sh inner-pc
        echo "Listo: build/dreamcast/game-le"
        ;;
    probar)
        check
        pc_image
        shift
        run "$PC_IMAGE" sh /repo/dreamcast/build.sh inner-probar "$@"
        ;;
    revisar)
        check
        echo "Todo en orden."
        ;;
    limpiar)
        # by name: other things may live in build/dreamcast. Through Docker, as the files are root's
        run "$IMAGE" sh -c 'cd /repo/build/dreamcast 2>/dev/null || exit 0
            rm -rf obj-dc obj-le obj-be obj-san gen-dc gen-le gen-be gen-san disc pruebas
            rm -f game-dc game-dc.* game-le game-be game-san gfx.bin gfxsums.bin packed.h extra.h extra_samples.h extra_sets.txt \
                snd-le.bin snd-be.bin cg-le.bin cg-be.bin cgchar-le.bin cgchar-be.bin cgall-dc.bin cgall-le.bin cgall-san.bin build.log'
        echo "Limpio."
        ;;
    ayuda | -h | --help)
        usage
        ;;
    *)
        usage
        exit 1
        ;;
esac
