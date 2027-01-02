# Versionshistorie – Display für Fronius

Neueste Version oben. Bis einschließlich v0.2.1 MIT-Lizenz, ab v0.2.2 PolyForm Noncommercial 1.0.0.

## 1.1.0
- **Seite „Wechselrichter“:** Symbol in der Mitte der Startseite antippen – links Leistung, Spannung und Strom je String sowie die Temperaturen im Wechselrichter, rechts Gesamtertrag je String, Isolation und Betriebsstunden (nur GEN24)
- **Namen für die Strings** (z. B. „Ost“ und „West“), einstellbar auf dieser Seite
- Verlauf: Achse zeigt bei kleinen Werten 0,25 / 0,75 statt gerundet 0,2 / 0,8
- Verlauf: Nach dem Blättern (z. B. 2026 → 2027) zeigen Tag, Woche und Monat wieder den richtigen Zeitraum statt eines Datums in der Zukunft

## 1.0.0
Ziel erreicht: ein schneller Blick, und man weiß, was die PV-Anlage gerade macht.

- **Große Zahlen:** Auge in der Kopfzeile schaltet auf vier große Kacheln um (Erzeugung, Verbrauch, Netz, Batterie mit entnehmbarer Energie)
- **Ersatzstrom:** eigene Seite für Reserve, Warnlimit und Grenze je Phase; entnehmbare Energie und Restzeit rechnen bis zur Reserve
- Hinweis auf der Batterie-Seite, wenn Notstrom eingerichtet, aber keine Reserve eingetragen ist
- Verlauf, Tagesansicht: niedrigster und höchster Ladestand
- SD-Karte: „Karte formatieren“ geht jetzt auch bei lesbaren Karten (ersetzt „Verlauf löschen“)
- Nach einem Update zeigt das Display einmal, was neu ist („Neu in Version …“); später über die Info-Seite wieder aufrufbar
- Info-Seite: Zeile „Lizenz“
- Knopf „Update installieren“ besser lesbar (schwarze Schrift)
- README mit neuen Bildern

## 0.3.1
- SD-Karte: bei einem Kartenfehler sofort neu einbinden und noch zweimal versuchen, dabei langsamer (16 → 8 → 4 MHz), statt die Karte gleich abzumelden
- Minutenwerte bleiben bei Kartenfehlern bis zu einer Stunde erhalten und werden nachgetragen; auch der Tagesabschluss geht nicht mehr verloren
- Jedes Schreiben wird geprüft; die SD-Seite zeigt die Zahl der Kartenfehler und den Takt

## 0.3.0
- **Verlauf auf SD-Karte** (microSD bis 32 GB, FAT32): neues Symbol in der Kopfzeile, Ansichten Tag / Woche / Monat / Jahr / Gesamt, Tageskurve mit PV, Verbrauch und Ladestand, Summen mit Autarkie und Eigenverbrauch
- Daten als CSV-Dateien auf der Karte (Tageswerte und Minutenwerte), am PC z. B. mit Excel lesbar
- Einstellungen → System → Verlauf: Karte einbinden, Karte formatieren (nur nicht lesbare Karten), Verlauf löschen, Testdaten zum Ausprobieren
- Startbildschirm mit Version, Urheber, Lizenz und dem aktuellen Startschritt
- Neuer Name „Display für Fronius“ – kein Produkt der Fronius International GmbH
- Name von Wechselrichter 1 auch auf der Seite „Weitere Wechselrichter“ einstellbar
- Info-Seite zeigt die SD-Karte
- Zu lange Namen in den Detailzeilen werden kleiner geschrieben statt in den Wert zu laufen; Verbrauch-Seite: „Netzbezug“
- Hinweis auf der Verbrauch-Seite: eine Wallbox steckt im Hausverbrauch

## 0.2.2
- Eigene Namen für jeden Wechselrichter (z. B. „Ost / West“, „Süd“)
- Info-Seite: Taste **i** in der Kopfzeile – Version, Display-Größe, Laufzeit, IP-Adressen, WLAN-Empfang, freier Speicher, Lizenz
- Zeile „Zähler Wechselrichter heute“ entfernt (wird intern weiter für den Verbrauch genutzt)
- Erste Version unter PolyForm Noncommercial 1.0.0

## 0.2.1
- Zähler des Wechselrichters werden geduldiger gelesen (langsame Antworten führten zu fehlenden Tageswerten)
- Hinweis auf PV- und Batterie-Seite, warum keine Zählerwerte kommen
- Werden die Zähler erst im Laufe des Tages gefunden, wird der Tagesbeginn zurückgerechnet

## 0.2.0
- Bis zu 4 weitere Fronius-Wechselrichter per IP (insgesamt 5), eigene Einstellungsseite mit Verbindungstest
- Warnung in der Kopfzeile, wenn ein Erzeuger doppelt erfasst scheint
- Ein bisher eingetragener zweiter Wechselrichter wird übernommen

## 0.1.15
- Tageswerte zurücksetzen (Einstellungen bleiben erhalten); Werkseinstellungen getrennt davon

## 0.1.14
- Zählerwerte auch mit neueren Bezeichnungen (Endung `_U64`)
- Ersatzstrom-Anzeige: Kopfzeile „ERSATZSTROM“, Last je Phase mit Ampel
- Einstellung: höchste Last je Phase im Ersatzstrom

## 0.1.13
- Tageswerte für PV und Batterie aus den Zählern des Wechselrichters – stimmen auch, wenn das Display zwischendurch aus war
- Optional ein zweiter Fronius-Wechselrichter per IP
- SnapINverter: Tageswert aus E_Day

## 0.1.12
- Einstellung „Netzladung“ (Batterie lädt aus dem Netz): Netzladung zählt dann nicht als Hausverbrauch

## 0.1.11
- Update-Prüfung zuverlässiger (kurze Abfragen statt großer Antwort)

## 0.1.10
- Nachtschaltung: kein kurzes Aufblitzen mehr beim Datenabruf

## 0.1.9
- Batterie: Entladegrenze (min_soc) und Gesundheitszustand (SOH) vom Wechselrichter, „Leer in“ / „Voll in“ damit berechnet
- Eigene Batteriekapazität hat Vorrang (2 Nachkommastellen)
- Nachtschaltung mit Zeitfenster und Helligkeit 10 % / 20 % / aus

## 0.1.8
- Ruhezustand wählbar: abdimmen oder schwarz; bei einer Störung bleibt das Fehlerbild sichtbar

## 0.1.7
- Fehlerbild bei WLAN- oder Wechselrichter-Ausfall, alte Werte werden ausgeblendet
- Selbstständiges Neuverbinden; nach Stromausfall kein Hängenbleiben in den WLAN-Einstellungen

## 0.1.6
- Inhalt wie 0.1.5 (Release v0.1.5 zeigte versehentlich auf den Stand 0.1.4)

## 0.1.5
- Hinweistexte brechen um, statt über den Rand zu laufen

## 0.1.4
- Touch hängt nicht mehr (Einstellungen öffneten sich teils von allein)
- Abfrage des Wechselrichters im Hintergrund – Bedienung bleibt flüssig

## 0.1.3
- Nur Build robuster, Firmware unverändert

## 0.1.2
- Pfeile statt großer Punkte im Energiefluss
- Verbrauch aus Zählerständen
- Installation per Web-Installer

## 0.1.1
- Batteriespeicher wird automatisch erkannt

## 0.1.0
- Erste Version: Energiefluss, Tageswerte, Detailseiten, Einstellungen, Display um 180° drehbar
