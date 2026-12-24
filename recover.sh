#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
target=trigger6_parallel
fallback=trigger6_parallel
if [[ ${1:-} == --nv12 || ${1:-} == --vk || ${1:-} == --system ]]; then
    fallback=trigger6
    target=trigger6
    [[ ${1:-} != --nv12 ]] || target=trigger6_nvack
    [[ ${1:-} != --vk ]] || target=trigger6_adaptive
    [[ -d /sys/module/$target && -d /sys/module/$fallback ]] || exit 1
fi
if [[ ${1:-} == --jpeg ]]; then
    target=trigger6_jpeg
    [[ -d /sys/module/trigger6_jpeg ]] || exit 1
fi
if [[ ${1:-} == --steps ]]; then
    target=trigger6_steps
    [[ -d /sys/module/trigger6_steps ]] || exit 1
fi
if [[ ${1:-} == --rgb32 ]]; then
    target=trigger6_rgb32
    [[ -d /sys/module/trigger6_rgb32 ]] || exit 1
fi
if [[ ${1:-} == --cursor ]]; then
    target=trigger6_cursor
    [[ -d /sys/module/trigger6_cursor ]] || exit 1
fi
if [[ ${1:-} == --plane30 ]]; then
    target=trigger6_plane30
    [[ -d /sys/module/trigger6_plane30 ]] || exit 1
fi
if (( $# > 1 )) || [[ $# == 1 && $target == trigger6_parallel ]]; then
    echo "Uso: ./recover.sh [--jpeg|--steps|--cursor|--rgb32|--nv12|--vk|--system|--plane30]" >&2
    exit 2
fi
drivers=/sys/bus/usb/drivers
shopt -s nullglob
find_adapter() {
    local id base
    interfaces=()
    for id in /sys/bus/usb/devices/*/idVendor; do
        base=${id%/*}
        if [[ $(cat "$id" 2>/dev/null) == 0711 && $(cat "$base/idProduct" 2>/dev/null) == 5601 ]]; then
            interfaces+=("$base":1.0)
        fi
    done
}
find_adapter
if [[ ${#interfaces[@]} == 1 && -r ${interfaces[0]}/transfer_stats ]]; then
    read -r _ _ _ errors < "${interfaces[0]}/transfer_stats"
    if (( errors > 0 )) || [[ $target != trigger6_parallel || -e ${interfaces[0]}/jpeg_trial || -e ${interfaces[0]}/cursor_stats ]]; then
        monitors=("${interfaces[0]}"/drm/card*/card*-HDMI-A-*)
        if (( ${#monitors[@]} == 1 )); then
            name=${monitors[0]##*/}
            if [[ $(<"${monitors[0]}/enabled") == enabled ]]; then
                niri msg output "${name#*-}" off
            fi
        fi
        prev=${interfaces[0]%:*}
        oldnum=$(<"$prev/devnum")
        echo "Retira ahora el extremo USB del StarTech de la PC. Esperando desconexión del USB $oldnum..."
        while [[ -e $prev/devnum && $(cat "$prev/devnum" 2>/dev/null) == "$oldnum" ]]; do sleep 0.25; done
        echo "Desconexión detectada. Espera 10 segundos."
        sleep 10
        find_adapter
    fi
fi
if (( ${#interfaces[@]} == 0 )); then
    echo "Conecta ahora el USB del StarTech."
    started=$SECONDS
    notice=15
    until (( ${#interfaces[@]} )); do
        sleep 0.5
        find_adapter
        if (( ${#interfaces[@]} == 0 && SECONDS - started >= notice )); then
            echo "Linux aún no detecta 0711:5601. Prueba otro puerto USB directo. Ctrl+C cancela la espera." >&2
            notice=$((notice + 30))
        fi
    done
    echo "StarTech detectado en ${interfaces[0]##*/}. Esperando al controlador."
fi
sleep 4
find_adapter
if [[ ${#interfaces[@]} != 1 || ! -d $drivers/$fallback ]]; then
    echo "Se necesita un solo 0711:5601 conectado y $fallback cargado."
    exit 1
fi
iface=${interfaces[0]##*/}
path=/sys/bus/usb/devices/$iface
sudo -v
if [[ -L $path/driver && $(basename "$(readlink "$path/driver")") != "$target" ]]; then
    old=$(basename "$(readlink "$path/driver")")
    case "$old" in
        trigger6|trigger6_nv12|trigger6_nvack|trigger6_vk|trigger6_rawvk|trigger6_wcvk|trigger6_slots|trigger6_adaptive|trigger6_rgb32|trigger6_cursor|trigger6_plane30|trigger6_ack30|trigger6_steps|trigger6_stream|trigger6_parallel|trigger6_jpeg|trigger6_test|trigger6_wc|trigger6_prime|trigger6_rows|trigger6_clips) ;;
        *) exit 1 ;;
    esac
    monitors=("$path"/drm/card*/card*-HDMI-A-*)
    if (( ${#monitors[@]} == 1 )); then
        name=${monitors[0]##*/}
        niri msg output "${name#*-}" off || true
        sleep 1
    fi
    printf '%s' "$iface" | sudo tee "$drivers/$old/unbind" >/dev/null
    sleep 1
fi
if [[ ! -L $path/driver ]]; then
    printf '%s' "$iface" | sudo tee "$drivers/$target/bind" >/dev/null
fi
sleep 2
monitors=("$path"/drm/card*/card*-HDMI-A-*)
[[ ${#monitors[@]} == 1 ]]
name=${monitors[0]##*/}
output=${name#*-}
niri msg output "$output" on
sleep 2
[[ $(basename "$(readlink "$path/driver")") == "$target" ]]
echo "$target en $output"
if ! python3 tools/monitor.py --seconds 4 --stop-on-error; then
    niri msg output "$output" off
    exit 1
fi
