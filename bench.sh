#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare the same Wayland workload without switching drivers or modes.
set -euo pipefail
cd "$(dirname "$0")"
shopt -s nullglob
stats=(/sys/bus/usb/drivers/trigger6*/*:*/transfer_stats)
if (( ${#stats[@]} != 1 )); then
    echo "Se necesita exactamente un adaptador con estadísticas." >&2
    exit 1
fi
base=${stats[0]%/*}
param="${base%/*}/module/parameters/partial"
connectors=("$base"/drm/card*/card*-HDMI-A-*)
[[ ${#connectors[@]} == 1 && $(<"${connectors[0]}/enabled") == enabled ]]
output=${connectors[0]##*/}
output=${output#*-}
sudo -v
trap 'printf N | sudo tee "$param" >/dev/null' EXIT
for option in Y N; do
    printf '%s' "$option" | sudo tee "$param" >/dev/null
    echo "Salida $output, parcial=$option"
    python3 tools/cadence.py "$output"
done
echo "Quedan activos los cuadros completos. Para reactivar filas usa ./partial.sh"
