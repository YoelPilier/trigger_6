#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# > 1 )) || [[ $# == 1 && $1 != --live ]]; then
    echo "Uso: ./cursor.sh [--live]" >&2
    exit 2
fi
drv=$(nix build "path:$PWD#cursor-module" --no-link --print-out-paths)
module="$drv/lib/modules/$(uname -r)/extra/trigger6_cursor.ko"
[[ -f $module && $(modinfo -F name "$module") == trigger6_cursor ]] || {
    echo "No coincide el kernel." >&2
    exit 1
}
echo "Cursor 0.2.13 verificado para $(uname -r)"
if (( $# == 0 )); then exit 0; fi
shopt -s nullglob
drivers=/sys/bus/usb/drivers
active=("$drivers"/trigger6*/*:*/transfer_stats)
[[ ${#active[@]} == 1 && -d $drivers/trigger6_parallel ]] || {
    echo "Se requiere un adaptador y la versión de recuperación 0.2.7."; exit 1;
}
measure() {
    local path=$1
    read -r -p "Pulsa Intro y mueve el ratón sobre el fondo del LG durante 10 s, sin abrir ventanas. "
    if [[ -f $path/cursor_stats ]]; then
        read -r u m h e < "$path/cursor_stats"
    fi
    python3 tools/power.py --seconds 10
    if [[ -f $path/cursor_stats ]]; then
        read -r a b c d < "$path/cursor_stats"
        echo "Cursor: $((a-u)) cargas, $((b-m)) posiciones, $((c-h)) ocultaciones, $((d-e)) errores."
        if (( d > e || b == m )); then
            echo "No se confirmó el uso normal del plano de cursor. Para volver usa ./recover.sh."
        fi
    fi
}
sudo -v
if [[ ! -d /sys/module/trigger6_cursor ]]; then
    sudo insmod "$module"
elif [[ $(cat /sys/module/trigger6_cursor/srcversion 2>/dev/null || true) != "$(modinfo -F srcversion "$module")" ]]; then
    echo "Hay otra compilación de trigger6_cursor cargada." >&2
    exit 1
fi
if [[ ${active[0]} != "$drivers"/trigger6_cursor/* ]]; then
    echo "Medición inicial. Pausa el vídeo y deja visible el fondo."
    measure "${active[0]%/*}"
    ./recover.sh --cursor
fi
stats=("$drivers"/trigger6_cursor/*:*/cursor_stats)
[[ ${#stats[@]} == 1 ]]
echo "Medición con el plano DRM disponible."
measure "${stats[0]%/*}"
