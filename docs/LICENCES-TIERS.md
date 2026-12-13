# Licences des composants tiers

**Aucune licence n'a été choisie pour streamm.** Dépôt et builds privés : ce fichier liste les faits et les obligations
à connaître avant toute publication ou distribution. Décisions à prendre par rush.

| Composant | Version | Licence | Ce que ça implique |
|---|---|---|---|
| JUCE (modules) | 8.0.12 | AGPLv3 **ou** licence commerciale JUCE 8 | Distribuer streamm demande soit de publier tout son code sous AGPLv3, soit une licence commerciale JUCE (même point ouvert que pour venom). |
| SDK VST3 (dans JUCE) | 3.8 | MIT | Mention de copyright à garder. |
| SDK AAX (dans JUCE 8) | voir `JUCE/modules/juce_audio_plugin_client/AAX/SDK/LICENSE.txt` | licence Avid | Distribuer un AAX demande le compte développeur Avid et la signature PACE. |
| VB-CABLE (Windows) | Driver Pack téléchargé par la CI sur vb-audio.com | Donationware VB-Audio | Redistribution « telle quelle » autorisée par VB-Audio si l'origine est citée (www.vb-cable.com) et la mention « VB-CABLE is a donationware, all participations are welcome » présente. **Usage professionnel : licence à payer** à VB-Audio. Source : https://vb-audio.com/Services/licensing.htm |
| BlackHole (macOS, renommé « streamm Audio ») | v0.7.2 | GPL-3.0, Existential Audio | Le pilote est compilé sans modification du code (seuls les noms sont définis). Distribuer le binaire impose de fournir le code source correspondant (lien et commit écrits dans `BlackHole-SOURCE.txt`). Le README de BlackHole indique qu'une licence est demandée pour les projets non GPL-3.0 : **à régler avec Existential Audio avant une distribution publique**. |
| `modules/eco_skin` | copie de l'écosystème de rush | code de rush | Pas de tiers. |
| pluginval (tests seulement) | dernière version | GPL-3.0 | Utilisé par la CI, jamais distribué. |
