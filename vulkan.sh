#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# > 1 )) || [[ $# == 1 && $1 != --live && $1 != --live60 && $1 != --adaptive && $1 != --back ]]; then
    echo "Uso: ./vulkan.sh [--live|--live60|--adaptive|--back]" >&2
    exit 2
fi
shopt -s nullglob
drivers=/sys/bus/usb/drivers
system_ready() {
    local active=("$drivers"/trigger6/*:*/transfer_stats)
    local frames errors iface monitors
    (( ${#active[@]} == 1 )) || return 1
    iface=${active[0]%/*}
    monitors=("$iface"/drm/card*/card*-HDMI-A-*/enabled)
    read -r frames _ _ errors < "${active[0]}" || return 1
    (( frames > 0 && errors == 0 && ${#monitors[@]} == 1 )) &&
        [[ $(<"${monitors[0]}") == enabled ]]
}
back() {
    if ! system_ready; then
        sudo -v || return 1
        ./recover.sh --system || return 1
        system_ready || return 1
    fi
    echo "Controlador de NixOS activo sin errores USB."
}
if [[ ${1:-} == --back ]]; then back; exit 0; fi
out=$(nix build "path:$PWD#vulkan" --no-link --print-out-paths)
if ! "$out/bin/trigger6-vulkan" --bench; then
    echo "Se conserva BGR24. No se ha cambiado el controlador."
    exit 1
fi
drv=$(nix build "path:$PWD#vk-module" --no-link --print-out-paths)
module="$drv/lib/modules/$(uname -r)/extra/trigger6_adaptive.ko"
[[ -f $module && $(modinfo -F name "$module") == trigger6_adaptive ]] || {
    echo "El módulo no coincide con el kernel activo." >&2; exit 1;
}
echo "trigger6_adaptive 0.2.22 verificado para $(uname -r)"
if (( $# == 0 )); then exit 0; fi
if [[ -e /dev/trigger6nv12 ]]; then
    echo "Está instalada la variante de NixOS con Vulkan. Se conserva el controlador actual."
    exit 1
fi
active=("$drivers"/trigger6*/*:*/transfer_stats)
[[ ${#active[@]} == 1 && -d $drivers/trigger6 ]] || {
    echo "Se necesita un solo adaptador y el controlador de NixOS."; exit 1;
}
case "${active[0]}" in
    "$drivers"/trigger6/*|"$drivers"/trigger6_adaptive/*) ;;
    *) echo "Otro controlador está usando el adaptador."; exit 1 ;;
esac
read -r frames _ _ errors < "${active[0]}"
(( frames > 0 && errors == 0 )) || { echo "Revisa el estado del monitor USB."; exit 1; }
sudo -v
if [[ ! -d /sys/module/trigger6_adaptive ]]; then
    sudo insmod "$module"
elif [[ $(cat /sys/module/trigger6_adaptive/srcversion 2>/dev/null || true) != "$(modinfo -F srcversion "$module")" ]]; then
    echo "Hay otra compilación de prueba cargada. Se conserva la salida actual."; exit 1
fi
echo "Para recuperar el módulo de NixOS si se interrumpe la prueba: ./vulkan.sh --back"
# recover.sh may disable the failed output and exit before Vulkan starts.
# Restore only after entering the trial, never from a dry run or --back.
finish_trial() {
    local status=$?
    trap - EXIT
    echo "Volviendo al controlador de NixOS. Sigue los avisos de reconexión."
    if ! back; then
        echo "No se pudo confirmar la recuperación. Ejecuta ./vulkan.sh --back." >&2
        exit 1
    fi
    exit "$status"
}
trap finish_trial EXIT
trap 'trap - EXIT; echo "Prueba cancelada. Para recuperar NixOS usa ./vulkan.sh --back." >&2; exit 130' INT TERM HUP
if [[ ${active[0]} != "$drivers"/trigger6_adaptive/* ]]; then
    ./recover.sh --vk
fi
stats=("$drivers"/trigger6_adaptive/*:*/jpeg_stats)
if (( ${#stats[@]} != 1 )) || [[ ! -c /dev/trigger6-adaptive ]]; then
    echo "No se encontró el dispositivo de prueba." >&2
    exit 1
fi
rc=0
if [[ $1 == --adaptive ]]; then
    read -rp "Reproduce vídeo 1080p60 en el LG y pulsa Intro. Sigue los avisos de pausa y reanudación durante 42 s. "
    sudo -v
    python3 tools/vk_run.py "$out" "${stats[0]}" adaptive || rc=$?
elif [[ $1 == --live60 ]]; then
    read -rp "Reproduce un vídeo de 60 fps en el LG a 1080p y pulsa Intro. Mantén la misma carga 30 s. "
    sudo -v
    for fps in 30 60; do
        echo "Vulkan NV12 hasta $fps envíos/s"
        python3 tools/vk_run.py "$out" "${stats[0]}" "$fps" || { rc=$?; break; }
        if (( fps == 30 )); then sleep 1; fi
    done
else
    read -rp "Reproduce vídeo en el LG a 1080p y pulsa Intro. Mantén la misma carga 25 s. "
    sudo -v
    echo "BGR24"
    python3 tools/power.py --seconds 10 && python3 tools/vk_run.py "$out" "${stats[0]}" || rc=$?
fi
python3 tools/monitor.py --seconds 3 --stop-on-error || rc=1
exit "$rc"
