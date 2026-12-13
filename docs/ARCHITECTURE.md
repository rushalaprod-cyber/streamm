# Architecture de streamm v1

## Plugin (thread audio du DAW)
- Le buffer du DAW n'est **jamais réécrit** : streamm lit l'entrée et la laisse passer (latence déclarée 0, test bit-exact).
- `processBlock` : mesure crête / RMS, puis copie des voies (×niveau du stream, fondu de 10 ms à l'activation et à la coupure)
  dans un tampon préalloué, puis dans l'anneau de la mémoire partagée. Aucun verrou, aucune allocation (vérifié par un
  compteur d'allocations), aucun appel système en dehors de l'horloge monotone. Précision simple et double acceptées.
- Le reste (connexion à la mémoire partagée, démarrage du moteur, nom de piste) se fait sur le thread des messages.

## Transport (core/)
- Un bloc de mémoire partagée nommé (`Local\streamm.v1` sous Windows, `/streamm.v1` POSIX), créé par le premier
  processus qui l'ouvre (plugin ou moteur), donc aucun ordre de démarrage imposé.
- 16 emplacements (instances), chacun un anneau SPSC de 32768 trames × 8 voies en float 32 bits, positions 64 bits
  monotones. L'émetteur n'attend jamais : si le moteur est absent ou en retard, les données les plus anciennes sont
  écrasées. Le lecteur détecte qu'il a été dépassé (garde de 4160 trames) et se resynchronise au lieu de jouer du son abîmé.
- Identification : PID + jeton aléatoire par instance, génération incrémentée à chaque changement de format ; un
  emplacement laissé par un DAW planté est récupéré (processus mort).
- Battement de cœur du moteur (100 ms) : le plugin sait si le moteur tourne et le relance sinon (au plus toutes les 8 s).

## Moteur (engine/ + core/StreamPipeline)
- Choisit le flux (dernière instance activée, ou celle choisie dans le plugin) et le périphérique de sortie (requête du
  plugin, sinon le premier périphérique virtuel trouvé ; **jamais** les haut-parleurs par défaut).
- Windows : WASAPI partagé (« Windows Audio »). macOS : CoreAudio. Blocs de ~10 ms.
- Conversion de fréquence : sinc fenêtré Kaiser (β = 9), 96 coefficients à 1:1 / en montée, allongés en descente
  (jusqu'à 384 à 192 → 48 kHz), 512 phases interpolées. Mesuré : SNR 117 à 136 dB, réponse plate à ±0,001 dB jusqu'à 20 kHz,
  anti-repliement > 120 dB.
- Horloges indépendantes (carte son du DAW ≠ périphérique virtuel) : le remplissage est lissé (deux filtres de 1 s),
  la cible est verrouillée sur le remplissage naturel après 3 s, puis un régulateur PI (±0,5 % max) ajuste le rapport de
  conversion. Résultat : la hauteur ne bouge que de la dérive réelle (quelques dizaines de ppm), sans transitoire.
- Coupure (le DAW n'a pas livré à temps) : silence, compteur, reprise quand le tampon est de nouveau à la cible.
- Démarrage automatique par le plugin (`--auto`), instance unique, icône de notification / barre des menus,
  arrêt automatique 5 min après la fermeture de la dernière instance, réglages mémorisés.

## Périphériques virtuels
- Windows : créer un vrai pilote audio demande un pilote noyau signé par Microsoft (certificat EV + attestation) :
  hors de portée d'une V1. streamm utilise **VB-CABLE** (éprouvé, redistribuable tel quel, voir licences).
- macOS : **BlackHole v0.7.2** (pilote HAL éprouvé, GPL-3.0) compilé en universel sous le nom « streamm Audio ».
