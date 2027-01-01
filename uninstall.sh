#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Supprime l'app, ses réglages et ses autorisations.

ID="local.patio"
DEST="$HOME/Applications/Patio"

# Tout est dans une fonction : le script peut ainsi s'effacer lui-même pendant qu'il tourne.
main() {
  echo; echo "Désinstallation de Patio"; echo
  echo "Je vais supprimer : l'app, ses réglages, ses préréglages et ses autorisations (micro et son du Mac)."
  echo "Tes musiques et tes enceintes ne sont pas touchées."
  read -r -p "Continuer ? Tape oui puis Entrée : " rep
  case "$rep" in oui|OUI|Oui|o|O) ;; *) echo "Rien n'a été supprimé."; return 0 ;; esac

  pkill -x Patio 2>/dev/null; sleep 1
  tccutil reset All "$ID" >/dev/null 2>&1
  defaults delete "$ID" >/dev/null 2>&1
  rm -rf "$DEST/Patio.app" "$HOME/Applications/Patio.app" /Applications/Patio.app \
    "$HOME/Library/Preferences/$ID.plist" "$HOME/Library/Caches/$ID" "$HOME/Library/WebKit/$ID" \
    "$HOME/Library/HTTPStorages/$ID" "$HOME/Library/Saved Application State/$ID.savedState"
  echo "OK  App, réglages et autorisations supprimés"

  if [ -e "$DEST/.outils-apple" ] && [ -d /Library/Developer/CommandLineTools ]; then
    echo; echo "Les outils Apple installés pour fabriquer l'app prennent plusieurs Go."
    echo "Garde-les si tu programmes ou si tu utilises Homebrew ou git."
    read -r -p "Les supprimer ? Le Mac demandera ton mot de passe. (oui/non) : " rep
    case "$rep" in oui|OUI|Oui|o|O) sudo rm -rf /Library/Developer/CommandLineTools && echo "OK  Outils Apple supprimés" ;; *) echo "Je les laisse." ;; esac
  fi
  rm -f "$DEST/.outils-apple" "$DEST/Desinstaller.command"
  rmdir "$DEST" 2>/dev/null
  echo; echo "Terminé. Tu peux fermer cette fenêtre."
}
main; exit
