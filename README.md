<div align="center">

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="docs/images/hero.jpg">
  <img src="docs/images/hero.webp" alt="Patio : la table de mixage sur ordinateur et la télécommande sur téléphone, aux couleurs de chaque pochette" width="100%">
</picture>

<br>

<a href="../../releases/latest/download/Patio-macOS.zip"><img src="docs/images/mac.svg" alt="Télécharger pour macOS" height="92"></a>
&nbsp;
<a href="../../releases/latest/download/Patio.exe"><img src="docs/images/windows.svg" alt="Télécharger pour Windows" height="92"></a>

[![Tests](../../actions/workflows/ci.yml/badge.svg)](../../actions/workflows/ci.yml)
[![Licence GPL v3](https://img.shields.io/badge/licence-GPL_v3-ff9447)](LICENSE)

[Installation](#installation) · [Télécommande](#dans-ta-poche) · [Vie privée](#vie-privée) · [Développement](#développement)

</div>

<br>

Chaque marque d'enceintes a son propre mode multi-enceintes, et aucun ne s'entend avec les autres. Patio contourne le problème : c'est l'ordinateur qui envoie la musique à chaque enceinte.

Toute enceinte que ton ordinateur reconnaît comme sortie audio convient, peu importe la marque ou le modèle. En Bluetooth surtout, mais aussi en USB, en HDMI ou par câble.

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="docs/images/sync-fixe.webp">
  <img src="docs/images/sync.webp" alt="La musique part plus tôt vers les enceintes les plus lentes, et arrive partout en même temps" width="100%">
</picture>

Pour mesurer ces retards, la synchro fait siffler chaque enceinte et l'écoute avec le micro de l'ordinateur. Ça prend une vingtaine de secondes, puis tu peux affiner à la milliseconde.

## Chaque enceinte a sa tranche

<img src="docs/images/speakers.jpg" alt="Deux enceintes avec leur volume, leur égaliseur et leur décalage" width="100%">

Une enceinte trop forte, une autre trop sourde : chacune a son volume, ses graves, ses médiums et ses aigus. Tu peux aussi lui donner seulement le côté gauche ou le côté droit.

## La musique que tu écoutes déjà

<img src="docs/images/music.jpg" alt="Le morceau en cours, avec sa pochette et les commandes de lecture" width="100%">

Apple Music, Spotify, une autre app, tout le son de l'ordinateur ou un fichier audio. Patio affiche le morceau, permet de passer au suivant et prend les couleurs de la pochette. Sous macOS, le titre et les commandes ne marchent qu'avec Apple Music et Spotify.

## Dans ta poche

<img src="docs/images/remote.jpg" alt="La télécommande sur téléphone : lecture, enceintes et ambiances" width="100%">

Scanne le QR code et la table s'ouvre dans le navigateur du téléphone, quel que soit le modèle. Rien à installer, il suffit d'être sur le même Wi-Fi. C'est aussi la meilleure façon de régler un décalage : place-toi là où tu écoutes et ajuste à l'oreille.

## Et aussi

- Des préréglages à enregistrer pour chaque lieu ou chaque ambiance
- Une icône dans la barre de menus ou près de l'horloge, et les touches de volume du clavier
- Les enceintes qui se réactivent avec leurs réglages à chaque ouverture
- Le niveau de batterie, quand l'enceinte le communique
- <kbd>Cmd</kbd> <kbd>Z</kbd> ou <kbd>Ctrl</kbd> <kbd>Z</kbd> pour annuler un réglage

## Installation

### macOS

Version 14.4 ou plus récente, Apple Silicon ou Intel.

1. Télécharge [Patio-macOS.zip](../../releases/latest/download/Patio-macOS.zip) et décompresse-le.
2. Glisse `Patio.app` dans le dossier Applications et ouvre-la.
3. macOS la bloque la première fois, car elle n'est pas validée par Apple. Va dans **Réglages Système > Confidentialité et sécurité**, puis clique sur **Ouvrir quand même**.

### Windows

Windows 11, ou Windows 10 à partir de la version 2004. Patio est une app portable : un seul fichier, sans installation ni droits d'administrateur.

1. Télécharge [Patio.exe](../../releases/latest/download/Patio.exe) et range-le où tu veux, même sur une clé USB.
2. Ouvre-le. Windows affiche un avertissement, car l'app n'est pas signée. Clique sur **Informations complémentaires**, puis sur **Exécuter quand même**.

Tes réglages restent dans ton profil Windows, pas dans le fichier. Tu peux donc remplacer `Patio.exe` par une version plus récente sans rien perdre.

> [!NOTE]
> Pendant que Patio joue, Windows affiche ta musique presque coupée dans le mélangeur de volume. C'est normal : le son passe par Patio, qui l'envoie à tes enceintes. Sans cela, tu entendrais chaque morceau deux fois. L'app retrouve son volume quand tu quittes Patio.

### Première écoute

Connecte tes enceintes, lance un morceau et clique sur **Démarrer**. Fais silence pendant la première synchro, avec l'ordinateur posé là où tu écoutes.

<details>
<summary><b>Compiler soi-même</b></summary>

<br>

Sous macOS, il faut les outils de développement d'Apple. Le script propose de les installer s'ils manquent.

```sh
bash install.sh
```

L'app est rangée dans `~/Applications/Patio`, avec son désinstallateur.

Sous Windows, il faut Git Bash et MinGW-w64. L'app arrive dans `build/Patio.exe`.

```sh
bash scripts/build-windows.sh
```

</details>

<details>
<summary><b>Désinstaller</b></summary>

<br>

Sous macOS, depuis le dossier du projet, cette commande supprime l'app, ses réglages et ses autorisations :

```sh
bash uninstall.sh
```

Sous Windows, quitte Patio, puis supprime `Patio.exe` et les dossiers `%APPDATA%\Patio` et `%LOCALAPPDATA%\Patio`.

</details>

## Vie privée

Patio n'enregistre aucun son et n'envoie aucune statistique.

| Autorisation | Pourquoi |
| --- | --- |
| Son du système | Récupérer la musique de l'app choisie (macOS) |
| Contrôle de Musique ou Spotify | Afficher le morceau et changer de piste (macOS) |
| Micro | Mesurer les retards, uniquement pendant la synchro |

Le réseau ne sert que dans deux cas, à activer soi-même : la télécommande, sur le Wi-Fi local, et, sous macOS, la recherche des pochettes manquantes, qui envoie le titre et l'artiste au catalogue d'Apple.

La télécommande est éteinte à chaque ouverture et protégée par un code secret contenu dans le lien. La connexion n'est pas chiffrée : à garder pour un Wi-Fi de confiance.

## Bon à savoir

- Le Bluetooth ajoute un léger retard. Sans importance pour la musique, gênant pour un film.
- Sous Windows, fermer la fenêtre arrête Patio. Pour garder la musique dans les enceintes, réduis-la. Sous macOS, Patio reste dans la barre de menus.
- Une enceinte peut changer de retard en se reconnectant. Patio propose alors de la recaler.
- Au-delà de deux ou trois enceintes Bluetooth, le son peut couper : tout dépend de l'ordinateur et de la distance.

## Développement

```
app de musique ──> capture ──> mixage ──┬──> tampon, égaliseur, décalage ──> enceinte 1
                                        └──> tampon, égaliseur, décalage ──> enceinte 2
```

Chaque enceinte a sa propre horloge. Sans correction, elles se décalent peu à peu et le son finit par grésiller. Patio garde donc 200 ms d'avance par sortie et ajuste très légèrement la vitesse de lecture pour que ce tampon reste stable.

| Fichier | Rôle |
| --- | --- |
| `src/engine.h` | Moteur audio en C |
| `src/remote.h` | Serveur web de la télécommande |
| `src/main.m` | App macOS |
| `src/windows/` | App Windows |
| `ui/mixer.*` | Interface de la table |
| `ui/remote.*` | Interface du téléphone |

```sh
make test-engine   # moteur audio, avec enceintes et micro simulés

pip install -r tests/requirements.txt
python3 -m playwright install webkit chromium
make test          # tous les tests
make screenshots   # refait les images de cette page
```

Tout se teste sous Linux, sauf ce qui dépend du système. GitHub fabrique les deux apps à chaque modification. Pour publier une version : **Actions > Publier une version > Run workflow**.

## Licence

[GNU GPL v3](LICENSE). Tu peux utiliser, modifier et redistribuer Patio, à condition de publier sous la même licence le code des versions que tu distribues. `Patio.exe` contient aussi un [composant de Microsoft](THIRD-PARTY.md).
