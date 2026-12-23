#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
shopt -s nullglob
stats=(/sys/bus/usb/drivers/trigger6*/*:*/transfer_stats)
if (( ${#stats[@]} != 1 )); then
    echo "Se necesita un único adaptador con soporte de envío parcial." >&2
    exit 1
fi
printf N | sudo tee "${stats[0]%/*/*}/module/parameters/partial" >/dev/null
