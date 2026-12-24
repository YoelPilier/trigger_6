#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# > 1 )) || [[ $# == 1 && $1 != --live ]]; then
    echo "Uso: ./play30.sh [--live]" >&2
    exit 2
fi
out=$(nix build "path:$PWD#stream" --no-link --print-out-paths)
drv=$(nix build "path:$PWD#stream-module" --no-link --print-out-paths)
module="$drv/lib/modules/$(uname -r)/extra/trigger6_plane30.ko"
[[ -f $module && $(modinfo -F name "$module") == trigger6_plane30 ]] || {
    echo "No coincide el kernel." >&2
    exit 1
}
echo "0.2.12 verificada para $(uname -r)"
if (( $# == 0 )); then exec "$out/bin/trigger6-stream"; fi
shopt -s nullglob
drivers=/sys/bus/usb/drivers
active=("$drivers"/trigger6*/*:*/transfer_stats)
[[ ${#active[@]} == 1 && -d $drivers/trigger6_parallel ]] || {
    echo "Se requiere un adaptador y el módulo de recuperación 0.2.7."; exit 1;
}
read -r frames _ _ errors < "${active[0]}"
(( frames > 0 && errors == 0 )) || { echo "Ejecuta ./recover.sh primero."; exit 1; }
sudo -v
if [[ ! -d /sys/module/trigger6_plane30 ]]; then
    sudo insmod "$module"
elif [[ $(cat /sys/module/trigger6_plane30/srcversion 2>/dev/null || true) != "$(modinfo -F srcversion "$module")" ]]; then
    echo "Hay otra compilación de plane30 cargada. No se cambiará la salida." >&2
    exit 1
fi
if [[ ${active[0]} != "$drivers"/trigger6_plane30/* ]]; then
    ./recover.sh --plane30
fi
stats=("$drivers"/trigger6_plane30/*:*/jpeg_stats)
[[ ${#stats[@]} == 1 && -c /dev/trigger6-plane30 ]] || {
    echo "No se encontró el dispositivo plane30. Ejecuta ./recover.sh si falla la imagen."; exit 1;
}
path=${stats[0]%/*}
check_errors() {
    local frames errors name
    read -r frames _ _ errors < "$path/transfer_stats"
    if (( errors > 0 || frames < 3 )); then
        local connectors=("$path"/drm/card*/card*-HDMI-A-*)
        if (( ${#connectors[@]} == 1 && errors > 0 )); then
            name=${connectors[0]##*/}
            niri msg output "${name#*-}" off || true
        fi
        echo "Falló el transporte USB. Ejecuta ./recover.sh" >&2
        exit 1
    fi
}
check_errors
read -r -p "Reproduce el vídeo en el LG y pulsa Intro. 10 s BGR24 y 12 s JPEG a un máximo de 30 envíos/s. "
sudo -v
echo "BGR24"
python3 tools/power.py --seconds 10
check_errors
read -r sent replies raw < "$path/jpeg_stats"
read -r bulk wait_ns lock_ns < "$path/jpeg_times"
rc=0
python3 tools/stream_measure.py "$out/bin/trigger6-stream" || rc=$?
read -r a b c < "$path/jpeg_stats"
read -r end_bulk end_wait end_lock < "$path/jpeg_times"
if (( b > replies )); then
    python3 - "$((b-replies))" "$((end_bulk-bulk))" "$((end_wait-wait_ns))" "$((end_lock-lock_ns))" <<'TIMES'
import sys
n, bulk, wait, lock = map(int, sys.argv[1:])
ms = n * 1e6
print(f"Promedios JPEG: envío {bulk/ms:.2f} ms | espera de respuesta {wait/ms:.2f} ms | "
      f"espera de bloqueo tras respuesta {lock/ms:.2f} ms")
TIMES
fi
echo "JPEG enviados: $((a-sent)), respuestas: $((b-replies)), restauraciones BGR24: $((c-raw))"
check_errors
echo "Midiendo el retorno al escritorio..."
python3 tools/monitor.py --seconds 3 --stop-on-error || check_errors
check_errors
if (( rc || a <= sent || a-sent != b-replies || c-raw != 1 )); then
    echo "Prueba incompleta. Si no se recupera la imagen usa ./recover.sh" >&2
    exit 1
fi
echo "Comprueba que la imagen y la fluidez volvieron a la normalidad. Si no, usa ./recover.sh"
