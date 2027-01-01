# Patio

La même musique sur toutes tes enceintes Bluetooth, quelle que soit la marque.

Patio est une table de mixage pour macOS. Chaque marque a son mode « party », mais une JBL ne parle pas à une Marshall. Ici, c'est le Mac qui envoie le son à chaque enceinte et qui compense leurs retards.

![La table de mixage avec deux enceintes et la pochette du morceau en cours](docs/images/mixer.png)

## Fonctions

- Capture du son d'Apple Music, de Spotify, d'une autre app ou de tout le Mac. Les fichiers audio se lisent aussi directement.
- Pour chaque enceinte : volume, graves, médiums, aigus, stéréo, gauche, droite ou mono, et décalage à la milliseconde.
- Synchro automatique : chaque enceinte émet un court sifflement, le micro du Mac l'écoute et l'app calcule les décalages.
- Pochette, titre et commandes de lecture pour Apple Music et Spotify.
- Préréglages, annulation (<kbd>Cmd</kbd> + <kbd>Z</kbd>) et reprise des réglages à chaque ouverture.
- Icône dans la barre de menus et touches de volume du clavier.
- Niveau de batterie, quand l'enceinte le communique au Mac.
- Télécommande depuis un iPhone, sans app à installer.

## Installation

Il faut macOS 14.4 ou plus récent et les outils de développement d'Apple. Le script propose de les installer s'ils manquent.

Télécharge le dépôt avec **Code > Download ZIP**, ouvre un terminal dans le dossier, puis :

```sh
bash install.sh
```

L'app est compilée sur place et rangée dans `~/Applications/Patio`. Il n'y a pas de version prête à télécharger, car elle demanderait un certificat de développeur Apple.

Pour mettre à jour, relance la même commande avec la nouvelle version. Les réglages sont conservés, mais macOS redemande les autorisations.

## Utilisation

1. Connecte les enceintes dans **Réglages Système > Bluetooth**.
2. Ouvre Patio et lance un morceau dans Apple Music.
3. Clique sur **Démarrer**. La première fois, pose le Mac là où tu écoutes et fais silence une vingtaine de secondes pendant la synchro.

Les fois suivantes, les enceintes s'activent toutes seules avec leurs réglages.

Double-clique sur un potard ou un fader pour le remettre à sa valeur de départ. Maintiens <kbd>Maj</kbd> pour régler plus finement.

Fermer la fenêtre n'arrête pas la musique. Pour quitter, passe par l'icône de la barre de menus.

## Télécommande iPhone

Clique sur **Télécommande** et scanne le QR code avec un iPhone connecté au même Wi-Fi.

![Les trois écrans de la télécommande : lecture, enceintes, ambiances](docs/images/iphone.png)

La page s'ajoute à l'écran d'accueil depuis le menu Partager de Safari. C'est le plus pratique pour régler un décalage : on se place là où on écoute et on ajuste jusqu'à ne plus entendre d'écho.

La télécommande est éteinte à chaque ouverture de l'app. Le lien contient un code secret de 128 bits, que **Nouveau code** remplace. La connexion n'est pas chiffrée : à garder pour un réseau de confiance.

## Autorisations et vie privée

| Autorisation | Utilisation |
| --- | --- |
| Son du système | Récupérer la musique de l'app choisie |
| Contrôle de Musique ou Spotify | Afficher le morceau, mettre en pause, passer au suivant |
| Micro | Uniquement pendant la synchro |

Aucun son n'est enregistré. L'app n'utilise pas le réseau, sauf dans deux cas à activer soi-même :

- la télécommande, sur le réseau local ;
- la recherche des pochettes manquantes, qui envoie le titre et l'artiste au catalogue d'Apple.

## Limites

- Le son arrive avec un léger retard, dû au Bluetooth et au tampon de l'app. Sans importance pour la musique, gênant pour un film.
- Une enceinte peut changer de retard en se reconnectant. L'app propose alors de la recaler.
- Le Bluetooth du Mac fixe la limite du nombre d'enceintes. Deux ou trois restent raisonnables.
- Certaines enceintes ne donnent leur batterie qu'à l'app de leur marque.

L'app a été essayée sur un MacBook Pro avec une Marshall Emberton III et une JBL Flip 7.

## Désinstallation

Ouvre `Desinstaller.command`, à côté de l'app, ou lance `bash uninstall.sh`. L'app, ses réglages et ses autorisations sont supprimés.

## Fonctionnement

Chaque enceinte Bluetooth a sa propre horloge. Sans correction, elles se décalent peu à peu et le son finit par grésiller. L'app garde donc 200 ms d'avance pour chaque sortie et ajuste très légèrement la vitesse de lecture pour que ce tampon reste stable.

```
app Musique ──> capture Core Audio ──> mixage 48 kHz ──┬──> tampon, égaliseur, décalage ──> enceinte 1
                                                       └──> tampon, égaliseur, décalage ──> enceinte 2
```

| Fichier | Rôle |
| --- | --- |
| `src/engine.h` | Moteur audio en C : tampons, rééchantillonnage, égaliseur, synchro |
| `src/remote.h` | Serveur web de la télécommande |
| `src/main.m` | App macOS : Core Audio, Apple Music, barre de menus |
| `ui/mixer.*` | Interface de la table |
| `ui/remote.*` | Page de l'iPhone |

L'interface s'affiche dans une vue WebKit. Le moteur et le serveur ne dépendent pas de macOS, ce qui permet de les tester sous Linux.

## Développement

```sh
make app          # compile dans build/ sans installer
make test-engine  # moteur audio, avec enceintes et micro simulés

pip install -r tests/requirements.txt
python3 -m playwright install webkit
make test         # tous les tests
make screenshots  # refait les captures de ce fichier
```

Le morceau et la pochette des captures sont inventés.

## Licence

Patio est distribué sous licence [GNU GPL v3](LICENSE). Tu peux l'utiliser, le modifier et le redistribuer, à condition de publier le code des versions que tu distribues sous la même licence.
