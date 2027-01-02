# Display für Fronius

[![License: PolyForm Noncommercial](https://img.shields.io/badge/license-PolyForm%20Noncommercial%201.0.0-blue)](LICENSE)
[![Buy me a coffee](https://img.shields.io/badge/Buy%20me%20a%20coffee-%E2%98%95-yellow)](https://buymeacoffee.com/alpi_brv)
[![PayPal](https://img.shields.io/badge/PayPal-Spenden-00457C?logo=paypal)](https://paypal.me/AlPiBRV)

<a href="https://buymeacoffee.com/alpi_brv"><img src="docs/images/coffee.png" alt="Buy me a coffee" width="200"></a>
<a href="https://paypal.me/AlPiBRV"><img src="docs/images/paypal.png" alt="Coffee via PayPal" width="200"></a>

Eigenständiges Touch-Display für **Fronius-Wechselrichter** (getestet mit GEN24 und SnapINverter mit Datenmodul) –
auf einem günstigen ESP32-S3-Display, ohne ioBroker, Home Assistant oder Server.
Das Display holt sich die Werte per WLAN direkt vom Wechselrichter (Fronius Solar API).

> **Kein offizielles Produkt von Fronius.** Bei Fragen zum Display bitte hier im
> Repository ein Issue anlegen, nicht bei Fronius. Nutzung auf eigene Gefahr.

💬 **Diskussion:** [Thread im Photovoltaikforum](https://www.photovoltaikforum.com/thread/265604-eigenst%C3%A4ndiges-touch-display-f%C3%BCr-fronius-gen24-open-source-ohne-server/)

> **Status: Version 1.0.** Läuft im Dauerbetrieb auf dem 5" an einem Symo GEN24 mit
> BYD-Batterie und zusätzlichem Hoymiles-Wechselrichter.
>
> **Getestet mit:** GEN24 (auch zwei Stück) sowie SnapINverter mit Datenmodul (Datamanager) als weitere
> Wechselrichter – z. B. 1× GEN24 + 3× Symo. Danke an die Tester im Photovoltaikforum!

📋 **Änderungen je Version:** [CHANGELOG.md](CHANGELOG.md)

## Installation

1. Display per USB-C anschließen.
2. **[Web-Installer öffnen](https://alpi-brv.github.io/fronius-display/)** in Chrome oder Edge.
3. Den Knopf für **deine Größe** klicken (5" oder 7"), Anschluss wählen – fertig.

Danach öffnet das Display die Einstellungen: WLAN wählen, im Reiter **Fronius** die IP
des Wechselrichters eintragen, *Speichern*.

## Bilder

![Energiefluss](docs/images/energiefluss.jpg)

*Startseite auf dem 5" – Energiefluss und Tageswerte*

| Große Zahlen – Auge antippen | Verlauf – Tag |
|---|---|
| ![Große Zahlen (Auge in der Kopfzeile)](docs/images/grosse-zahlen.jpg) | ![Verlauf – Tag](docs/images/verlauf-tag.jpg) |

| Photovoltaik | Netz mit Phasen |
|---|---|
| ![Photovoltaik](docs/images/pv.jpg) | ![Netz mit Phasen](docs/images/netz.jpg) |

| Batterie | Verbraucher |
|---|---|
| ![Batterie](docs/images/batterie.jpg) | ![Verbraucher](docs/images/verbraucher.jpg) |

<details>
<summary>Verlauf: Woche, Monat, Jahr, Gesamt (Bilder)</summary>

| Woche | Monat |
|---|---|
| ![Woche](docs/images/verlauf-woche.jpg) | ![Monat](docs/images/verlauf-monat.jpg) |

| Jahr | Gesamt |
|---|---|
| ![Jahr](docs/images/verlauf-jahr.jpg) | ![Gesamt](docs/images/verlauf-gesamt.jpg) |

</details>

<details>
<summary>Einstellungen und Info (Bilder)</summary>

| Fronius | Weitere Wechselrichter |
|---|---|
| ![Fronius](docs/images/einstellungen-fronius.jpg) | ![Weitere Wechselrichter](docs/images/weitere-wr.jpg) |

| WLAN | IP |
|---|---|
| ![WLAN](docs/images/wlan.jpg) | ![IP](docs/images/ip.jpg) |

| Anzeige | System |
|---|---|
| ![Anzeige](docs/images/anzeige.jpg) | ![System](docs/images/system.jpg) |

| Nachtschaltung | SD-Karte |
|---|---|
| ![Nachtschaltung](docs/images/nachtschaltung.jpg) | ![SD-Karte](docs/images/sd-karte.jpg) |

| Info | |
|---|---|
| ![Info](docs/images/info.jpg) | |

</details>

## Funktionen

- **Energiefluss** wie in Solar.web: PV, Verbraucher, Netz und Batterie als Segmentringe
  um den Wechselrichter; Pfeile (oder auf Wunsch laufende Punkte) zeigen die Flussrichtung
- **Antippen öffnet Details:**
  - PV – Aufteilung je Wechselrichter (z. B. GEN24 + zusätzlicher Wechselrichter
    über Fronius Smart Meter oder weitere Fronius per IP)
  - Netz – Phasen L1–L3 mit Spannung, Strom, Leistung, Frequenz
  - Batterie – Ladestand, Lade-/Entladeleistung, noch entnehmbare Energie, „leer in ca. …“ /
    „voll in ca. …“. Beim GEN24 werden Entladegrenze (min_soc) und Zustand der Batterie (SOH)
    automatisch berücksichtigt: nutzbar = Kapazität × SOH × (Ladestand − Entladegrenze)
  - Verbraucher – Haus und Heizstab (Ohmpilot) getrennt; eine Wallbox (Wattpilot) ist bisher
    im Hausverbrauch enthalten
- **Tageswerte:** PV-Ertrag, Verbrauch, Netzbezug, Einspeisung, Batterie geladen,
  Autarkie, Eigenverbrauch – aus den Zählerständen von Wechselrichter und Smart Meter
  selbst berechnet (der GEN24 liefert keine Tageswerte). Stimmen auch, wenn das Display
  zwischendurch aus war
- **Weitere Fronius-Wechselrichter (optional, bis zu 4):** Hat die Anlage mehrere Fronius-Wechselrichter
  (z. B. GEN24 mit Batterie und Smart Meter, dazu weitere GEN24 oder Symo mit eigenem Datamanager),
  können im Reiter Fronius bis zu 4 weitere per IP eingetragen werden – insgesamt also 5.
  Mehr wird es nicht geben – siehe [Mehrere Fronius-Wechselrichter](#mehrere-fronius-wechselrichter)
- **Eigene Namen für die Wechselrichter:** z. B. „Garage“ oder „Dach Süd“ statt „Wechselrichter 2“ –
  per Bildschirmtastatur, höchstens 16 Zeichen; leer lassen = „Wechselrichter 1 … 5“
- **Verlauf auf SD-Karte:** Mit eingesteckter microSD erscheint neben dem Zahnrad ein
  Balken-Symbol – Tageskurve (PV, Verbrauch, Ladestand) sowie Woche, Monat, Jahr und Gesamt als Balken,
  jeweils mit Summen und Autarkie. Siehe [Verlauf (SD-Karte)](#verlauf-sd-karte)
- **Große Zahlen (ab 1.0):** Das **Auge** in der Kopfzeile schaltet auf vier große Kacheln um –
  Erzeugung, Verbrauch, Netz und Batterie (mit entnehmbarer Energie), auch aus der Entfernung gut
  ablesbar. Antippen einer Kachel öffnet wie gewohnt die Details. Nochmal auf das Auge tippen bringt
  den Energiefluss zurück; die gewählte Ansicht bleibt auch nach einem Neustart
- **Info-Seite:** Taste **i** oben rechts zwischen Uhrzeit und WLAN-Symbol – Firmware-Version,
  Urheber, Lizenz, Projektseite sowie Laufzeit, Display-IP, WLAN-Stärke, freier Speicher und SD-Karte
- **Ausrichtung wählbar:** USB-Anschluss links oder rechts (Drehung um 180°) –
  wirkt sofort, Bild und Touch drehen sich mit
- **Einrichtung komplett am Display:** WLAN, feste IP oder DHCP, IP des Wechselrichters,
  PV-Leistung (kWp, Vollausschlag des PV-Rings), Batteriekapazität (für die Restzeit; ein
  eingetragener Wert hat Vorrang vor dem vom Speicher gemeldeten, z. B. bei geänderter
  BMS-Parametertabelle)
- **Updates über WLAN** und Installation im Browser – wie beim
  [Violet Pool-Display](https://github.com/AlPi-BRV/violet-display)
- Nach 5 Minuten ohne Berührung wahlweise abdimmen oder ganz schwarz (Einstellungen → Helligkeit & Kontrast); bei einer Störung bleibt das Fehlerbild gedimmt sichtbar. Detail- und Einstellungsseiten schließen sich nach 1 Minute
- **Nachtschaltung:** in einem Zeitfenster (z. B. 0:00–6:30 Uhr) höchstens 10 % oder 20 % Helligkeit
  oder ganz aus (Einstellungen → System → Nachtschaltung). Bei „Aus“ leuchtet das Display nach
  Berührung mit 20 % auf
- **Netzladung:** Wird die Batterie auch aus dem Netz geladen (z. B. nachts mit dynamischem Tarif
  oder bei einer Zwangsladung), unter Einstellungen → Anzeige → Netzladung „Ja“ wählen. Dann zählt
  die Ladung aus dem Netz nicht als Hausverbrauch, und die Autarkie wird ohne den Netzstrom für die
  Batterie gerechnet. Auf der Netz-Seite steht zusätzlich „davon in die Batterie“, auf der
  Verbraucher-Seite „Netzbezug Haus“ (Netzbezug ohne die Ladung der Batterie)
- **Ersatzstrom (Notstrom):** Meldet der Wechselrichter Ersatzstrombetrieb, steht oben rot
  „ERSATZSTROM“, und statt „Heute“ zeigt die Startseite die Last je Phase mit Ampel
  (grün / orange ab 80 % / rot ab der Grenze), den Ladestand und wie lange die Batterie bei der
  jetzigen Last noch reicht. Die Netz-Seite zeigt dann Spannung, Strom und Leistung je Phase am
  Wechselrichter. Damit das
  Display im Ernstfall läuft, müssen WLAN und Router mit Strom versorgt sein (Ersatzstromkreis oder USV)
- **Einstellungen für Ersatzstrom (ab 1.0)** unter Einstellungen → Anzeige → Ersatzstrom. Reserve und
  Warnlimit liefert die Solar API nicht, deshalb bitte die Werte vom Wechselrichter (Notstrom) abschreiben:
  - **Reserve** – so weit entlädt der Wechselrichter die Batterie im Normalbetrieb. „Noch entnehmbar“ und
    die Restzeit rechnen dann bis zur Reserve. Im Ersatzstrom ist sie frei, dann gilt die Entladegrenze
    des Speichers
  - **Warnlimit** – ab diesem Ladestand wird die Anzeige im Ersatzstrom orange
  - **Grenze je Phase** – für die Ampel (Standard 2,0 kW, z. B. GEN24 6.0 ≈ 2 kW je Phase – Datenblatt des
    eigenen Wechselrichters beachten)

  Meldet der Wechselrichter, dass Notstrom eingerichtet ist, und es ist keine Reserve eingetragen,
  erinnert die Batterie-Seite daran
- **Störungen auf einen Blick:** Ist das WLAN weg, erscheint ein großes durchgestrichenes WLAN-Symbol,
  antwortet der Wechselrichter nicht, das durchgestrichene Wechselrichter-Symbol. Veraltete Werte werden
  so lange ausgeblendet. Das Display verbindet sich selbst neu – auch wenn der Router nach einem
  Stromausfall später hochfährt.

### Bewusst nicht geplant

Einbindung weiterer Geräte (Tasmota, Shelly, Lesekopf, Wallbox/Wattpilot …), Wetter, Prognosen, Cloud-Dienste.
Das Display spricht nur mit dem Fronius-Wechselrichter (auf Wunsch zusätzlich mit bis zu 4 weiteren
Fronius per IP – mehr nicht, eine ruhige Anzeige geht vor) – dafür ohne Server und ohne Internet für den Betrieb. Das hilft gerade beim
Stromausfall: Cloud und App sind dann oft weg, das Display zeigt weiter alles an.

## Wie die Tageswerte entstehen

Der GEN24 liefert keine Tageswerte (`E_Day` ist leer). Das Display rechnet selbst:

| Wert | Quelle | Genauigkeit |
|---|---|---|
| Netzbezug, Einspeisung | Zählerstände des Smart Meters am Netzanschluss | genau |
| Weitere Wechselrichter (z. B. Hoymiles) | Zählerstand ihres Smart Meters | genau |
| Verbrauch, Autarkie | Zähler: Wechselrichter + weitere WR + Bezug − Einspeisung | genau |
| PV des Fronius (alle Strings), Batterie geladen/entladen | Zähler des Wechselrichters (GEN24, `/components/readable`) | genau |
| Weitere Fronius-Wechselrichter (IP eingetragen) | ihr Zähler `E_Total` | genau |
| PV, falls die Zähler fehlen | Tageswert `E_Day` (SnapINverter), sonst Leistung × Zeit, solange das Display läuft | Näherung |
| Netzladung der Batterie (nur bei „Netzladung: Ja“) | Leistung × Zeit, solange das Display läuft | Näherung |

Die Stände des Tagesbeginns werden alle 5 Minuten im Flash gesichert und überstehen
Stromausfall, Neustart und Updates. Die zählerbasierten Werte stimmen auch, wenn das
Display zwischendurch aus war; bei den Näherungswerten fehlt die Zeit ohne Strom.
Startet das Display mitten am Tag zum ersten Mal, zeigt „Heute“ die Werte *seit* dieser Uhrzeit.

**Bekannte Abweichung:** Lädt die Batterie am GEN24 auch mit Strom aus einem anderen Wechselrichter, zählt das
zurzeit als Hausverbrauch – der Verbrauch ist dann etwas zu hoch (bei einem Tester etwa 0,5 kWh am Tag).
Eine Korrektur ist geplant.

## Verlauf (SD-Karte)

Ab 0.3.0 schreibt das Display einen Verlauf auf eine **microSD-Karte** im Steckplatz des CrowPanels.
Empfohlen: **microSDHC bis 32 GB, formatiert mit FAT32** (größere Karten sind meist exFAT – bitte am PC
auf FAT32 umformatieren). Am besten eine **Markenkarte** nehmen. Die Karte am besten bei ausgeschaltetem Display einstecken oder entnehmen;
eingesteckt im laufenden Betrieb: *Einstellungen → System → SD-Karte → Karte einbinden*.

**Bisher getestete Karten:**

| Karte | Größe | Ergebnis |
|---|---|---|
| SanDisk | – | ✅ läuft |
| No-Name | 32 GB | ✅ läuft |
| Samsung | 16 GB | ✅ läuft bisher (Rückmeldung eines Testers) |
| Intenso | 4 GB | ✅ läuft bisher (Rückmeldung eines Testers) |
| No-Name „PRO PLUS – Smart Card“ (rote Verpackung „Memory Card“, **nicht** Samsung PRO Plus) | 8 GB | ❌ steigt nach kurzer Zeit aus, auch frisch formatiert |

**Karte formatieren** legt FAT32 neu an und löscht dabei nach Rückfrage **alle** Daten auf der Karte, auch den
Verlauf. Das hilft bei Karten, die sich nicht einbinden lassen (z. B. exFAT, leer oder unlesbar) oder Fehler melden.

**Anzeige:** Balken-Symbol neben dem Zahnrad (nur mit Karte sichtbar).

- **Tag** – Kurve über 24 Stunden: PV als Fläche, Verbrauch als Linie, Ladestand der Batterie (rechte Skala)
- **Woche / Monat / Jahr / Gesamt** – Balken für PV-Ertrag und Verbrauch
- Rechts jeweils die Summen: PV-Ertrag, Verbrauch, Netzbezug, Einspeisung, Batterie, Autarkie, Eigenverbrauch;
  in der Tagesansicht ab 1.0 auch der niedrigste und höchste Ladestand
- Mit **<** und **>** blättern, Tipp auf den Zeitraum springt zurück zu heute, Tipp auf einen Balken öffnet
  den Tag, den Monat bzw. das Jahr darunter

**Dateien** – reiner Text (Trennzeichen `;`, Dezimalkomma), lassen sich am PC direkt mit Excel oder LibreOffice öffnen:

| Datei | Inhalt |
|---|---|
| `/verlauf/tage.csv` | ein Satz je Tag: PV, Verbrauch, Netzbezug, Einspeisung, Batterie geladen/entladen, Netz in Batterie (kWh), Ladestand min/max (%) |
| `/verlauf/JJJJ/MM/TT.csv` | Minutenwerte des Tages: PV, Verbrauch, Netz (+ Bezug / − Einspeisung), Batterie (+ entladen / − laden) in W, Ladestand in % |
| `/verlauf/heute.csv` | der laufende Tag, alle 5 Minuten gesichert |

Geschrieben wird gepuffert alle 5 Minuten; ein Tag kommt um Mitternacht in `tage.csv`. War das Display über
Mitternacht aus, wird der Vortag beim nächsten Start aus `heute.csv` nachgetragen. Platzbedarf: rund 40 kB
pro Tag, also etwa 15 MB im Jahr.

**Testdaten:** *Einstellungen → System → SD-Karte → Testdaten anlegen* erzeugt Beispielwerte vom
01.10.2025 bis 03.03.2026 (mit Monats- und Jahreswechsel) im eigenen Ordner `/verlauf-test` – die echten
Werte bleiben unberührt. Unter *Verlauf zeigt* lässt sich zwischen echten Daten und Testdaten umschalten
(nach einem Neustart wieder echte Daten); *Testdaten löschen* entfernt den Ordner.

## Mehrere Fronius-Wechselrichter

Der Fronius mit Smart Meter (und Batterie) kennt weitere Fronius-Wechselrichter nicht.
Deren Erzeugung erscheint dort nur als „weniger Netzbezug“ – der Hausverbrauch ist zu klein,
tagsüber zeigt der Wechselrichter ihn sogar als *Erzeugung* an.

**Empfohlen: Smart Meter am weiteren Wechselrichter.** Ein Fronius Smart Meter am Ausgang des
weiteren Wechselrichters, beim ersten als *Erzeuger* (Kategorie Wechselrichter) eingerichtet – genau wie
bei einem Fremd-Wechselrichter (z. B. Hoymiles). Dann rechnet schon der Wechselrichter selbst
richtig, auch in der Fronius-App, und das Display braucht nichts weiter. Kosten etwa 200 €
(Smart Meter TS) bzw. 300 € (Smart Meter IP), plus Einbau. Für größere Anlagen ist das der Weg.

**Ohne Smart Meter: bis zu 4 weitere per IP.** Im Reiter **Fronius** den Haken bei
*Weitere WR* setzen und auf der Seite *Weitere Wechselrichter* bis zu 4 IPs eintragen
(Solar API auch dort einschalten). Das Display fragt sie zusätzlich ab, zählt ihre Leistung zur
PV-Erzeugung, rechnet den Hausverbrauch richtig und nimmt ihre Zählerstände für die Tageswerte.
*Verbindung testen* zeigt je IP, ob sie antwortet, ob es ein GEN24 oder ein Datamanager ist,
wie viele Wechselrichter dahinter hängen und die aktuelle Leistung. Die PV-Seite zeigt jeden
Wechselrichter einzeln – auf Wunsch mit eigenem Namen (Knopf *Name* neben der IP; der erste
Wechselrichter steht dort oben als *WR 1* und hat zusätzlich den Knopf *Name WR 1* im Reiter Fronius).

- **Jeder Erzeuger genau einmal** – entweder per Smart Meter **oder** per IP, nie beides,
  sonst zählt er doppelt. Wird der Hausverbrauch rechnerisch mehrere Minuten negativ, erscheint
  oben „Erzeuger doppelt erfasst? Einstellungen prüfen“.
- Ein Datamanager (SnapINverter, z. B. Symo) mit mehreren Wechselrichtern im Solar Net ist
  **eine** IP – das Display zählt alle Wechselrichter dahinter zusammen.
- Gedacht für weitere Wechselrichter **ohne Batterie**; Batterie und Netz kommen vom ersten.
- Bis zu 4 weitere, **mehr wird es nicht geben** – jede weitere Abfrage belastet Netzwerk und
  Anzeige. Die weiteren Wechselrichter werden reihum abgefragt (pro Abfrage einer), damit das
  Display ruhig bleibt.
- Antwortet einer nicht, zeigt das Display „--“ für ihn und fragt ihn jede Minute neu.
- Wer bis 0.1.15 eine *IP 2. WR* eingetragen hatte: sie steht nach dem Update automatisch auf
  dem ersten Platz, der Haken ist gesetzt.

## Voraussetzungen am Wechselrichter

Im Webinterface des Wechselrichters muss die **Solar API** eingeschaltet sein
(Kommunikation → Solar API). Test im Browser:

```
http://<IP-des-Wechselrichters>/solar_api/v1/GetPowerFlowRealtimeData.fcgi
```

Erscheint dort JSON, ist alles bereit.

## Bedienung

- **Kreis antippen** → Details (PV, Verbraucher, Netz mit Phasen L1–L3, Batterie mit Restzeit)
- **Tageswerte antippen** → Details Verbraucher
- **Zahnrad** oder Kopfzeile 2 Sekunden halten → Einstellungen
- **i** oben rechts (zwischen Uhrzeit und WLAN-Symbol) → Info-Seite
- **Balken** neben dem Zahnrad (nur mit SD-Karte) → Verlauf
- **Auge** in der Kopfzeile → große Zahlen ein/aus
- Auf einer Detail- oder der Info-Seite irgendwohin tippen → zurück (Info-Seite, linker Kasten → *Neu in dieser Version*)

| Reiter | Inhalt |
|---|---|
| Fronius | IP des Wechselrichters, *Weitere WR* (Haken, dann Seite mit bis zu 4 IPs, je einem Knopf *Name* und eigenem *Verbindung testen*), PV-Leistung (kWp), Batterie (kWh), *Verbindung testen*, *Name* des ersten Wechselrichters |
| WLAN | Netz suchen und wählen, WLAN-Passwort |
| IP | Automatisch (DHCP) oder feste IP |
| Anzeige | Ausrichtung (normal / 180° gedreht), Flussrichtung als Pfeile oder laufende Punkte, Netzladung der Batterie Nein/Ja, Ersatzstrom (Reserve, Warnlimit, Grenze je Phase) |
| System | Abfrageintervall (2 s bis 1 min), Update, Helligkeit & Kontrast, Nachtschaltung, Werkseinstellungen, *Tageswerte* zurücksetzen (nur die Werte von heute, Einstellungen bleiben), *SD-Karte* (Status, Karte einbinden, Karte formatieren, Testdaten) |

## Hardware

| | |
|---|---|
| Display | **Elecrow CrowPanel ESP32 5.0"**, SKU **DIS07050H**, Board-Revision **V3.0**<br>oder **Elecrow CrowPanel ESP32 7.0"**, SKU **DIS08070H**, Board-Revision **V3.0** |
| Chip | ESP32-S3-WROOM-1-N4R8 (4 MB Flash, 8 MB PSRAM) |
| Auflösung | 800 × 480, kapazitiver Touch |

> **Kaufempfehlung: das 5".** Das 7" (DIS08070H) läuft zwar mit derselben Firmware, sein Panel
> ist im Vergleich aber deutlich schwächer: Das Bild wirkt flau und dunkler, und der Blickwinkel
> ist eng – schon leicht von der Seite oder von oben verblassen die Farben. Die Einstellung
> *Kontrast* mildert das etwas, behebt es aber nicht. Wer das Display an der Wand oder schräg im
> Blick hat, ist mit dem 5" besser bedient.

> **Touch reagiert nicht (vor allem beim 7")?** Prüfen, ob das Flachbandkabel des Touch-Panels
> auf der Platine richtig im Stecker sitzt und die Verriegelung geschlossen ist. Ein nicht ganz
> verriegeltes Kabel ist eine bekannte Ursache dafür, dass das Bild läuft, der Touch aber nicht
> (Danke für den Hinweis aus dem Photovoltaikforum).

Beide Größen brauchen **jeweils eigene Firmware** – jede Datei trägt die Größe im Namen
(`fronius-display-5zoll-…` / `fronius-display-7zoll-…`).

### Gehäuse (3D-Druck)

Für das 5"-Display gibt es ein Gehäuse mit Ständer und Wandhalterung zum Selberdrucken –
ohne Schrauben und ohne Kleber. Dateien und Anleitung: **[gehaeuse/](gehaeuse/)**.

### Anderes Display?

Du hast ein anderes ESP32-Display – eine andere CrowPanel-Größe, die „Advance“-Reihe,
eine ältere Board-Revision oder ein Display eines anderen Herstellers – und möchtest die
Firmware darauf nutzen? Dann leg bitte ein **[Issue](https://github.com/AlPi-BRV/fronius-display/issues/new?template=anderes-display.yml)**
an und häng ein **Foto der Rückseite der Platine** an. Gut lesbar sollten sein:

- Aufdruck mit **Modell / SKU** und **Board-Revision** (z. B. „V3.0“)
- der **Chip** (z. B. „ESP32-S3-WROOM-1-N4R8“)
- die **Steckverbinder** und **Taster** (USB, BOOT, RESET, SD-Karte)

Dazu der **Link zum Produkt** (Shop oder Hersteller-Wiki). Damit lässt sich meist abschätzen,
ob das Display passt und was angepasst werden müsste.

## Selbst bauen (PlatformIO)

Wie beim Pool-Display: Ordner in VS Code mit PlatformIO öffnen, unten die Umgebung
**`env:crowpanel5`** oder **`env:crowpanel7`** wählen, *Upload*. Eigene Startwerte
(WLAN, IP des Wechselrichters) in `src/config_local.h` – wird von Git ignoriert:

```cpp
#define WIFI_SSID    "MeinWLAN"
#define WIFI_PASS    "geheim"
#define FRONIUS_HOST "192.168.1.60"
```

## Lizenz

[PolyForm Noncommercial 1.0.0](https://polyformproject.org/licenses/noncommercial/1.0.0) – siehe [LICENSE](LICENSE).

- **Privat, zum Basteln, Lernen, für Vereine und gemeinnützige Einrichtungen:** frei nutzbar, veränderbar und weitergebbar – kostenlos.
- **Kommerzielle Nutzung** (z. B. Verkauf vorgeflashter Displays, Einbau beim Kunden gegen Entgelt, Nutzung in einem Produkt oder einer Dienstleistung) **nur mit meiner schriftlichen Zustimmung.** Anfragen gerne über ein [Issue](https://github.com/AlPi-BRV/fronius-display/issues) oder direkt an mich.
- Versionen bis einschließlich **v0.2.1** wurden unter der MIT-Lizenz veröffentlicht und bleiben für diese Versionen MIT. Ab **v0.2.2** gilt PolyForm Noncommercial.

Verwendete Bibliotheken: [LovyanGFX](https://github.com/lovyan03/LovyanGFX),
[ArduinoJson](https://github.com/bblanchon/ArduinoJson).
Schrift: [Inter](https://rsms.me/inter/) (SIL Open Font License).
Gehäuse-Skript: [build123d](https://github.com/gumyr/build123d) (Apache-2.0).
