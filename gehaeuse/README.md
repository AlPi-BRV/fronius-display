# Gehäuse für das 5"-Display (3D-Druck)

Gehäuse für das **Elecrow CrowPanel 5.0" (DIS07050H, V3.0)** – mit Ständer für den Schreibtisch
und Wandhalterung. **Ohne Schrauben und ohne Kleber:** Die Platine sitzt auf konischen Zapfen,
der Deckel klemmt sich darauf. Ständer und Wandhalterung werden über eine Schwalbenschwanz-Führung
von oben in den Deckel geschoben.

Gedruckt und getestet auf einem Bambu Lab P2S mit PLA.

**Für beide Richtungen:** Das USB-Kabel kann links oder rechts herauskommen – dasselbe Gehäuse,
kein Umbau, keine zweite Druckdatei (siehe [USB links oder rechts](#usb-links-oder-rechts)).

![Display im Gehäuse auf dem Ständer](gehaeuse.jpg)

## Dateien

| Datei | Teil | Liegt beim Druck auf |
|---|---|---|
| `5zoll-schale.stl` | Vorderteil mit Sichtfenster | der Sichtseite |
| `5zoll-deckel.stl` | Rückdeckel mit Nut | der Außenseite (Nut unten) |
| `staender.stl` | Ständer, 15° geneigt | der Grundplatte |
| `wandplatte.stl` | Wandhalterung | der Rückseite |
| `5zoll-alle-teile-p2s.3mf` | Alle vier Teile fertig auf einer Platte (Bambu Studio, P2S, 0,4-mm-Düse) | – |
| `gehaeuse-5zoll.py` | Quelle (build123d), alle Maße als Parameter | – |

Alles druckt **ohne Stützen**. Gedruckt mit PLA, 0,2 mm Schichthöhe (Standard-Profil),
2 Wänden, 15 % Füllung auf der texturierten PEI-Platte. Die Platte vorher sauber machen –
die Sichtseite der Schale liegt unten. Kompletter Satz auf einer Platte ca. 3 Stunden.

Für Bambu-Drucker liegt die fertige Platte als `5zoll-alle-teile-p2s.3mf` bei. Andere Drucker:
die vier STL-Dateien im eigenen Slicer anordnen.

## Wichtig: Hülsen im Deckel nacharbeiten

Die vier Hülsen im Deckel sind bewusst stramm. **Vor dem Zusammenbau jede Hülse mit einem
2-mm-Bohrer von Hand (ohne Maschine) etwas nacharbeiten**, sonst lässt sich der Deckel nicht
ganz aufdrücken. Danach hält der Deckel sicher und lässt sich trotzdem wieder abnehmen.

## Zusammenbau

1. Display mit dem Glas nach unten in die Schale legen – die vier Zapfen gehen durch die
   Befestigungslöcher der Platine.
2. Deckel auflegen, die Hülsen über die Zapfen setzen und gleichmäßig an allen vier Ecken andrücken.
3. Gerät von oben auf den Ständer bzw. die Wandhalterung schieben, bis es auf dem Absatz aufsitzt.

**Wandhalterung:** mit 2 Holzschrauben (4 mm, Senkkopf) an die Wand schrauben – die Köpfe
liegen bündig in der Führung.

## USB links oder rechts

Das Gehäuse passt für **beide Richtungen, ohne Umbau**. Die Führung im Deckel ist oben und unten
offen, Ständer und Wandhalterung greifen also in beiden Lagen. Soll das Kabel auf der anderen
Seite herauskommen:

1. Gerät um 180° gedreht auf Ständer oder Wandhalterung schieben.
2. In den Einstellungen unter *Anzeige → Ausrichtung* „Gedreht 180°“ wählen – das Bild steht
   wieder richtig herum.

**Tipp:** Ein USB-C-Winkeladapter (90°) hält das Kabel eng am Gehäuse. Ein gerader Stecker steht
sonst rund 4 cm zur Seite ab.

Die SD-Karte bleibt durch den Ausschnitt in der Seitenwand erreichbar.

## Maße

Gehäuse außen ca. 143 × 85 × 24 mm. Auf dem Ständer ist die Oberkante ca. 10 cm hoch.

## Eigene Anpassungen

`gehaeuse-5zoll.py` erzeugt alle Dateien neu (`pip install build123d`, dann
`python3 gehaeuse-5zoll.py <Zielordner>`). Oben im Skript stehen alle Maße als Parameter,
z. B. `INTF` für die Klemmung der Hülsen, `TILT` für die Neigung des Ständers.

Ein Gehäuse für das 7"-Display gibt es noch nicht.
