#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Fabrique build/Patio.exe avec MinGW-w64, sous Windows (Git Bash) ou Linux.
# Usage : build-windows.sh [VERSION]
set -euo pipefail
cd "$(dirname "$0")/.."

VERSION="${1:-2.1.0}"
# Composant d'affichage de Microsoft, à version fixe et vérifiée
SDK_VERSION="1.0.2903.40"
SDK_SHA256="ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74"

PREFIX=""
command -v x86_64-w64-mingw32-gcc-posix >/dev/null && PREFIX="x86_64-w64-mingw32-"
CC="${PREFIX}gcc"
[ -n "$PREFIX" ] && CC="${PREFIX}gcc-posix"

OUT="build/windows"
SDK="build/webview2-$SDK_VERSION"
mkdir -p "$OUT/include"
if [ ! -f "$SDK/LICENSE.txt" ]; then
  curl -fsSL -o build/webview2.zip \
    "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/$SDK_VERSION/microsoft.web.webview2.$SDK_VERSION.nupkg"
  echo "$SDK_SHA256  build/webview2.zip" | sha256sum -c - >/dev/null
  mkdir -p "$SDK"
  if [ -n "${SYSTEMROOT:-}" ]; then
    # Git Bash n'a pas unzip, mais le tar fourni avec Windows lit les fichiers zip
    "$(cygpath -u "$SYSTEMROOT")/System32/tar.exe" -xf build/webview2.zip -C "$SDK" build/native LICENSE.txt
  else
    unzip -qo build/webview2.zip "build/native/*" LICENSE.txt -d "$SDK"
  fi
fi
# Sous Linux, la casse compte et MinGW écrit ce nom en minuscules
[ -n "${SYSTEMROOT:-}" ] || echo '#include <eventtoken.h>' > "$OUT/include/EventToken.h"

bash scripts/build-ui.sh "$OUT"
cp assets/patio.ico assets/phone.png src/windows/patio.manifest src/windows/patio.rc "$OUT/"
cp "$SDK/build/native/x64/WebView2Loader.dll" "$OUT/"

printf '#define VERSION_NUMBERS %s,0\n#define VERSION_TEXT "%s"\n' "${VERSION//./,}" "$VERSION" > "$OUT/version.h"
(cd "$OUT" && "${PREFIX}windres" -c 65001 -include version.h patio.rc -O coff -o patio.res 2>/dev/null) ||
  (cd "$OUT" && { cat version.h; cat patio.rc; } > patio-version.rc && "${PREFIX}windres" -c 65001 patio-version.rc -O coff -o patio.res)

FLAGS=(-std=gnu11 -O2 -Wall -Wno-unused-function -municode -static -s
  -D__USE_MINGW_ANSI_STDIO=1 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE
  -isystem "$OUT/include" -isystem "$SDK/build/native/include")
LIBS=(-lole32 -loleaut32 -luuid -lwinmm -lws2_32 -liphlpapi -lbcrypt -lcomdlg32 -lshell32 -ldwmapi
  -lversion -lsetupapi -lmfuuid -lpropsys -lgdi32)

"$CC" "${FLAGS[@]}" -mwindows src/windows/main.c "$OUT/patio.res" -o build/Patio.exe "${LIBS[@]}"
"$CC" "${FLAGS[@]}" tests/windows_test.c -o build/windows_test.exe "${LIBS[@]}"
echo "App prête : build/Patio.exe"
