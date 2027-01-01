<div align="center">

<img src="docs/images/hero.jpg" alt="Patio : la table de mixage sur Mac et la télécommande sur téléphone" width="100%">

<br><br>

[![Tests](../../actions/workflows/ci.yml/badge.svg)](../../actions/workflows/ci.yml)
![macOS 14.4 ou plus récent](https://img.shields.io/badge/macOS-14.4%2B-1d1147)
![Apple Silicon et Intel](https://img.shields.io/badge/Apple_Silicon_%2B_Intel-e0366f)
[![Licence GPL v3](https://img.shields.io/badge/licence-GPL_v3-ff9447)](LICENSE)

### [Télécharger pour Mac](../../releases/latest)

[Installation](#installation) · [Télécommande](#dans-ta-poche) · [Vie privée](#vie-privée) · [Développement](#développement)

</div>

<br>

Chaque marque d'enceintes a son propre mode multi-enceintes, et aucun ne s'entend avec les autres. Patio contourne le problème : c'est le Mac qui envoie la musique à chaque enceinte et qui compense leurs retards.

Toute enceinte que le Mac reconnaît comme sortie audio convient, peu importe la marque ou le modèle. En Bluetooth surtout, mais aussi en USB, en HDMI ou par câble.

## Chaque enceinte a sa tranche

<img src="docs/images/speakers.jpg" alt="Deux enceintes avec leur volume, leur égaliseur et leur décalage" width="100%">

Volume, graves, médiums, aigus, côté gauche ou droit, décalage à la milliseconde. Pour supprimer l'écho, la synchro automatique fait siffler chaque enceinte, l'écoute avec le micro du Mac et règle les décalages.

## La musique que tu écoutes déjà

<img src="docs/images/music.jpg" alt="Le morceau en cours, avec sa pochette et les commandes de lecture" width="100%">

Apple Music, Spotify, une autre app, tout le son du Mac ou un fichier audio. Avec Apple Music et Spotify, Patio affiche le morceau et permet de passer au suivant. Les couleurs de la table viennent de la pochette.

## Dans ta poche

<img src="docs/images/remote.jpg" alt="La télécommande sur téléphone : lecture, enceintes et ambiances" width="100%">

Scanne le QR code et la table s'ouvre dans le navigateur du téléphone, iPhone ou Android. Rien à installer, il suffit d'être sur le même Wi-Fi. C'est aussi la meilleure façon de régler un décalage : place-toi là où tu écoutes et ajuste à l'oreille.

## Et aussi

- Des préréglages à enregistrer pour chaque lieu ou chaque ambiance
- Une icône dans la barre de menus, et les touches de volume du clavier
- Les enceintes qui se réactivent avec leurs réglages à chaque ouverture
- Le niveau de batterie, quand l'enceinte le communique au Mac
- <kbd>Cmd</kbd> <kbd>Z</kbd> pour annuler un réglage

## Installation

1. Télécharge `Patio-macOS.zip` depuis la [dernière version](../../releases/latest) et décompresse-le.
2. Glisse `Patio.app` dans le dossier Applications et ouvre-la.
3. macOS la bloque la première fois, car elle n'est pas validée par Apple. Va dans **Réglages Système > Confidentialité et sécurité**, puis clique sur **Ouvrir quand même**.

Connecte ensuite tes enceintes au Mac, lance un morceau et clique sur **Démarrer**. La première synchro demande une vingtaine de secondes de silence, avec le Mac posé là où tu écoutes.

<details>
<summary><b>Compiler soi-même</b></summary>

<br>

Il faut les outils de développement d'Apple. Le script propose de les installer s'ils manquent.

```sh
bash install.sh
```

L'app est rangée dans `~/Applications/Patio`, avec son désinstallateur.

</details>

<details>
<summary><b>Désinstaller</b></summary>

<br>

Depuis le dossier du projet, cette commande supprime l'app, ses réglages et ses autorisations :

```sh
bash uninstall.sh
```

</details>

## Vie privée

Patio n'enregistre aucun son et n'envoie aucune statistique.

| Autorisation | Pourquoi |
| --- | --- |
| Son du système | Récupérer la musique de l'app choisie |
| Contrôle de Musique ou Spotify | Afficher le morceau et changer de piste |
| Micro | Mesurer les retards, uniquement pendant la synchro |

Le réseau ne sert que dans deux cas, à activer soi-même : la télécommande, sur le Wi-Fi local, et la recherche des pochettes manquantes, qui envoie le titre et l'artiste au catalogue d'Apple.

La télécommande est éteinte à chaque ouverture et protégée par un code secret contenu dans le lien. La connexion n'est pas chiffrée : à garder pour un Wi-Fi de confiance.

## Bon à savoir

- Le Bluetooth ajoute un léger retard. Sans importance pour la musique, gênant pour un film.
- Une enceinte peut changer de retard en se reconnectant. Patio propose alors de la recaler.
- Au-delà de deux ou trois enceintes Bluetooth, le son peut couper : tout dépend du Mac et de la distance.

## Développement

```
app Musique ──> capture ──> mixage ──┬──> tampon, égaliseur, décalage ──> enceinte 1
                                     └──> tampon, égaliseur, décalage ──> enceinte 2
```

Chaque enceinte a sa propre horloge. Sans correction, elles se décalent peu à peu et le son finit par grésiller. Patio garde donc 200 ms d'avance par sortie et ajuste très légèrement la vitesse de lecture pour que ce tampon reste stable.

| Fichier | Rôle |
| --- | --- |
| `src/engine.h` | Moteur audio en C |
| `src/remote.h` | Serveur web de la télécommande |
| `src/main.m` | App macOS |
| `ui/mixer.*` | Interface de la table |
| `ui/remote.*` | Interface du téléphone |

```sh
make test-engine   # moteur audio, avec enceintes et micro simulés

pip install -r tests/requirements.txt
python3 -m playwright install webkit chromium
make test          # tous les tests
make screenshots   # refait les images de cette page
```

Le moteur, le serveur et l'interface se testent aussi sous Linux. Pour publier une version : **Actions > Publier une version > Run workflow**.

## Licence

[GNU GPL v3](LICENSE). Tu peux utiliser, modifier et redistribuer Patio, à condition de publier sous la même licence le code des versions que tu distribues.
