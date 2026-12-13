# Limites connues de streamm v1

- **Scénario complet non encore vérifié sur une vraie machine** (Pro Tools / FL Studio + OBS / Discord) : voir `TESTS.md`
  pour ce qui a réellement tourné. La CI n'a ni carte son ni OBS.
- **AAX non signé PACE** : se charge seulement dans Pro Tools Developer tant que la signature n'est pas faite (iLok + compte PACE).
- **Rien n'est signé** (Windows Authenticode, Apple Developer ID / notarisation) : avertissements SmartScreen / Gatekeeper.
- Windows : pas de pilote audio propre à streamm (il faudrait un pilote noyau signé par Microsoft) ; VB-CABLE est utilisé.
  Un seul VB-CABLE gratuit existe : s'il sert déjà à autre chose, choisir un autre périphérique dans le plugin.
- macOS : le pilote « streamm Audio » est signé ad hoc. À vérifier sur un Mac récent qu'il se charge depuis le .pkg ;
  sinon une signature Developer ID sera nécessaire.
- Logic Pro : l'AU est compilé et validé par `auval`, mais Logic peut héberger les AU dans un processus isolé (sandbox)
  qui n'a pas accès à la mémoire partagée POSIX : non testé.
- Fréquences de session prises en charge : 32 ; 44,1 ; 48 ; 64 ; 88,2 ; 96 ; 176,4 ; 192 kHz (autres : signalé, silence).
- Jusqu'à 16 instances et 8 voies par instance. Le périphérique virtuel macOS est en stéréo (2 voies).
- La fréquence et le format vus par OBS / Discord sont ceux du périphérique virtuel dans le système
  (Windows : Panneau de configuration Son → CABLE Input → Format par défaut ; macOS : Configuration audio et MIDI).
