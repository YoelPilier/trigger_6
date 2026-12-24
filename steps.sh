#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# > 1 )) || [[ $# == 1 && $1 != --live ]]; then
    echo 'Uso: ./steps.sh [--live]' >&2
    exit 2
fi
out=$(nix build "path:$PWD#steps-module" --no-link --print-out-paths)
module="$out/lib/modules/$(uname -r)/extra/trigger6_steps.ko"
[[ -f $module && $(modinfo -F name "$module") == trigger6_steps ]] || {
    echo "No coincide el kernel." >&2
    exit 1
}
echo "Módulo de prueba verificado: $module"
if (( $# == 0 )); then exit 0; fi
shopt -s nullglob
drivers=/sys/bus/usb/drivers
stats=("$drivers"/trigger6*/*:*/transfer_stats)
[[ ${#stats[@]} == 1 && ${stats[0]} == "$drivers"/trigger6_parallel/* ]] || {
    echo "Se necesita la versión de referencia trigger6_parallel." >&2
    exit 1
}
read -r frames _ _ errors < "${stats[0]}"
(( frames > 0 && errors == 0 )) || { echo "Ejecuta ./recover.sh primero."; exit 1; }
if [[ -d /sys/module/trigger6_steps ]]; then
    echo "El módulo de prueba ya está cargado. No se repetirá la prueba." >&2
    exit 1
fi
sudo insmod "$module"
./recover.sh --steps
bound=("$drivers"/trigger6_steps/*:*/jpeg_steps)
[[ ${#bound[@]} == 1 ]]
path=${bound[0]%/*}
read -r frames _ _ errors < "$path/transfer_stats"
(( frames >= 3 && errors == 0 )) || exit 1
echo "Observa el LG. En 3 segundos: barras, barras invertidas y textura con barras arriba."
sleep 3
rc=0
printf 'bars\n' | sudo tee "$path/jpeg_trial" >/dev/null || rc=$?
read -r sent replies restored < "$path/jpeg_steps"
echo "Imágenes enviadas: $sent/3. Respuestas del chip: $replies/3. Reenvío BGR24: $restored."
sleep 1
read -r after _ _ errors < "$path/transfer_stats"
if (( errors > 0 || restored != 1 || after <= frames )) ||
   ! python3 tools/monitor.py --seconds 3 --stop-on-error; then
    connectors=("$path"/drm/card*/card*-HDMI-A-*)
    if (( ${#connectors[@]} == 1 && errors > 0 )); then
        name=${connectors[0]##*/}
        niri msg output "${name#*-}" off || true
    fi
    echo "No se confirmó la recuperación. Ejecuta ./recover.sh" >&2
    exit 1
fi
echo "Comprueba que vuelve el movimiento. Si se ve mal, ejecuta ./recover.sh."
exit "$rc"
