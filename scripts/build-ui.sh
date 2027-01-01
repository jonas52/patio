#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Assemble chaque page en un seul fichier : l'app et le serveur n'ont alors qu'un document à fournir.
# Usage : build-ui.sh DOSSIER_DE_SORTIE
set -euo pipefail
cd "$(dirname "$0")/.."
OUT="${1:-build/ui}"
mkdir -p "$OUT"

for page in mixer remote; do
  awk '
    function name(line) { match(line, /"[^"]+\.(css|js)"/); return "ui/" substr(line, RSTART + 1, RLENGTH - 2) }
    function include(file, line) { while ((getline line < file) > 0) print line; close(file) }
    /<link rel="stylesheet"/ { print "<style>"; include(name($0)); print "</style>"; next }
    /<script src=/           { print "<script>"; include(name($0)); print "</script>"; next }
    { print }
  ' "ui/$page.html" > "$OUT/$page.html"
done
