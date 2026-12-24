#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
if (( $# )); then
    echo "JPEG continuo 0.2.9 desactivado por corrupción de imagen. Usa ./stream.sh sin argumentos para la prueba local." >&2
    exit 2
fi
out=$(nix build "path:$PWD#stream" --no-link --print-out-paths)
exec "$out/bin/trigger6-stream"
