#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# )); then
    echo "Prueba física retirada por bloqueo USB. Usa ./jpeg.sh sin argumentos para la prueba local." >&2
    exit 2
fi
out=$(nix build "path:$PWD#jpeg-test" --no-link --print-out-paths)
python3 -I "$out/jpeg_trial.py"
echo "Prueba local completada. No se ha tocado el adaptador."
