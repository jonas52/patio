#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Compile Patio et l'installe dans ~/Applications.
#   ./install.sh               compile, installe et ouvre l'app
#   ./install.sh --build-only  compile seulement, dans build/
#   ./install.sh --universal   compile pour Apple Silicon et Intel, dans build/
set -euo pipefail
cd "$(dirname "$0")"

ID="local.patio"
DEST="$HOME/Applications/Patio"
APP="build/Patio.app"
BUILD_ONLY=false
ARCHS=(-arch "$(uname -m)")
case "${1:-}" in
  "") ;;
  --build-only) BUILD_ONLY=true ;;
  --universal) BUILD_ONLY=true; ARCHS=(-arch arm64 -arch x86_64) ;;
  *) echo "Option inconnue : $1" >&2; exit 2 ;;
esac

fail() { echo "Erreur : $1" >&2; exit 1; }

[ "$(id -u)" -ne 0 ] || fail "lance ce script sans sudo."
VERSION=$(sw_vers -productVersion 2>/dev/null) || fail "ce script est fait pour macOS."
IFS=. read -r MAJOR MINOR _ <<< "$VERSION.0"
if [ "$MAJOR" -lt 14 ] || { [ "$MAJOR" -eq 14 ] && [ "$MINOR" -lt 4 ]; }; then
  fail "macOS 14.4 ou plus récent est nécessaire (version actuelle : $VERSION)."
fi

if ! xcode-select -p >/dev/null 2>&1 || ! xcrun --find clang >/dev/null 2>&1; then
  # Retenu pour que le désinstallateur puisse proposer de les enlever
  mkdir -p "$DEST" && touch "$DEST/.outils-apple"
  xcode-select --install >/dev/null 2>&1 || true
  echo "Les outils de développement d'Apple sont nécessaires."
  echo "Clique sur Installer dans la fenêtre qui vient de s'ouvrir, puis relance ce script."
  exit 1
fi

echo "Compilation…"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp src/Info.plist "$APP/Contents/"
cp assets/icon.icns assets/phone.png "$APP/Contents/Resources/"
bash scripts/build-ui.sh "$APP/Contents/Resources"
xcrun clang "${ARCHS[@]}" -O2 -fobjc-arc -mmacosx-version-min=14.4 -Wno-deprecated-declarations \
  src/main.m -o "$APP/Contents/MacOS/Patio" \
  -framework Cocoa -framework WebKit -framework CoreAudio -framework CoreImage \
  -framework AudioToolbox -framework AVFoundation -framework UniformTypeIdentifiers
codesign --force --sign - --options runtime --entitlements src/entitlements.plist "$APP"

if $BUILD_ONLY; then
  echo "App prête : $APP"
  exit 0
fi

echo "Installation…"
pkill -x Patio 2>/dev/null && sleep 1 || true

# L'app s'est d'abord appelée Multi-enceintes : on reprend ses réglages, puis on la retire
OLD_ID="local.multi-enceintes"
OLD_DEST="$HOME/Applications/Multi-enceintes"
if [ -d "$OLD_DEST/Multi-enceintes.app" ]; then
  pkill -x Multi-enceintes 2>/dev/null && sleep 1 || true
  if ! defaults read "$ID" >/dev/null 2>&1 && defaults read "$OLD_ID" >/dev/null 2>&1; then
    defaults export "$OLD_ID" - | defaults import "$ID" - || fail "les anciens réglages n'ont pas pu être repris. Rien n'a été supprimé."
    echo "Réglages de Multi-enceintes repris"
  fi
  mkdir -p "$DEST"
  [ -e "$OLD_DEST/.outils-apple" ] && mv "$OLD_DEST/.outils-apple" "$DEST/"
  tccutil reset All "$OLD_ID" >/dev/null 2>&1 || true
  rm -rf "$OLD_DEST/Multi-enceintes.app" "$OLD_DEST/Desinstaller.command"
  rmdir "$OLD_DEST" 2>/dev/null || true
fi

# La signature locale change à chaque compilation : macOS doit redemander les autorisations
tccutil reset All "$ID" >/dev/null 2>&1 || true
mkdir -p "$DEST"
rm -rf "$DEST/Patio.app"
mv "$APP" "$DEST/"
cp uninstall.sh "$DEST/Desinstaller.command"
chmod 755 "$DEST/Desinstaller.command"
echo "Installé dans $DEST"
open "$DEST/Patio.app"
