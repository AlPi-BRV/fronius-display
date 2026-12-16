# Hinweise für Claude (und andere Mitarbeitende)

## Lizenz – bitte unbedingt beachten

Dieses Projekt steht unter der **PolyForm Noncommercial License 1.0.0** (siehe `LICENSE`).
Versionen bis einschließlich v0.2.1 wurden unter MIT veröffentlicht, ab v0.2.2 gilt PolyForm Noncommercial.

Regeln:

- **Die Lizenz nicht ändern** und nicht wieder auf MIT, GPL o. Ä. zurückstellen – nur auf ausdrücklichen Wunsch des Inhabers (AlPi-BRV).
- `LICENSE` nicht kürzen, umformulieren oder durch eine andere Lizenz ersetzen. Die erste Zeile `Required Notice: …` muss erhalten bleiben.
- README: Badge und Abschnitt „Lizenz“ müssen PolyForm Noncommercial nennen. Keine Hinweise auf „MIT“ als aktuelle Lizenz einfügen.
- **Jede neue Quelldatei** (`src/`, `tools/`, …) bekommt oben diesen Kopf:
  ```
  // SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
  // Copyright (c) 2026 AlPi-BRV – https://github.com/AlPi-BRV/fronius-display
  ```
  (in Python/Shell mit `#` statt `//`, bei Python nach der Shebang-Zeile).
  Ausnahme: automatisch erzeugte Dateien wie `src/fonts.h` (enthält die Schrift Inter, SIL Open Font License).
- **Neue Bibliotheken/Abhängigkeiten** nur, wenn ihre Lizenz mit PolyForm Noncommercial vereinbar ist
  (z. B. MIT, BSD, Apache-2.0, OFL). **Keine GPL/LGPL/AGPL-Bibliotheken** ohne Rücksprache – sie würden
  eine offene Lizenz für das ganze Projekt erzwingen. Neue Bibliotheken im README-Abschnitt „Lizenz“ ergänzen.
- Keinen fremden Code (z. B. aus Foren oder anderen Repos) einkopieren, dessen Lizenz unklar ist.
- Beim Veröffentlichen eines Releases die Lizenz-Hinweise prüfen.

## Commits

- Commit-Nachrichten **ohne** `Claude-Session:`-Zeile (die Links wären öffentlich sichtbar). `Co-Authored-By` darf bleiben.
