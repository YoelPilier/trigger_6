#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Compare conversion concurrency on an already active driver.
set -euo pipefail
cd "$(dirname "$0")"
shopt -s nullglob
stats=(/sys/bus/usb/drivers/trigger6*/*:*/update_stats)
if (( ${#stats[@]} != 1 )); then
    echo "Se necesita un adaptador con trigger6 0.2.7 o posterior." >&2
    exit 1
fi
base=${stats[0]%/*}
param="${base%/*}/module/parameters/workers"
connectors=("$base"/drm/card*/card*-HDMI-A-*)
[[ ${#connectors[@]} == 1 && $(<"${connectors[0]}/enabled") == enabled && -f $param ]]
output=${connectors[0]##*/}
original=$(<"$param")
sudo -v
trap 'printf "%s" "$original" | sudo tee "$param" >/dev/null' EXIT
for n in 1 4; do
    echo "Límite de hilos: $n"
    printf '%s' "$n" | sudo tee "$param" >/dev/null
    python3 tools/cadence.py "${output#*-}"
done
