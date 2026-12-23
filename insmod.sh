#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")"
for path in /sys/bus/usb/drivers/trigger6_*; do
    driver=${path##*/}
    for iface in /sys/bus/usb/drivers/"$driver"/*:*; do
        [[ -L "$iface" ]] || continue
        echo "El adaptador ${iface##*/} está usando $driver. No se ha cambiado el controlador."
        exit 0
    done
done
out=$(nix build "path:$PWD" --no-link --print-out-paths)
release=$(uname -r)
module="$out/lib/modules/$release/extra/trigger6.ko"
if [[ ! -f "$module" ]]; then
    echo "El paquete no corresponde al kernel activo $release. Contiene:" >&2
    ls "$out/lib/modules" >&2
    exit 1
fi
if [[ -d /sys/module/trigger6 ]]; then
    echo "trigger6 ya está cargado. Se conserva el módulo activo." >&2
    exit 0
fi
sudo insmod "$module"
