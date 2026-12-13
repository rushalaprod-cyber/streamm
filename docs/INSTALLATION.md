# Installer et utiliser streamm v1

streamm se place sur le **master** de la session et envoie ce qui passe à cet endroit vers OBS, Discord ou toute
application qui accepte un périphérique audio. Le son du DAW n'est pas modifié (latence 0, aucun traitement).

Chemin du son : DAW → plugin streamm → mémoire partagée → **moteur streamm** (petite application en arrière-plan)
→ **périphérique virtuel** → OBS / Discord.

## Windows 10 / 11

1. Lancer `streamm-1.0.0-windows-setup.exe` (droits administrateur demandés).
   Windows SmartScreen peut prévenir que l'éditeur est inconnu (installateur non signé) : « Informations complémentaires » → « Exécuter quand même ».
2. Laisser cochée l'installation de **VB-CABLE**. Une fenêtre VB-Audio s'ouvre : cliquer sur **Install Driver**.
   Redémarrer Windows ensuite (conseillé par VB-Audio).
   VB-CABLE est un donationware de VB-Audio (www.vb-cable.com) : gratuit pour l'essai ; un usage professionnel demande une licence VB-Audio.
3. Ce qui est installé :
   - `C:\Program Files\Common Files\VST3\streamm.vst3`
   - `C:\Program Files\Common Files\Avid\Audio\Plug-Ins\streamm.aaxplugin` (si coché, voir « AAX » plus bas)
   - `C:\Program Files\streamm\streamm Engine.exe`

## macOS (Apple Silicon et Intel, macOS 11 minimum)

1. Ouvrir `streamm-1.0.0-macos.pkg`. Le paquet n'est pas signé Apple : si macOS refuse, aller dans
   Réglages Système → Confidentialité et sécurité → « Ouvrir quand même ».
2. Le paquet installe le VST3, l'AU, l'AAX, `streamm Engine.app` dans Applications et le périphérique
   **« streamm Audio »** (pilote CoreAudio construit à partir de BlackHole). CoreAudio est relancé à la fin : le son
   du Mac coupe une seconde, c'est normal.

## Utilisation (toutes plateformes)

1. Ouvrir Pro Tools, FL Studio, Ableton Live, Cubase… et rescanner les plugins si besoin.
2. Insérer **streamm** en dernier sur le **master**.
3. Cliquer sur le gros bouton : **ON AIR**. Le moteur démarre tout seul (icône dans la zone de notification Windows
   ou la barre des menus macOS). Le voyant « Diffusion active » s'allume.
4. Dans **OBS** : Sources → **Capture audio d'entrée** → périphérique **CABLE Output (VB-Audio Virtual Cable)**
   sur Windows, **streamm Audio** sur Mac.
5. Dans **Discord** : Paramètres → Voix et vidéo → **Périphérique d'entrée** : le même. Désactiver dans Discord la
   suppression de bruit, l'annulation d'écho et le contrôle automatique du gain pour la musique.
6. On peut couper / relancer le streaming à tout moment : la lecture du DAW n'est jamais interrompue.

## Réglages du plugin

| Réglage | Effet |
|---|---|
| Niveau du stream | Gain appliqué **au stream seulement** (0 dB = copie exacte). |
| Fréquence de sortie | 48 kHz par défaut (ce qu'attendent OBS et Discord). « Comme la session » garde la fréquence du DAW si le périphérique l'accepte. |
| Buffer | Tampon entre le DAW et le périphérique. Auto = 30 ms. Monter à 60 ou 120 ms si des coupures apparaissent sur une machine chargée. |
| Flux diffusé | Si plusieurs instances de streamm sont ouvertes : laquelle part vers le stream (par défaut la dernière activée). |
| Canaux | Stéréo, ou toutes les voies du bus (jusqu'à 8) vers un périphérique multicanal. |
| Réglages avancés | Latence mesurée, correction d'horloge, coupures, resynchronisations. |

OBS et Discord appliquent ensuite leurs propres traitements et codecs (Opus, AAC…) : streamm ne peut pas les contourner.

## AAX (Pro Tools)

Le fichier `streamm.aaxplugin` est compilé avec le SDK AAX fourni par JUCE 8, **mais il n'est pas signé PACE**.
La version normale de Pro Tools refuse un AAX non signé ; il se charge dans **Pro Tools Developer** (fourni par Avid
aux développeurs AAX inscrits). Pour le signer :
1. Compte développeur AAX : developer.avid.com/aax.
2. Accès aux outils PACE Eden (wraptool) demandé à PACE, compte PACE et « wrap config GUID ».
3. iLok branché, puis `scripts/sign-aax.ps1` (Windows) ou `scripts/sign-aax-mac.sh` (Mac).

## Désinstaller
- Windows : Paramètres → Applications → streamm. VB-CABLE se désinstalle avec son propre installateur VB-Audio.
- Mac : supprimer les fichiers listés plus haut, puis `sudo rm -rf "/Library/Audio/Plug-Ins/HAL/streamm Audio.driver"`
  et `sudo killall coreaudiod`.

## En cas de problème
- « Moteur non installé » : relancer l'installateur (le plugin cherche le moteur à l'emplacement ci-dessus).
- « Aucun périphérique virtuel » : VB-CABLE n'est pas installé (Windows) ou « streamm Audio » n'est pas chargé (Mac : redémarrer).
- Son haché : passer le Buffer à 60 ms ; vérifier dans Réglages avancés le compteur de coupures.
