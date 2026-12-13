# Tests de streamm v1 : ce qui a réellement tourné

Chaque vérification affiche « ok » ou « ECHEC » ; chaque programme rend 1 si une seule échoue. Aucun test masqué ni désactivé.

| Plateforme | Machine | Résultat |
|---|---|---|
| Linux x86_64 | conteneur cloud, GCC 13.3, CMake 3.28, xvfb, 13 déc. 2026 | `streammCoreTests` **63/63**, `streammHostTest` **46/46**, `streammUiTest` **4/4**, pluginval niveau 8 **SUCCESS** |
| Windows x64 | GitHub Actions windows-2022, MSVC 2022, 13 déc. 2026 | `streammCoreTests` **63/63**, `streammHostTest` **46/46**, `streammUiTest` **4/4**, pluginval niveau 8 **SUCCESS**, moteur `--selftest` ok, AAX compilé (non signé), installateur Inno Setup construit |
| macOS universel (arm64 + x86_64) | GitHub Actions macos-latest, Xcode 26.6, 13 déc. 2026 | `streammCoreTests` **63/63**, `streammHostTest` **46/46**, `streammUiTest` **4/4**, pluginval niveau 8 **SUCCESS**, `auval -v aufx Stmm Rush` **AU VALIDATION SUCCEEDED**, moteur `--selftest` ok (CoreAudio), VST3 / moteur / pilote « streamm Audio » universels (lipo), AAX compilé (non signé), .pkg construit. Le pilote n'a pas pu être chargé sur le runner (pas d'installation système) : à vérifier sur le Mac de rush |
| Scénario réel (DAW + périphérique virtuel + OBS / Discord) | PC / Mac de rush | **pas encore fait** — `streammLoopTest` est prêt pour ça |

## streammCoreTests (transport, convertisseur, moteur ; sans DAW ni carte son)
- Transport **bit-exact** 1, 2 et 8 voies, blocs aléatoires de 1 à 4096 trames, 30 s : 0 échantillon faux, 0 perte ; crêtes de 4,0 (+12 dBFS) transmises sans écrêtage.
- 16 instances simultanées, flux distincts, sans mélange ; 17e refusée proprement ; flux d'un DAW planté récupéré ; flux libérés à la fermeture.
- Émetteur sans moteur pendant 1 min : 0 allocation, 0,016 % d'un cœur, pire bloc 44 µs (aucun blocage).
- Lecteur dépassé par l'émetteur : détecté (resynchronisation au lieu de son abîmé).
- Convertisseur 44,1 / 48 / 88,2 / 96 / 176,4 / 192 kHz → 48 et 44,1 kHz : SNR 117,6 à 136,5 dB, gain ±0,0000 dB ;
  anti-repliement 192 → 48 kHz : 125 dB ; réponse 20 Hz à 20 kHz à ±0,001 dB avec correction d'horloge.
- Moteur, 11 cas (fréquences, écarts d'horloge de -150 à +300 ppm, blocs DAW de 128 à 4096, blocs variables façon FL Studio) :
  0 coupure, 0 resynchronisation, 0 clic, SNR minimal ≥ 100 dB sur chaque fenêtre de 20 ms, 0 allocation, CPU 0,5 à 2 %.
- Session d'1 h simulée (+95 ppm) : 0 coupure, 0 clic, SNR min 111 dB, correction convergée (+100 ppm), latence stable.
- Moteur relancé pendant que le plugin tourne, streaming coupé / relancé, DAW en pause, plugin retiré puis réinséré à 96 kHz : reprise automatique à chaque fois.
- Deux vrais processus (plugin / moteur) : 144 000 échantillons reçus en temps réel, 0 faux.

## streammHostTest (le streamm.vst3 compilé, chargé par l'hôte VST3 de JUCE)
- 44,1 à 192 kHz : signal du DAW inchangé (bit-exact, crête +2,9 dBFS non écrêtée), latence déclarée 0,
  flux reçu = signal du master (bit-exact après le fondu de 10 ms), CPU du plugin ≤ 0,14 % d'un cœur.
- Deux instances, niveau -6 dB appliqué au stream seulement, sortie du moteur SNR 136,8 dB, streaming OFF/ON sans toucher le DAW,
  état sauvegardé et relu, interface ouverte, flux libérés.

## streammUiTest (sources du plugin compilées directement)
- 0 allocation dans `processBlock` (float et double, changement de niveau, ON/OFF, canaux) ; captures de l'interface.

## streammLoopTest (à lancer sur une vraie machine, après installation)
Un DAW simulé joue un sinus dans le streamm.vst3 installé, le moteur démarre tout seul, et le programme enregistre l'autre côté
du périphérique virtuel (« CABLE Output » / « streamm Audio ») comme OBS : coupures, clics, SNR et hauteur sur toute la durée.
