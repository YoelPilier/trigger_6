#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
shopt -s nullglob
stats=(/sys/bus/usb/drivers/trigger6*/*:*/transfer_stats)
if (( ${#stats[@]} != 1 )); then
    echo "Se necesita exactamente un adaptador Trigger 6 con estadísticas." >&2
    exit 1
fi
driver_dir=${stats[0]%/*/*}
param="$driver_dir/module/parameters/partial"
if [[ $(<"$param") != N ]]; then
    echo "Desactiva primero el modo parcial para medir la referencia." >&2
    exit 1
fi
sudo -v
read -r _ _ _ initial < "${stats[0]}"
echo "Cuadros completos"
python3 tools/monitor.py --seconds 6
read -r _ _ _ errors < "${stats[0]}"
if [[ $errors != "$initial" ]]; then
    echo "Se detectaron errores USB. Cancelo la prueba." >&2
    exit 1
fi
trap 'printf N | sudo tee "$param" >/dev/null' EXIT
printf Y | sudo tee "$param" >/dev/null
echo "Filas (10 segundos)"
python3 tools/monitor.py --seconds 10 --stop-on-error
echo "Restaurando cuadros completos"
