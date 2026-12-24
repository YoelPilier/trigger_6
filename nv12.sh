#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# > 1 )) || [[ $# == 1 && $1 != --live && $1 != --back ]]; then
    echo "Uso: ./nv12.sh [--live|--back]" >&2
    exit 2
fi
shopt -s nullglob
drivers=/sys/bus/usb/drivers
back() {
    sudo -v
    local active=("$drivers"/trigger6/*:*/transfer_stats)
    if (( ${#active[@]} != 1 )); then
        ./recover.sh --system
    fi
    echo "Controlador de NixOS seleccionado."
}
if [[ ${1:-} == --back ]]; then back; exit 0; fi
drv=$(nix build "path:$PWD#nv12-module" --no-link --print-out-paths)
module="$drv/lib/modules/$(uname -r)/extra/trigger6_nvack.ko"
[[ -f $module && $(modinfo -F name "$module") == trigger6_nvack ]] || {
    echo "El módulo no coincide con el kernel activo." >&2; exit 1;
}
echo "trigger6_nvack 0.2.17.1 verificado para $(uname -r)"
if (( $# == 0 )); then exit 0; fi
active=("$drivers"/trigger6*/*:*/transfer_stats)
[[ ${#active[@]} == 1 && -d $drivers/trigger6 ]] || {
    echo "Se necesita un solo adaptador y el controlador de NixOS."; exit 1;
}
case "${active[0]}" in
    "$drivers"/trigger6/*|"$drivers"/trigger6_nvack/*) ;;
    *) echo "Otro controlador está usando el adaptador."; exit 1 ;;
esac
read -r frames _ _ errors < "${active[0]}"
(( frames > 0 && errors == 0 )) || { echo "Revisa el estado del monitor USB."; exit 1; }
sudo -v
if [[ ! -d /sys/module/trigger6_nvack ]]; then
    sudo insmod "$module"
elif [[ $(cat /sys/module/trigger6_nvack/srcversion 2>/dev/null || true) != "$(modinfo -F srcversion "$module")" ]]; then
    echo "Hay otra compilación de prueba cargada. Se conserva la salida actual."; exit 1
fi
echo "Para recuperar el módulo de NixOS si se interrumpe la prueba: ./nv12.sh --back"
if [[ ${active[0]} != "$drivers"/trigger6_nvack/* ]]; then
    ./recover.sh --nv12
fi
stats=("$drivers"/trigger6_nvack/*:*/jpeg_steps)
[[ ${#stats[@]} == 1 ]] || exit 1
path=${stats[0]%/*}
echo "Observa el LG. En 3 segundos: colores, grises, colores invertidos y colores con franja blanca horizontal."
sudo -v
sleep 3
rc=0
printf 'bars\n' | sudo -n tee "$path/jpeg_trial" >/dev/null || rc=$?
read -r sent replies restored < "$path/jpeg_steps"
echo "NV12: $sent/4 enviados, $replies/4 respuestas, $restored restauración BGR24."
if (( sent != 4 || replies != 4 || restored != 1 )); then rc=1; fi
python3 tools/monitor.py --seconds 3 --stop-on-error || rc=1
echo "Volviendo al controlador de NixOS. Sigue los avisos de reconexión."
back
exit "$rc"
