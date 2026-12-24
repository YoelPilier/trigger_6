#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
if (( $# > 1 )) || { (( $# == 1 )) && [[ $1 != --live ]]; }; then
    echo "Uso: ./kernel-jpeg.sh [--live]" >&2
    echo "Sin argumentos solo verifica el módulo. --live inicia la prueba física." >&2
    exit 2
fi
cd "$(dirname "$0")"
out=$(nix build "path:$PWD#jpeg-module" --no-link --print-out-paths)
module="$out/lib/modules/$(uname -r)/extra/trigger6_jpeg.ko"
[[ -f $module && $(modinfo -F name "$module") == trigger6_jpeg ]] || {
    echo "El módulo experimental no corresponde al kernel en uso." >&2
    exit 1
}
if [[ ${1:-} != --live ]]; then
    echo "$module verificado. No se ha cambiado la pantalla."
    exit 0
fi
shopt -s nullglob
drivers=/sys/bus/usb/drivers
active=("$drivers"/trigger6_parallel/*:*/transfer_stats)
[[ ${#active[@]} == 1 ]] || { echo "Se necesita la 0.2.7 trigger6_parallel activa."; exit 1; }
read -r frames _ _ errors < "${active[0]}"
(( frames > 0 && errors == 0 )) || { echo "Recupera antes la 0.2.7 con ./recover.sh"; exit 1; }
if [[ -e /sys/module/trigger6_jpeg ]]; then
    echo "El módulo experimental ya está cargado. No se repetirá la prueba."
    exit 1
fi
sudo insmod "$module"
./recover.sh --jpeg
bound=("$drivers"/trigger6_jpeg/*:*/jpeg_trial)
[[ ${#bound[@]} == 1 ]]
path=${bound[0]%/*}
connectors=("$path"/drm/card*/card*-HDMI-A-*)
[[ ${#connectors[@]} == 1 ]]
name=${connectors[0]##*/}
output=${name#*-}
abort_trial() {
    echo "Prueba interrumpida. Vuelve a la 0.2.7 con ./recover.sh" >&2
    niri msg output "$output" off || true
    exit 1
}
read -r frames _ _ errors < "$path/transfer_stats"
(( frames >= 3 && errors == 0 )) || abort_trial
echo "Observa el LG. En 3 segundos se intentará mostrar un único cuadro de barras durante 2 segundos."
sleep 3
printf 'bars\n' | sudo tee "$path/jpeg_trial" >/dev/null || abort_trial
sleep 1
read -r after _ _ errors < "$path/transfer_stats"
(( after > frames && errors == 0 )) || abort_trial
echo "Se completaron los envíos USB de la prueba y del escritorio. Comprueba visualmente el LG."
python3 tools/monitor.py --seconds 3 --stop-on-error || abort_trial
