#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# > 1 )) || [[ $# == 1 && $1 != --live ]]; then
    echo "Uso: ./rgb32.sh [--live]" >&2
    exit 2
fi
drv=$(nix build "path:$PWD#rgb32-module" --no-link --print-out-paths)
module="$drv/lib/modules/$(uname -r)/extra/trigger6_rgb32.ko"
[[ -f $module && $(modinfo -F name "$module") == trigger6_rgb32 ]] || exit 1
echo "RGB32 0.2.14 verificada para $(uname -r)"
if (( $# == 0 )); then exit 0; fi
shopt -s nullglob
drivers=/sys/bus/usb/drivers
active=("$drivers"/trigger6*/*:*/transfer_stats)
[[ ${#active[@]} == 1 && -d $drivers/trigger6_parallel ]] || {
    echo "Se requiere un adaptador y la versión de recuperación 0.2.7."; exit 1;
}
sudo -v
if [[ ! -d /sys/module/trigger6_rgb32 ]]; then
    sudo insmod "$module"
elif [[ $(cat /sys/module/trigger6_rgb32/srcversion 2>/dev/null || true) != "$(modinfo -F srcversion "$module")" ]]; then
    echo "Ya está cargada otra compilación de trigger6_rgb32." >&2
    exit 1
fi
param=/sys/module/trigger6_rgb32/parameters/rgb32
set_mode() { printf '%s\n' "$1" | sudo -n tee "$param" >/dev/null; }
set_mode N
if [[ ${active[0]} != "$drivers"/trigger6_rgb32/* ]]; then
    ./recover.sh --rgb32
fi
stats=("$drivers"/trigger6_rgb32/*:*/rgb32_stats)
[[ ${#stats[@]} == 1 ]] || exit 1
path=${stats[0]%/*}
wait_mode() {
    local cpp direct swapped frames partial bytes errors
    for ((i=0; i<50; i++)); do
        read -r cpp direct swapped < "$path/rgb32_stats"
        read -r frames partial bytes errors < "$path/transfer_stats"
        if (( errors )); then
            echo "Error USB. Si la imagen falla, usa ./recover.sh." >&2
            return 1
        fi
        if (( cpp == $1 )); then return 0; fi
        sleep 0.1
    done
    echo "No se confirmó el formato solicitado. Comprueba 1920x1080 y que haya movimiento." >&2
    return 1
}
measure() {
    local u p w c t f px wt ct total cpp direct swapped a b
    read -r u p w c t < "$path/update_stats"
    read -r cpp direct swapped < "$path/rgb32_stats"
    python3 tools/power.py --seconds 10
    read -r f px wt ct total < "$path/update_stats"
    read -r cpp a b < "$path/rgb32_stats"
    if (( f <= u )); then echo "Sin envíos. Usa ./recover.sh si se bloqueó."; return 1; fi
    python3 - "$((f-u))" "$((px-p))" "$((wt-w))" "$((ct-c))" <<'PY'
import sys
n, pixels, wait, copy = map(int, sys.argv[1:])
print(f"{pixels/n/1000:.1f} kpx/cuadro | espera USB {wait/n/1e6:.2f} ms | preparación {copy/n/1e6:.2f} ms")
PY
    if (( cpp == 4 )); then
        echo "RGB32: $((a-direct)) copias directas y $((b-swapped)) con intercambio de canales."
        (( a + b > direct + swapped )) || return 1
    fi
}
echo "Comprueba el cursor entrando y saliendo varias veces del LG en BGR24."
read -r -p "Reproduce vídeo en el LG a 1080p y pulsa Intro. Ctrl+C cancela. "
sudo -v
wait_mode 3
echo "BGR24"
measure
wait_mode 3
echo "RGB32 durante 10 segundos. Observa los colores y el movimiento."
trap 'set_mode N || echo "No se pudo restaurar BGR24. Usa ./recover.sh."' EXIT
trap 'exit 130' INT TERM HUP
set_mode Y
wait_mode 4
sleep 0.5
measure
set_mode N
trap - EXIT INT TERM HUP
wait_mode 3
echo "BGR24 seleccionado. Si el monitor falla, usa ./recover.sh."
python3 tools/monitor.py --seconds 3 --stop-on-error
