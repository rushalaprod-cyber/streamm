# streamm

Plugin de streaming audio de la suite de rush (JUCE 8.0.12, C++17, CMake 3.22+). VST3 (Windows, macOS), AAX
(Windows, macOS, signature PACE à faire), AU (macOS). Nom toujours écrit en minuscules. Dépôt **privé**.

On insère streamm sur le master, on clique sur ON AIR, et le son de la session part vers OBS, Discord ou toute
application qui accepte un périphérique audio, sans toucher au routage du DAW ni au pilote de la carte son.

```
DAW ─► plugin streamm (insert master, passe le son tel quel, latence 0)
         │  copie du signal, sans verrou ni allocation (mémoire partagée, buffer circulaire lock-free)
         ▼
     streamm Engine (application en arrière-plan, démarrée par le plugin)
         │  conversion de fréquence haute qualité + compensation de dérive d'horloge
         ▼
     périphérique virtuel : VB-CABLE (Windows) / « streamm Audio » (macOS, BlackHole renommé)
         ▼
     OBS, Discord, …
```

Installation et utilisation : [`docs/INSTALLATION.md`](docs/INSTALLATION.md).
Architecture : [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md). Tests réellement passés : [`docs/TESTS.md`](docs/TESTS.md).
Limites connues : [`docs/LIMITES.md`](docs/LIMITES.md). Licences : [`docs/LICENCES-TIERS.md`](docs/LICENCES-TIERS.md).

## Compiler

```
cmake -B build -DCMAKE_BUILD_TYPE=Release          # Windows : -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target streamm_VST3 streamm_AAX streammEngine   # Mac : + streamm_AU
build/streammCoreTests                                       # transport, convertisseur, moteur
build/streammHostTest_artefacts/Release/streammHostTest      # le VST3 compilé dans un hôte VST3 réel
build/streammUiTest_artefacts/Release/streammUiTest          # allocations + captures de l'interface
```
JUCE 8.0.12 est pris dans `external/JUCE-8.0.12` s'il existe, sinon téléchargé (FetchContent).
GitHub Actions (`.github/workflows/build.yml`) compile et teste Linux, Windows et macOS, puis construit les installateurs.

## Organisation

| Dossier | Contenu |
|---|---|
| `core/` | sans JUCE : protocole de mémoire partagée, émetteur (thread audio), convertisseur de fréquence, moteur de lecture |
| `plugin/` | le plugin (processeur + interface) |
| `engine/` | l'application moteur (fenêtre, icône de notification, choix du périphérique) |
| `tests/` | tests automatisés (cœur, hôte VST3, interface) |
| `installer/` | installateur Windows (Inno Setup), paquet macOS, construction du périphérique « streamm Audio » |
| `scripts/` | signature AAX (PACE wraptool) |
| `modules/eco_skin` | module de l'écosystème (copie de rushalaprod-cyber/ecosysteme, comme dans venom) |
