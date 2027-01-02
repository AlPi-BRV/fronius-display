// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 AlPi-BRV – https://github.com/AlPi-BRV/fronius-display
// Fronius-Display – Elecrow CrowPanel 5" (DIS07050H) und 7" (DIS08070H), jeweils V3.0
//
// Liest die Fronius Solar API direkt vom Wechselrichter (getestet: Symo GEN24):
//   - GetPowerFlowRealtimeData  – Energiefluss, Batterie, weitere Wechselrichter
//   - GetMeterRealtimeData      – Smart Meter: Phasen, Zaehlerstaende
// Startseite: Energiefluss (PV, Verbraucher, Netz, Batterie) und Tageswerte.
//   - Tipp auf einen Kreis: Details (PV, Verbraucher, Netz mit Phasen, Batterie)
//   - Zahnrad (oder Kopfzeile 2 s halten): Einstellungen
//   - i (Kopfzeile rechts): Info-Seite (Version, Lizenz, Geraet)
//   - Balken (neben dem Zahnrad, nur mit SD-Karte): Verlauf Tag/Woche/Monat/Jahr/Gesamt (verlauf.h)
//
// Unterbau (Display, Touch, Einrichtung, Updates) aus dem Violet Pool-Display:
// https://github.com/AlPi-BRV/violet-display
//
// Projekt: https://github.com/AlPi-BRV/fronius-display  (PolyForm Noncommercial 1.0.0)

#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <esp_ota_ops.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <time.h>
#include "config.h"
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "display_rgb.h"
#include "fonts.h"

#define FW_VERSION  "1.1.0"

// Board-Kennung: steckt in jedem Dateinamen des Releases. Die Update-Suche
// nimmt NUR Dateien mit der eigenen Kennung, damit ein 5" nie die 7"-Firmware
// laedt und umgekehrt.
#if defined(BOARD_CROWPANEL7)
#define BOARD_NAME   "7 Zoll"
#define OTA_PREFIX   "fronius-display-7zoll-"
#else
#define BOARD_NAME   "5 Zoll"
#define OTA_PREFIX   "fronius-display-5zoll-"
#endif
#define OTA_SUFFIX   "-ota.bin"
#define GITHUB_REPO "AlPi-BRV/fronius-display"
// Lizenzhinweis auf der Info-Seite – nur ein Hinweis, kein Schutz.
// Fuer eine lizenzierte (kommerzielle) Fassung per build_flags ueberschreiben,
// z. B. -DLICENSE_TEXT='"Kommerziell - Nr. 0001"'
#ifndef LICENSE_TEXT
#define LICENSE_TEXT "Nicht kommerziell"
#endif
#define UPDATE_CHECK_EVERY_MS (24UL * 60UL * 60UL * 1000UL)
#define UPDATE_FIRST_CHECK_MS (60UL * 1000UL)
#define UPDATE_RETRY_MS       (15UL * 60UL * 1000UL)

// ---------------------------------------------------------------
// Voreinstellungen (koennen in config_local.h ueberschrieben werden)
// ---------------------------------------------------------------
// Wechselrichter antwortet nicht: schneller erneut fragen, Fehlerbild ab dem 2. Fehlversuch
#ifndef FAIL_RETRY_MS
#define FAIL_RETRY_MS  (15UL * 1000UL)
#endif
// WLAN weg: so lange warten, bevor das grosse Symbol erscheint (kurze Aussetzer ignorieren)
#ifndef WIFI_GRACE_MS
#define WIFI_GRACE_MS  (10UL * 1000UL)
#endif
// WLAN weg: so oft neu verbinden
#ifndef WIFI_RETRY_MS
#define WIFI_RETRY_MS  (30UL * 1000UL)
#endif
#ifndef DIM_AFTER_MS
#define DIM_AFTER_MS   (5UL * 60UL * 1000UL)
#endif
#ifndef BRIGHT_DEFAULT_PCT
#if defined(BOARD_CROWPANEL7)
#define BRIGHT_DEFAULT_PCT 70
#else
#define BRIGHT_DEFAULT_PCT 100
#endif
#endif
#ifndef CONTRAST_DEFAULT
#if defined(BOARD_CROWPANEL7)
#define CONTRAST_DEFAULT 2
#else
#define CONTRAST_DEFAULT 0
#endif
#endif
#ifndef BRIGHT_DIM
#define BRIGHT_DIM     30
#endif
#ifndef PAGE_TIMEOUT_MS
#define PAGE_TIMEOUT_MS (60UL * 1000UL)
#endif
#ifndef PV_MAX_DEFAULT_W
#define PV_MAX_DEFAULT_W 10000      // Vollausschlag des PV-Rings, bis kWp eingestellt ist
#endif
#ifndef FLOW_MIN_W
#define FLOW_MIN_W 30               // darunter gilt eine Leitung als "kein Fluss"
#endif
#ifndef ANIM_FRAME_MS
#define ANIM_FRAME_MS 40            // laufende Punkte: ca. 25 Bilder pro Sekunde
#endif
#ifndef DAY_SAVE_MS
#define DAY_SAVE_MS (5UL * 60UL * 1000UL)    // Tageswerte alle 5 min sichern
#endif

#define NVS_NS "fronidisp"

// Unsichtbares Zwischenbild – hier wird gezeichnet, danach ins Panel kopiert.
// "base" ist eine Kopie der fertigen Startseite ohne die laufenden Punkte:
// fuer jedes Animationsbild werden daraus nur die kleinen Bereiche um die
// Leitungen wiederhergestellt, dann die Punkte neu gezeichnet.
static LGFX_Sprite canvas;
static LGFX_Sprite base;
static bool baseValid = false;

static void pushAll() { disp::copyRect((const uint16_t*)canvas.getBuffer(), 0, 0, disp::W, disp::H); }

// ---------------------------------------------------------------
// Schriften (VLW aus fonts.h, nur benoetigte Zeichen)
// ---------------------------------------------------------------
struct MemFont {
  lgfx::PointerWrapper data;
  lgfx::VLWfont font;
  void begin(const uint8_t* p, size_t n) { data.set(p, n); font.loadFont(&data); }
};
static MemFont fXS, fS, fT, fB, fM, fL, fXL;

static void useFont(MemFont& f) {
  canvas.setFont(&f.font);
  canvas.setTextSize(1);
}

// Groesste Schrift aus der Liste, mit der der Text in maxW passt
static void fitFont(const String& s, int maxW, MemFont* a, MemFont* b = nullptr,
                    MemFont* c = nullptr, MemFont* d = nullptr) {
  MemFont* list[] = { a, b, c, d };
  MemFont* last = a;
  for (MemFont* f : list) {
    if (!f) break;
    last = f;
    useFont(*f);
    if (canvas.textWidth(s) <= maxW) return;
  }
  useFont(*last);
}

// ---------------------------------------------------------------
// Farben (RGB565) – wie beim Pool-Display, dazu Sonne und Leitungen
// ---------------------------------------------------------------
static const uint16_t C_BG       = 0x08A4;
static const uint16_t C_TEXT     = 0xF7BF;
static const uint16_t C_DIM      = 0xA554;
static const uint16_t C_TILE     = 0x1945;
static const uint16_t C_ACC_BLUE = 0x8D9D;
static const uint16_t C_ACC_GRN  = 0x9E2B;
static const uint16_t C_ACC_ORG  = 0xF4CF;
static const uint16_t C_ACC_RED  = 0xF9A6;
static const uint16_t C_BTN      = 0x2A0B;
static const uint16_t C_BTN_SEL  = 0x2D0A;
static const uint16_t C_BTN_RED  = 0x7104;
static const uint16_t C_OFF      = 0x4208;   // ausgegraut
static const uint16_t C_SEL_TXT  = 0x0861;   // fast schwarz: Schrift auf gruenen (gewaehlten) Tasten
static const uint16_t C_SUN      = 0xF625;   // PV
static const uint16_t C_LINE     = 0x320A;   // Leitung ohne Fluss

// Farbe zwischen a (t = 0) und b (t = 1)
static uint16_t mix565(uint16_t a, uint16_t b, float t) {
  int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
  int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  int r = ar + (int)lroundf((br - ar) * t);
  int g = ag + (int)lroundf((bg - ag) * t);
  int bl = ab + (int)lroundf((bb - ab) * t);
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

// ---------------------------------------------------------------
// Einstellungen (Flash)
// ---------------------------------------------------------------
static Preferences prefs;
static String   froniusHost = FRONIUS_HOST;
// Weitere Fronius-Wechselrichter per IP (ohne eigenen Smart Meter beim ersten), feste Obergrenze.
// Mehr wird es nicht geben: groessere Anlagen besser per Smart Meter (ruhige Anzeige geht vor).
static const int MAX_XINV = 4;
static bool     xInvOn = false;            // Haken "Weitere Wechselrichter"
static String   xHost[MAX_XINV];           // IPs (leer = Platz frei); bleiben auch bei "aus" gespeichert
// Eigene Namen: 0 = Wechselrichter 1, 1..4 = weitere WR (leer = "Wechselrichter n")
static const int INV_NAME_MAX = 16;            // Zeichen
static String   invName[1 + MAX_XINV];
// Eigene Namen der Strings am ersten Wechselrichter (je MPP-Tracker; leer = "String n")
static const int MAX_STR = 4;
static String   strName[MAX_STR];
static bool xActive(int i) { return xInvOn && xHost[i].length() > 0; }
static int xActiveCount() { int n = 0; for (int i = 0; i < MAX_XINV; i++) if (xActive(i)) n++; return n; }
static String   wifiSsid   = WIFI_SSID;
static String   wifiPass   = WIFI_PASS;
static bool     ipFixed    = false;
static String   ipAddr, ipMask = "255.255.255.0", ipGw, ipDns;
static uint32_t pollMs     = POLL_INTERVAL_MS;
static uint32_t pvMaxW     = 0;       // installierte PV-Leistung in W (0 = nicht eingestellt)
static uint32_t battWh     = 0;       // Batteriekapazitaet in Wh (0 = unbekannt)
static bool     rot180     = false;   // Ausrichtung: um 180° gedreht
static bool     animOn     = false;   // Energiefluss: false = Pfeile, true = laufende Punkte
static bool     bigView    = false;   // Startseite: true = grosse Zahlen (Auge in der Kopfzeile)
static uint8_t  brightPct  = BRIGHT_DEFAULT_PCT;
static bool     sleepBlack = false;   // Ruhezustand: false = abdimmen, true = schwarz
static bool     nightOn    = false;   // Nachtschaltung
static uint16_t nightFrom  = 22 * 60; // Beginn in Minuten nach Mitternacht
static uint16_t nightTo    = 6 * 60;  // Ende
static uint8_t  nightLvl   = 0;       // Index in NIGHT_LABEL (letzter Eintrag = aus)
static bool     gridChg    = false;   // Batterie wird auch aus dem Netz geladen (z. B. Tibber)
static uint16_t bkpLimW    = 2000;    // Ersatzstrom: hoechste Last je Phase in W (Ampel)
static uint8_t  bkpReserve = 0;       // Reserve fuer Ersatzstrom in % (0 = keine); steht nicht in der Solar API
static uint8_t  bkpWarn    = 0;       // Warnlimit Ladezustand im Ersatzstrom in % (0 = keins)
static uint8_t  contrastLvl = CONTRAST_DEFAULT;
static String   fwUpdatedFrom;
// Seite "Neu in Version ...": erscheint nach einem Update einmal, bis sie angetippt wird.
// NEWS_VERSION nur zusammen mit den Texten in NEWS[] aendern – kleine Updates ohne neue Texte zeigen nichts.
#define NEWS_VERSION "1.1.0"
static bool     newsPending = false;
static bool     sdOk = false;     // SD-Karte eingebunden (Verlauf, siehe verlauf.h)

// Ersatzstrom-Einstellungen: Reserve 0 (keine) oder BKP_RES_MIN..BKP_RES_MAX, Warnlimit 0 oder 5..BKP_WARN_MAX
static const uint8_t BKP_RES_MIN = 5, BKP_RES_MAX = 80, BKP_WARN_MAX = 50;

static const uint32_t POLL_CHOICES[] = { 2000, 5000, 10000, 30000, 60000 };
static const char* const POLL_LABEL[] = { "2 s", "5 s", "10 s", "30 s", "1 min" };
static const uint8_t BRIGHT_CHOICES[] = { 10, 20, 40, 70, 100 };
static const float   CONTRAST_GAMMA[] = { 1.0f, 1.35f, 1.7f, 2.1f };
static const char* const CONTRAST_LABEL[] = { "Normal", "Mehr", "Stark", "Max" };
static const uint8_t NIGHT_PCT[] = { 10, 20, 0 };          // 0 = Display aus
static const char* const NIGHT_LABEL[] = { "10 %", "20 %", "Aus (schwarz)" };
static const uint8_t NIGHT_WAKE_PCT = 20;   // Nacht "aus": nach Beruehrung kurz so hell

static uint8_t brightDuty(uint8_t pct) { return (uint8_t)((uint16_t)pct * 255 / 100); }
static uint8_t dimDuty() { uint8_t d = brightDuty(brightPct); return d < BRIGHT_DIM ? d : BRIGHT_DIM; }

static void loadSettings() {
  prefs.begin(NVS_NS, true);
  froniusHost = prefs.getString("host", froniusHost);
  xInvOn     = prefs.getBool("xinv", false);
  for (int i = 0; i < MAX_XINV; i++) xHost[i] = prefs.getString(("xh" + String(i)).c_str(), "");
  for (int i = 0; i <= MAX_XINV; i++) invName[i] = prefs.getString(("wn" + String(i)).c_str(), "");
  for (int i = 0; i < MAX_STR; i++) strName[i] = prefs.getString(("sn" + String(i)).c_str(), "");
  String oldHost2 = prefs.isKey("host2") ? prefs.getString("host2", "") : String();
  wifiSsid  = prefs.getString("ssid", wifiSsid);
  wifiPass   = prefs.getString("wpass", wifiPass);
  ipFixed    = prefs.getBool("ipfix", false);
  ipAddr     = prefs.getString("ip", "");
  ipMask     = prefs.getString("mask", ipMask);
  ipGw       = prefs.getString("gw", "");
  ipDns      = prefs.getString("dns", "");
  pollMs     = prefs.getUInt("poll", pollMs);
  pvMaxW     = prefs.getUInt("pvmax", 0);
  battWh     = prefs.getUInt("battwh", 0);
  rot180     = prefs.getBool("rot180", false);
  animOn     = prefs.getBool("anim2", false);
  bigView    = prefs.getBool("bigview", false);
  brightPct  = prefs.getUChar("bright", BRIGHT_DEFAULT_PCT);
  if (brightPct < 10 || brightPct > 100) brightPct = BRIGHT_DEFAULT_PCT;
  sleepBlack = prefs.getBool("sleepblk", false);
  contrastLvl = prefs.getUChar("contrast", CONTRAST_DEFAULT);
  if (contrastLvl > 3) contrastLvl = CONTRAST_DEFAULT;
  nightOn    = prefs.getBool("nighton", false);
  nightFrom  = prefs.getUShort("nightfrom", nightFrom);
  nightTo    = prefs.getUShort("nightto", nightTo);
  nightLvl   = prefs.getUChar("nightlvl", 0);
  gridChg    = prefs.getBool("gridchg", false);
  bkpLimW    = prefs.getUShort("bkplim", 2000);
  if (bkpLimW < 500 || bkpLimW > 10000) bkpLimW = 2000;
  bkpReserve = prefs.getUChar("bkpres", 0);
  if (bkpReserve > BKP_RES_MAX) bkpReserve = 0;
  bkpWarn    = prefs.getUChar("bkpwarn", 0);
  if (bkpWarn > BKP_WARN_MAX) bkpWarn = 0;
  if (nightFrom >= 1440) nightFrom = 22 * 60;
  if (nightTo >= 1440) nightTo = 6 * 60;
  if (nightLvl > 2) nightLvl = 0;
  prefs.end();

  prefs.begin(NVS_NS, false);
  // bis 0.1.15: ein zweiter Fronius im Feld "IP 2. WR" -> erster Platz der weiteren WR
  if (prefs.isKey("host2")) {
    if (oldHost2.length() && xHost[0].length() == 0) {
      xHost[0] = oldHost2;
      xInvOn = true;
      prefs.putString("xh0", xHost[0]);
      prefs.putBool("xinv", true);
    }
    prefs.remove("host2");
  }
  String last = prefs.getString("fwver", "");
  if (last != FW_VERSION) {
    prefs.putString("fwver", FW_VERSION);
    if (last.length()) fwUpdatedFrom = last;
  }
  if (last.length() == 0) prefs.putString("news", NEWS_VERSION);      // Neuinstallation: nichts anzeigen
  else newsPending = prefs.getString("news", "") != NEWS_VERSION;
  prefs.end();
  if (pollMs < 2000) pollMs = 2000;
}

// ---------------------------------------------------------------
// Daten vom Wechselrichter
// ---------------------------------------------------------------
// Vorzeichen wie in der Solar API:
//   pPv   > 0 Erzeugung (nur Fronius-Wechselrichter)
//   pAkku > 0 Batterie entlaedt, < 0 laedt
//   pGrid > 0 Netzbezug,         < 0 Einspeisung
//   pLoad < 0 Verbrauch (die API liefert den Verbrauch negativ)
struct SecMeter {
  String label;
  float  p = NAN;
  int    loc = -1;
  bool   gen = false;     // Kategorie Wechselrichter (z. B. Hoymiles)
};

struct FlowData {
  bool   valid = false;
  float  pPv = NAN, pAkku = NAN, pGrid = NAN, pLoad = NAN;
  float  soc = NAN;
  bool   hasBatt = false;
  String battMode;
  bool   battStandby = false;
  bool   backup = false;          // Site.BackupMode: Ersatzstrom (Netz getrennt)
  double eInvTotal = NAN;          // Zaehler des Fronius-Wechselrichters in Wh
  float  pInv = NAN;               // AC-Leistung des Wechselrichters (< 0 = nimmt aus dem Netz auf)
  double eDay = NAN;               // Site.E_Day in Wh (nur SnapINverter/Datamanager, GEN24 liefert null)
  int    nInv = 0;                 // Anzahl Wechselrichter unter "Inverters" (Datamanager: mehrere moeglich)
  int    nSec = 0;
  SecMeter sec[4];
  int    nOhm = 0;                 // Ohmpilot (Heizstab)
  float  ohmP[2] = { NAN, NAN };
  float  ohmTemp[2] = { NAN, NAN };
};

struct MeterData {
  bool   valid = false;            // Zaehler am Netzanschluss gefunden
  float  v[3] = { NAN, NAN, NAN }, a[3] = { NAN, NAN, NAN }, p[3] = { NAN, NAN, NAN };
  float  freq = NAN;
  double eImp = NAN, eExp = NAN;   // Netzbezug / Einspeisung gesamt in Wh
  bool   genValid = false;
  double eGen = NAN;               // Erzeugung weiterer Wechselrichter gesamt in Wh
  String model;
};

// Batteriespeicher (GetStorageRealtimeData) – aendert sich langsam, darum selten abfragen
struct StorageData {
  bool   valid = false;
  float  capWh = NAN;              // nutzbare Kapazitaet laut Speicher (Capacity_Maximum)
  float  designWh = NAN;           // Nennkapazitaet (DesignedCapacity)
  float  tempC = NAN;              // Zelltemperatur
  float  voltDc = NAN;
  String model;                    // z. B. "BYD Battery-Box Premium HV"
};

// Angaben aus /components/readable (GEN24): Typenschild und Gesundheit des Speichers.
// Fehlt die Seite (aeltere Firmware, Symo Hybrid), bleibt alles NAN und es wird
// wie bisher ohne Entladegrenze und Alterung gerechnet.
struct BattInfo {
  bool   valid = false;
  float  capWh = NAN;              // capacity_wh aus dem Typenschild
  float  minSoc = NAN;             // min_soc – darunter entlaedt der Wechselrichter nicht
  float  maxSoc = NAN;             // max_soc
  float  soh = NAN;                // BAT_VALUE_STATE_OF_HEALTH_RELATIVE_U16 in %
  float  bkpSet = NAN;             // LEGACY_MODE_BACKUP_OPERATION_SYNC_DM_SYSTEMS_U16: 1 = Notstrom eingerichtet
                                   // (Nutzer-WR 0 -> 1 beim Einrichten, Wampi10 = 1; Reserve selbst steht nicht drin)
  // Zaehler des Wechselrichters (GEN24) in Wh – fuer genaue Tageswerte
  double cPv = NAN;                // PV (DC), Summe aller Strings
  double cBattIn = NAN;            // Batterie geladen
  double cBattOut = NAN;           // Batterie entladen
  // Ausgang des Wechselrichters je Phase (ACBRIDGE_...) – im Ersatzstrom = Last je Phase
  float  phP[3] = { NAN, NAN, NAN };   // W
  float  phA[3] = { NAN, NAN, NAN };   // A
  float  phV[3] = { NAN, NAN, NAN };   // V
  // Seite "Wechselrichter": Strings (je MPP-Tracker), Temperaturen, Isolation, Betriebszeit
  float  strV[MAX_STR] = { NAN, NAN, NAN, NAN };    // V
  float  strA[MAX_STR] = { NAN, NAN, NAN, NAN };    // A
  float  strW[MAX_STR] = { NAN, NAN, NAN, NAN };    // W
  double strWh[MAX_STR] = { NAN, NAN, NAN, NAN };   // Gesamtertrag (DC) in Wh
  float  tAc = NAN, tDc = NAN, tBat = NAN;          // Module AC / DC / Batterie in °C
  float  tIn = NAN;                                 // Innenraum in °C
  float  isoOhm = NAN;                              // Isolationswiderstand
  float  upH = NAN;                                 // Betriebsstunden
};

// Weitere Fronius-Wechselrichter (eigene IP, z. B. zweiter GEN24 ohne Batterie oder Symo
// mit eigenem Datamanager). Der erste kennt sie nicht: dessen P_Load ist um ihre Leistung zu klein.
struct XInvData {
  bool     valid = false;          // aktuelle Werte da
  float    p = NAN;                // AC-Leistung (Inverters.P, Summe bei Datamanager mit mehreren WR)
  double   eTotal = NAN;           // Zaehler in Wh (bleibt erhalten, wenn er kurz nicht antwortet)
  uint32_t lastOk = 0;
  uint8_t  nInv = 0;               // Wechselrichter hinter dieser IP
  bool     snap = false;           // Datamanager (SnapINverter) statt GEN24
};

static FlowData    flow;
static MeterData   meter;
static StorageData storage;
static BattInfo    battInfo;
static XInvData    xinv[MAX_XINV];
static bool        dupWarn = false;   // Hausverbrauch laengere Zeit negativ: Erzeuger doppelt erfasst?
static uint32_t    nextStorageFetch = 0;
static uint32_t    nextBattInfoFetch = 0;
static uint32_t  lastPoll = 0;
static volatile int failCount = 0;
static String    lastOkTime;           // Uhrzeit der letzten erfolgreichen Abfrage
static int       lastHttp = 0;     // letzter HTTP-Code (fuer Meldungen)

// Batteriekapazitaet in Wh (0 = unbekannt). Ein eingetragener Wert hat Vorrang –
// z. B. wenn eine geaenderte BMS-Parametertabelle eine andere Nennkapazitaet meldet.
static float battCapReported() {
  if (storage.valid && !isnan(storage.capWh) && storage.capWh > 100) return storage.capWh;
  if (battInfo.valid && !isnan(battInfo.capWh) && battInfo.capWh > 100) return battInfo.capWh;
  return 0;
}
static float battCapWh() { return battWh > 0 ? (float)battWh : battCapReported(); }
static bool battCapAuto() { return battWh == 0 && battCapReported() > 0; }
static float battSoh() {           // Gesundheit in % (100, wenn unbekannt)
  return (battInfo.valid && !isnan(battInfo.soh) && battInfo.soh > 0 && battInfo.soh <= 100) ? battInfo.soh : 100.0f;
}
static float battMinSoc() {
  return (battInfo.valid && !isnan(battInfo.minSoc) && battInfo.minSoc >= 0 && battInfo.minSoc < 90) ? battInfo.minSoc : 0.0f;
}
static float battMaxSoc() {
  float m = (battInfo.valid && !isnan(battInfo.maxSoc) && battInfo.maxSoc > 10 && battInfo.maxSoc <= 100) ? battInfo.maxSoc : 100.0f;
  return m > battMinSoc() ? m : 100.0f;
}
// tatsaechlich speicherbare Energie: Kapazitaet x Gesundheit
static float battUsableWh() { return battCapWh() * battSoh() / 100.0f; }
// Grenze, bis zu der der Wechselrichter jetzt entlaedt: im Normalbetrieb haelt er die Reserve fuer
// Ersatzstrom zurueck (von Hand eingetragen, steht nicht in der Solar API), im Ersatzstrom gibt er sie frei
// und entlaedt bis zur Entladegrenze des Speichers (min_soc).
static bool  battInBackup() { return flow.valid && flow.backup; }
static bool  battLimitIsReserve() { return !battInBackup() && bkpReserve > 0 && bkpReserve > battMinSoc(); }
static float battLimitSoc() { return battLimitIsReserve() ? (float)bkpReserve : battMinSoc(); }
// Wechselrichter meldet "Notstrom eingerichtet", im Display ist aber keine Reserve eingetragen
static bool  bkpSetNoReserve() { return battInfo.valid && battInfo.bkpSet >= 0.5f && bkpReserve == 0; }
// davon jetzt noch entnehmbar (oberhalb der Grenze)
static float battAvailWh(float soc) {
  if (isnan(soc)) return NAN;
  return battUsableWh() * fmaxf(0.0f, soc - battLimitSoc()) / 100.0f;
}

// Abgeleitete Momentanwerte
static float pvGenW() {            // weitere Wechselrichter (Smart Meter, Kategorie WR)
  float s = 0;
  for (int i = 0; i < flow.nSec; i++)
    if (flow.sec[i].gen && !isnan(flow.sec[i].p)) s += fabsf(flow.sec[i].p);
  for (int i = 0; i < MAX_XINV; i++)                            // weitere Fronius per IP
    if (xinv[i].valid && !isnan(xinv[i].p) && xinv[i].p > 0) s += xinv[i].p;
  return s;
}
static float xInvW() {             // Summe der weiteren Fronius per IP (nur die mit aktuellen Werten)
  float s = 0;
  for (int i = 0; i < MAX_XINV; i++)
    if (xinv[i].valid && !isnan(xinv[i].p) && xinv[i].p > 0) s += xinv[i].p;
  return s;
}
static float pvTotalW() {
  if (!flow.valid) return NAN;
  return (isnan(flow.pPv) ? 0 : flow.pPv) + pvGenW();
}
static float loadW() {
  if (!flow.valid || isnan(flow.pLoad)) return NAN;
  return fabsf(flow.pLoad);
}
// Geprueft am GEN24 (28.10.2026, Sonne): P_PV enthaelt NUR den Fronius (DC-Seite),
// ein weiterer Wechselrichter am Smart Meter (Kategorie WR, z. B. Hoymiles) muss
// dazugerechnet werden. P_Load ist der echte Hausverbrauch, der weitere
// Wechselrichter steckt dort schon richtig drin (Bilanz geht bis auf die
// Wandlungsverluste auf; Fronius rechnet den Eigenverbrauch genauso).

// ---------------------------------------------------------------
// Tageswerte – der GEN24 liefert keine E_Day-Werte, darum selbst rechnen:
//   - Netzbezug, Einspeisung, weitere Wechselrichter: Zaehlerstaende der
//     Smart Meter, Stand um Mitternacht gemerkt (genau)
//   - weitere Fronius (eigene IP, bis zu 4): ihre Zaehler E_Total (genau)
//   - PV des Fronius, Batterie geladen/entladen: Zaehler des Wechselrichters aus
//     /components/readable (genau, ab 0.1.13). Fehlen sie (Symo Hybrid, SnapINverter):
//     PV aus Site.E_Day, sonst Leistung ueber die Zeit, solange das Display laeuft
//   - Verbrauch: aus den Zaehlern, ersatzweise Leistung ueber die Zeit
//   - Netzladung der Batterie (Einstellung "Netzladung"): E_Total zaehlt nur, was der
//     Wechselrichter abgibt, nicht was er zum Laden aus dem Netz aufnimmt. Diese Energie
//     steckt im Netzbezug und wuerde als Hausverbrauch zaehlen. Mit "Ja" wird sie
//     herausgerechnet: Verbrauch ohne Ladung, Autarkie ohne Netz->Batterie.
// Alles wird im Flash gesichert und uebersteht Neustarts und Updates.
// ---------------------------------------------------------------
struct DayStoreV1 {               // Aufbau bis 0.1.11 (zum Uebernehmen nach dem Update)
  uint32_t day = 0;
  uint16_t startMin = 0;
  uint16_t ver = 1;
  double   eImp = NAN, eExp = NAN, eGen = NAN, eInv = NAN;
  float    pvWh = 0, loadWh = 0, battInWh = 0, battOutWh = 0;
};
struct DayStoreV2 {               // Aufbau 0.1.12
  uint32_t day = 0;
  uint16_t startMin = 0;
  uint16_t ver = 2;
  double   eImp = NAN, eExp = NAN, eGen = NAN, eInv = NAN;
  float    pvWh = 0, loadWh = 0, battInWh = 0, battOutWh = 0;
  float    acInWh = 0;
  float    gridBattWh = 0;
};
struct DayStoreV3 {               // Aufbau 0.1.13 – 0.1.15
  uint32_t day = 0;
  uint16_t startMin = 0;
  uint16_t ver = 3;
  double   eImp = NAN, eExp = NAN, eGen = NAN, eInv = NAN;
  float    pvWh = 0, loadWh = 0, battInWh = 0, battOutWh = 0;
  float    acInWh = 0;
  float    gridBattWh = 0;
  double   cPv = NAN, cBattIn = NAN, cBattOut = NAN;
  double   eInv2 = NAN;
};
struct DayStore {
  uint32_t day = 0;               // JJJJMMTT
  uint16_t startMin = 0;          // Minute des Tages, ab der gezaehlt wird (0 = ganzer Tag)
  uint16_t ver = 4;
  double   eImp = NAN, eExp = NAN, eGen = NAN, eInv = NAN;   // Zaehlerstaende am Tagesbeginn
  float    pvWh = 0, loadWh = 0, battInWh = 0, battOutWh = 0;
  float    acInWh = 0;            // vom Wechselrichter aus dem AC-Netz aufgenommen (Batterie laden)
  float    gridBattWh = 0;        // davon aus dem oeffentlichen Netz
  double   cPv = NAN, cBattIn = NAN, cBattOut = NAN;          // Zaehler des Wechselrichters (Wh)
  double   eX[MAX_XINV] = { NAN, NAN, NAN, NAN };   // Zaehler der weiteren Fronius am Tagesbeginn (Wh)
};
static DayStore dayS;
static uint32_t lastIntegMs = 0;
static uint32_t lastDaySave = 0;

struct Today {
  bool  valid = false;
  float pv = NAN, pvFr = NAN, pvGen = NAN, load = NAN, imp = NAN, exp = NAN;
  float battIn = NAN, battOut = NAN, invCounter = NAN;
  float pvX[MAX_XINV] = { NAN, NAN, NAN, NAN };   // weitere Fronius je IP
  float pvXSum = 0;                // Summe davon
  uint8_t pvSrc = 0;               // PV Fronius: 0 Leistung x Zeit, 1 E_Day, 2 Zaehler
  bool  battCnt = false;           // Batterie aus Zaehlern
  float gridBatt = NAN;            // Batterie aus dem Netz geladen (nur mit Einstellung Netzladung)
  float impHouse = NAN;            // Netzbezug fuers Haus (ohne Netzladung)
  float autarkie = NAN, eigen = NAN;
};
static Today today;

// nicht getLocalTime(&t, 0): prueft nur, solange millis() noch denselben Wert hat –
// bei beschaeftigtem Prozessor meldet es ab und zu "keine Uhrzeit". Die Nachtschaltung
// galt dann kurz als Tag und das Display blitzte beim Datenabruf hell auf.
static bool localTime(struct tm& t) {
  time_t now = time(nullptr);
  localtime_r(&now, &t);
  return t.tm_year > 120;
}

static void daySave() {
  prefs.begin(NVS_NS, false);
  prefs.putBytes("day", &dayS, sizeof(dayS));
  prefs.end();
  lastDaySave = millis();
}

static void dayLoad() {
  prefs.begin(NVS_NS, true);
  DayStore d;
  size_t len = prefs.getBytesLength("day");
  if (len == sizeof(d) && prefs.getBytes("day", &d, sizeof(d)) == sizeof(d) && d.ver == 4) {
    dayS = d;
  } else if (len == sizeof(DayStoreV3)) {              // Stand von 0.1.13 – 0.1.15 uebernehmen
    DayStoreV3 o;
    if (prefs.getBytes("day", &o, sizeof(o)) == sizeof(o) && o.ver == 3) {
      d.day = o.day; d.startMin = o.startMin;
      d.eImp = o.eImp; d.eExp = o.eExp; d.eGen = o.eGen; d.eInv = o.eInv;
      d.pvWh = o.pvWh; d.loadWh = o.loadWh; d.battInWh = o.battInWh; d.battOutWh = o.battOutWh;
      d.acInWh = o.acInWh; d.gridBattWh = o.gridBattWh;
      d.cPv = o.cPv; d.cBattIn = o.cBattIn; d.cBattOut = o.cBattOut;
      d.eX[0] = o.eInv2;                               // zweiter WR = erster Platz der weiteren
      dayS = d;
    }
  } else if (len == sizeof(DayStoreV2)) {              // Stand von 0.1.12 uebernehmen
    DayStoreV2 o;
    if (prefs.getBytes("day", &o, sizeof(o)) == sizeof(o) && o.ver == 2) {
      d.day = o.day; d.startMin = o.startMin;
      d.eImp = o.eImp; d.eExp = o.eExp; d.eGen = o.eGen; d.eInv = o.eInv;
      d.pvWh = o.pvWh; d.loadWh = o.loadWh; d.battInWh = o.battInWh; d.battOutWh = o.battOutWh;
      d.acInWh = o.acInWh; d.gridBattWh = o.gridBattWh;
      dayS = d;
    }
  } else if (len == sizeof(DayStoreV1)) {              // Stand von 0.1.11 uebernehmen
    DayStoreV1 o;
    if (prefs.getBytes("day", &o, sizeof(o)) == sizeof(o) && o.ver == 1) {
      d.day = o.day; d.startMin = o.startMin;
      d.eImp = o.eImp; d.eExp = o.eExp; d.eGen = o.eGen; d.eInv = o.eInv;
      d.pvWh = o.pvWh; d.loadWh = o.loadWh; d.battInWh = o.battInWh; d.battOutWh = o.battOutWh;
      dayS = d;
    }
  }
  prefs.end();
}

static void computeToday() {
  Today t;
  if (dayS.day == 0) { today = t; return; }
  t.pvFr   = dayS.pvWh;
  t.load   = dayS.loadWh;
  t.battIn = dayS.battInWh;
  t.battOut = dayS.battOutWh;
  // Zaehler des Wechselrichters: Tageswert = Stand jetzt - Stand am Tagesbeginn.
  // Unplausible Spruenge (Zaehler getauscht, Fehlablesung) -> Ersatzweg.
  auto cnt = [](double now, double start, float& out) {
    if (isnan(now) || isnan(start)) return false;
    double d = now - start;
    if (d < 0 || d > 500000.0) return false;
    out = (float)d;
    return true;
  };
  if (cnt(battInfo.cPv, dayS.cPv, t.pvFr)) t.pvSrc = 2;
  else if (!isnan(flow.eDay) && flow.eDay >= 0) { t.pvFr = (float)flow.eDay; t.pvSrc = 1; }
  float bi, bo;
  if (cnt(battInfo.cBattIn, dayS.cBattIn, bi) && cnt(battInfo.cBattOut, dayS.cBattOut, bo)) {
    t.battIn = bi;
    t.battOut = bo;
    t.battCnt = true;
  }
  if (meter.valid && !isnan(dayS.eImp)) {
    t.imp = (float)(meter.eImp - dayS.eImp);
    t.exp = (float)(meter.eExp - dayS.eExp);
  }
  t.pvGen = (meter.genValid && !isnan(dayS.eGen)) ? (float)(meter.eGen - dayS.eGen) : 0;
  for (int i = 0; i < MAX_XINV; i++)
    if (xActive(i) && cnt(xinv[i].eTotal, dayS.eX[i], t.pvX[i])) t.pvXSum += t.pvX[i];
  t.pvGen += t.pvXSum;
  if (!isnan(flow.eInvTotal) && !isnan(dayS.eInv)) t.invCounter = (float)(flow.eInvTotal - dayS.eInv);
  t.pv = t.pvFr + t.pvGen;
  // Verbrauch aus Zaehlerstaenden (stimmt auch, wenn das Display zwischendurch aus war):
  //   Haus = Wechselrichter (AC) + weitere Wechselrichter + Netzbezug - Einspeisung
  if (!isnan(t.invCounter) && !isnan(t.imp)) {
    float l = t.invCounter + t.pvGen + t.imp - t.exp;
    if (gridChg) l -= dayS.acInWh;                   // Laden aus dem AC-Netz ist kein Hausverbrauch
    if (l >= 0) t.load = l;
  }
  t.impHouse = t.imp;
  if (gridChg && !isnan(t.imp)) {
    t.gridBatt = dayS.gridBattWh;
    t.impHouse = fmaxf(0.0f, t.imp - t.gridBatt);
  }
  if (t.load > 1 && !isnan(t.impHouse))
    t.autarkie = constrain((1.0f - t.impHouse / t.load) * 100.0f, 0.0f, 100.0f);
  if (t.pv > 1 && !isnan(t.exp)) t.eigen = constrain((1.0f - t.exp / t.pv) * 100.0f, 0.0f, 100.0f);
  t.valid = true;
  today = t;
}

// Verlauf auf SD-Karte (verlauf.h, weiter unten eingebunden)
static void histDayEnd(uint32_t oldDay);
static void histSample();
static void histFlush();
static String sdInfoText();

// Nach jedem erfolgreichen Abruf: Tageswechsel pruefen, Leistungen aufsummieren
static void dayUpdate() {
  struct tm tm;
  if (!localTime(tm)) return;                       // ohne Uhrzeit keine Tageswerte
  uint32_t d = (tm.tm_year + 1900) * 10000UL + (tm.tm_mon + 1) * 100UL + tm.tm_mday;
  uint32_t now = millis();
  if (dayS.day != d) {
    bool rolled = dayS.day != 0 && lastIntegMs != 0;  // Mitternacht im laufenden Betrieb
    if (dayS.day != 0) histDayEnd(dayS.day);          // alten Tag in den Verlauf (SD-Karte)
    dayS = DayStore();
    dayS.day = d;
    dayS.startMin = rolled ? 0 : (uint16_t)(tm.tm_hour * 60 + tm.tm_min);
    Serial.printf("Tageswerte: neuer Tag %lu (ab %02u:%02u)\n", (unsigned long)d, dayS.startMin / 60,
                  dayS.startMin % 60);
    daySave();
  }
  // Zaehlerstaende des Tagesbeginns einmal setzen, sobald bekannt
  bool changed = false;
  if (isnan(dayS.eImp) && meter.valid) { dayS.eImp = meter.eImp; dayS.eExp = meter.eExp; changed = true; }
  if (isnan(dayS.eGen) && meter.genValid) { dayS.eGen = meter.eGen; changed = true; }
  if (isnan(dayS.eInv) && !isnan(flow.eInvTotal)) { dayS.eInv = flow.eInvTotal; changed = true; }
  // Zaehler erst im Laufe des Tages gefunden: Stand des Tagesbeginns um das bisher per
  // Leistung x Zeit Gezaehlte zurueckrechnen – der Tageswert springt dann nicht auf 0
  if (isnan(dayS.cPv) && !isnan(battInfo.cPv)) { dayS.cPv = battInfo.cPv - dayS.pvWh; changed = true; }
  if (isnan(dayS.cBattIn) && !isnan(battInfo.cBattIn) && !isnan(battInfo.cBattOut)) {
    dayS.cBattIn = battInfo.cBattIn - dayS.battInWh;
    dayS.cBattOut = battInfo.cBattOut - dayS.battOutWh;
    changed = true;
  }
  for (int i = 0; i < MAX_XINV; i++)
    if (isnan(dayS.eX[i]) && xActive(i) && !isnan(xinv[i].eTotal)) { dayS.eX[i] = xinv[i].eTotal; changed = true; }
  if (changed) daySave();

  // Leistung * Zeit; groessere Luecken (Display aus, Einstellungen offen) zaehlen nicht
  if (lastIntegMs) {
    float dtH = (now - lastIntegMs) / 3600000.0f;
    if (dtH > 0 && dtH < 120.0f / 3600.0f) {
      if (!isnan(flow.pPv) && flow.pPv > 0) dayS.pvWh += flow.pPv * dtH;
      float l = loadW();
      if (!isnan(l)) dayS.loadWh += l * dtH;
      if (!isnan(flow.pAkku)) {
        if (flow.pAkku > 0) dayS.battOutWh += flow.pAkku * dtH;
        else dayS.battInWh += -flow.pAkku * dtH;
      }
      // Batterie laedt aus dem AC-Netz: Wechselrichter nimmt Leistung auf. Immer mitzaehlen,
      // damit das Umschalten der Einstellung sofort fuer den ganzen Tag gilt.
      if (!isnan(flow.pAkku) && flow.pAkku < -50) {
        // AC-Aufnahme: aus der AC-Leistung des WR (< 0) oder aus der DC-Bilanz
        // (Ladung groesser als PV) – das groessere gilt, falls P fehlt oder anders zaehlt
        float acIn = fmaxf(0.0f, -(flow.pAkku + (isnan(flow.pPv) ? 0 : flow.pPv)));
        if (!isnan(flow.pInv)) acIn = fmaxf(acIn, -flow.pInv);
        acIn = fminf(acIn, -flow.pAkku);             // nie mehr als die Ladeleistung
        if (acIn > 0) {
          dayS.acInWh += acIn * dtH;
          float gridIn = isnan(flow.pGrid) ? 0 : fmaxf(0.0f, flow.pGrid);
          dayS.gridBattWh += fminf(acIn, gridIn) * dtH;   // Rest kam z. B. vom zweiten WR
        }
      }
    }
  }
  lastIntegMs = now;
  if (now - lastDaySave > DAY_SAVE_MS) daySave();
  computeToday();
}

// ---------------------------------------------------------------
// Bildschirme und Bedienung
// ---------------------------------------------------------------
enum Screen { SCR_FLOW, SCR_DETAIL, SCR_SETTINGS, SCR_INFO, SCR_HIST, SCR_NEWS,
              SCR_INV,       // Seite "Wechselrichter" (Tipp auf das Symbol in der Mitte)
              SCR_STRN };    // Namen der Strings (Tastatur)
static Screen   screen = SCR_FLOW;
enum Node { N_PV = 0, N_LOAD = 1, N_GRID = 2, N_BATT = 3 };
static int      detailSel = N_PV;
static uint32_t lastTouchMs = 0;
static bool     dimmed = false;
static int      appliedDuty = -1;    // zuletzt gesetzte Helligkeit (-1 = neu setzen)
static bool     needRedraw = true;

enum Action { A_NONE, A_FACTORY, A_OTA, A_DAYRESET, A_SDFORMAT };
static Action   confirmAct = A_NONE;
static String   confirmL1, confirmL2;

static String   toastText;
static uint16_t toastColor = C_TEXT;
static uint32_t toastUntil = 0;

static String   updateVersion;
static String   updateUrl;
static uint32_t lastUpdateCheck = 0;
static uint32_t updateWaitMs    = UPDATE_FIRST_CHECK_MS;

static void toast(const String& t, uint16_t col, uint32_t ms = 4000) {
  toastText = t;
  toastColor = col;
  toastUntil = millis() + ms;
  needRedraw = true;
}

static void askConfirm(Action a, const String& l1, const String& l2) {
  confirmAct = a;
  confirmL1 = l1;
  confirmL2 = l2;
  needRedraw = true;
}

// ---------------------------------------------------------------
// Hilfsfunktionen
// ---------------------------------------------------------------
// JSON-Puffer im internen RAM statt im PSRAM: das PSRAM liefert gleichzeitig
// das Bild ans Display – weniger Zugriffe dort = weniger Zucken beim Abruf.
struct InternalAllocator : ArduinoJson::Allocator {
  void* allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
  void deallocate(void* p) override { heap_caps_free(p); }
  void* reallocate(void* p, size_t n) override {
    return heap_caps_realloc(p, n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
};
static InternalAllocator intAlloc;

static double jd(JsonVariantConst v) {
  if (v.isNull()) return NAN;
  if (v.is<const char*>()) return atof(v.as<const char*>());
  return v.as<double>();
}

// Text aus JSON; fehlt das Feld, leerer Text (nicht "null")
static String js(JsonVariantConst v) {
  const char* p = v.as<const char*>();
  return p ? String(p) : String();
}

static String fmt(float v, int nachkomma) {
  if (isnan(v)) return "--";
  char buf[16];
  snprintf(buf, sizeof(buf), "%.*f", nachkomma, v);
  for (char* p = buf; *p; ++p) if (*p == '.') *p = ',';
  return String(buf);
}

// Leistung: unter 1 kW in W, darueber kW mit einer Nachkommastelle
static void powerParts(float w, String& num, String& unit) {
  if (isnan(w)) { num = "--"; unit = ""; return; }
  w = fabsf(w);
  if (w < 999.5f) { num = String((int)lroundf(w)); unit = "W"; }
  else { num = fmt(w / 1000.0f, 1); unit = "kW"; }
}
static String powerText(float w) {
  String n, u;
  powerParts(w, n, u);
  return u.length() ? n + " " + u : n;
}

// Energie in kWh (Wh als Eingabe)
static void energyParts(float wh, String& num, String& unit) {
  if (isnan(wh)) { num = "--"; unit = ""; return; }
  float kwh = fabsf(wh) / 1000.0f;
  if (kwh >= 10000.0f) { num = fmt(kwh / 1000.0f, 1); unit = "MWh"; }
  else if (kwh >= 1000.0f) { num = fmt(kwh, 0); unit = "kWh"; }
  else { num = fmt(kwh, 1); unit = "kWh"; }
}

static String dauerText(float h) {
  if (isnan(h) || h <= 0 || h > 99) return "";
  int m = (int)lroundf(h * 60);
  if (m < 60) return String(m) + " min";
  char buf[16];
  snprintf(buf, sizeof(buf), "%d:%02d h", m / 60, m % 60);
  return String(buf);
}

static int wifiBars() {
  if (WiFi.status() != WL_CONNECTED) return -1;
  int r = WiFi.RSSI();
  return r > -60 ? 3 : (r > -70 ? 2 : (r > -80 ? 1 : 0));
}

static String uhrzeit() {
  struct tm t;
  if (!localTime(t)) return "";
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  return String(buf);
}

// Batteriebetrieb der API kurz auf Deutsch
static String battModeText(const String& m) {
  if (m.length() == 0) return "--";
  if (m == "normal") return "Normal";
  if (m == "service") return "Service";
  if (m == "charge boost") return "Zwangsladung";
  if (m == "nearly depleted") return "Fast leer";
  if (m == "suspended") return "Pausiert";
  if (m == "calibrate") return "Kalibrierung";
  if (m == "grid support") return "Netzstützung";
  if (m == "deplete recovery") return "Tiefentladeschutz";
  if (m == "non operable (voltage)") return "Spannung außerhalb";
  if (m == "non operable (temperature)") return "Temperatur außerhalb";
  if (m == "preheating") return "Vorheizen";
  if (m == "startup") return "Start";
  if (m == "stopped (temperature)") return "Gestoppt (Temperatur)";
  if (m == "battery full") return "Voll";
  if (m == "disabled") return "Aus";
  return m;
}

// ---------------------------------------------------------------
// Fronius: lesen
// ---------------------------------------------------------------
// fast: kurze Wartezeiten (weitere Wechselrichter – einer, der nicht antwortet, soll
// die Abfrage des ersten nicht aufhalten)
static bool fetchJson(const String& host, const char* path, JsonDocument& doc, bool fast = false) {
  if (WiFi.status() != WL_CONNECTED || host.length() == 0) { lastHttp = -1; return false; }
  HTTPClient http;
  http.useHTTP10(true);   // kein "chunked" – Antwort direkt aus dem Datenstrom lesen
  http.setTimeout(fast ? 2500 : 4000);
  http.setConnectTimeout(fast ? 1500 : 3000);
  if (!http.begin("http://" + host + path)) { lastHttp = -1; return false; }
  int code = http.GET();
  lastHttp = code;
  if (code != 200) {
    Serial.printf("Fronius %s: HTTP %d\n", path, code);
    http.end();
    return false;
  }
  DeserializationError err = deserializeJson(doc, http.getStream());
  http.end();
  if (err) {
    Serial.printf("Fronius %s: JSON-Fehler %s\n", path, err.c_str());
    lastHttp = -2;
    return false;
  }
  return true;
}

static bool readPowerFlow(const String& host, FlowData& n, bool fast = false) {
  JsonDocument doc(&intAlloc);
  if (!fetchJson(host, "/solar_api/v1/GetPowerFlowRealtimeData.fcgi", doc, fast)) return false;
  JsonObjectConst d = doc["Body"]["Data"].as<JsonObjectConst>();
  if (d.isNull()) return false;
  JsonObjectConst site = d["Site"].as<JsonObjectConst>();
  n.pPv   = jd(site["P_PV"]);
  n.pAkku = jd(site["P_Akku"]);
  n.pGrid = jd(site["P_Grid"]);
  n.pLoad = jd(site["P_Load"]);
  n.battStandby = site["BatteryStandby"].as<bool>();
  n.backup = site["BackupMode"].as<bool>();
  n.eDay = jd(site["E_Day"]);
  n.eInvTotal = NAN;
  n.pInv = NAN;
  n.nInv = 0;
  for (JsonPairConst kv : d["Inverters"].as<JsonObjectConst>()) {
    JsonObjectConst inv = kv.value().as<JsonObjectConst>();
    n.nInv++;
    double soc = jd(inv["SOC"]);
    if (!isnan(soc)) { n.soc = soc; n.hasBatt = true; }
    n.battMode = js(inv["Battery_Mode"]);
    double e = jd(inv["E_Total"]);
    if (!isnan(e)) n.eInvTotal = isnan(n.eInvTotal) ? e : n.eInvTotal + e;
    double p = jd(inv["P"]);
    if (!isnan(p)) n.pInv = isnan(n.pInv) ? p : n.pInv + p;
  }
  if (!isnan(n.pAkku)) n.hasBatt = true;
  n.nSec = 0;
  for (JsonPairConst kv : d["SecondaryMeters"].as<JsonObjectConst>()) {
    if (n.nSec >= 4) break;
    JsonObjectConst m = kv.value().as<JsonObjectConst>();
    SecMeter& s = n.sec[n.nSec++];
    s.label = js(m["Label"]);
    s.p = jd(m["P"]);
    double loc = jd(m["MLoc"]);
    s.loc = isnan(loc) ? -1 : (int)lround(loc);
    String cat = js(m["Category"]);
    s.gen = cat == "METER_CAT_WR";
    if (!s.label.length()) s.label = s.gen ? "Wechselrichter" : "Zähler";
  }
  n.nOhm = 0;
  for (JsonPairConst kv : d["Smartloads"]["Ohmpilots"].as<JsonObjectConst>()) {
    if (n.nOhm >= 2) break;
    JsonObjectConst o = kv.value().as<JsonObjectConst>();
    n.ohmP[n.nOhm] = jd(o["P_AC_Total"]);
    n.ohmTemp[n.nOhm] = jd(o["Temperature"]);
    n.nOhm++;
  }
  n.valid = true;
  return true;
}

static bool isGenLoc(const FlowData& f, int loc) {
  for (int i = 0; i < f.nSec; i++) if (f.sec[i].gen && f.sec[i].loc == loc) return true;
  return false;
}

static bool readMeters(const String& host, const FlowData& f, MeterData& n) {
  JsonDocument doc(&intAlloc);
  if (!fetchJson(host, "/solar_api/v1/GetMeterRealtimeData.cgi?Scope=System", doc)) return false;
  JsonObjectConst d = doc["Body"]["Data"].as<JsonObjectConst>();
  if (d.isNull()) return false;
  double eGen = 0;
  bool anyGen = false;
  for (JsonPairConst kv : d) {
    JsonObjectConst m = kv.value().as<JsonObjectConst>();
    double locD = jd(m["Meter_Location_Current"]);
    int loc = isnan(locD) ? -1 : (int)lround(locD);
    if (loc == 0 && !n.valid) {                 // Einspeisepunkt (Netz)
      static const char* const V[3] = { "Voltage_AC_Phase_1", "Voltage_AC_Phase_2", "Voltage_AC_Phase_3" };
      static const char* const A[3] = { "Current_AC_Phase_1", "Current_AC_Phase_2", "Current_AC_Phase_3" };
      static const char* const P[3] = { "PowerReal_P_Phase_1", "PowerReal_P_Phase_2", "PowerReal_P_Phase_3" };
      for (int i = 0; i < 3; i++) {
        n.v[i] = jd(m[V[i]]);
        n.a[i] = jd(m[A[i]]);
        n.p[i] = jd(m[P[i]]);
      }
      n.freq = jd(m["Frequency_Phase_Average"]);
      n.eImp = jd(m["EnergyReal_WAC_Sum_Consumed"]);
      n.eExp = jd(m["EnergyReal_WAC_Sum_Produced"]);
      n.model = js(m["Details"]["Model"]);
      n.valid = !isnan(n.eImp) && !isnan(n.eExp);
    } else if (isGenLoc(f, loc)) {             // weiterer Wechselrichter (z. B. Hoymiles)
      double e = jd(m["EnergyReal_WAC_Sum_Produced"]);
      if (!isnan(e)) { eGen += e; anyGen = true; }
    }
  }
  n.genValid = anyGen;
  n.eGen = anyGen ? eGen : NAN;
  return true;
}

static bool readStorage(const String& host, StorageData& n) {
  JsonDocument doc(&intAlloc);
  if (!fetchJson(host, "/solar_api/v1/GetStorageRealtimeData.cgi?Scope=System", doc)) return false;
  // erster Speicher; mehrere Module (z. B. 2 x BYD) meldet der Controller zusammen
  for (JsonPairConst kv : doc["Body"]["Data"].as<JsonObjectConst>()) {
    JsonObjectConst c = kv.value()["Controller"].as<JsonObjectConst>();
    if (c.isNull()) continue;
    n.capWh    = jd(c["Capacity_Maximum"]);
    n.designWh = jd(c["DesignedCapacity"]);
    n.tempC    = jd(c["Temperature_Cell"]);
    n.voltDc   = jd(c["Voltage_DC"]);
    n.model    = js(c["Details"]["Model"]);
    n.model.trim();
    if (!n.model.length()) n.model = js(c["Details"]["Manufacturer"]);
    n.valid = true;
    return true;
  }
  return false;
}

// /components/readable ist ca. 15 kB gross und enthaelt das Typenschild als
// JSON-Text im JSON ("nameplate": "{\"capacity_wh\":12800,...}") sowie die
// Zaehler des Wechselrichters (in Ws). Statt alles zu parsen, wird der Datenstrom
// nach den wenigen benoetigten Schluesseln durchsucht – so braucht es fast keinen
// Speicher. Gibt es die Seite nicht (SnapINverter, aeltere Firmware), bleibt alles NAN.
// Letzter Abruf von /components/readable – fuer den Hinweis auf PV- und Batterie-Seite
// (wird nur im Abfrage-Task geschrieben, die Anzeige liest nur)
struct ReadableDiag {
  volatile int      code = 0;      // 0 = noch nie abgefragt, 200 = ok, sonst HTTP-Code bzw. < 0 Fehler
  volatile uint32_t ms = 0;        // Dauer
  volatile uint32_t bytes = 0;     // gelesene Zeichen
  volatile bool     cut = false;   // Lesen abgebrochen (Zeit)
  volatile bool     cnt = false;   // Zaehler gefunden
};
static ReadableDiag rdDiag;

static bool readBattInfo(const String& host, BattInfo& n) {
  if (WiFi.status() != WL_CONNECTED || host.length() == 0) return false;
  HTTPClient http;
  http.useHTTP10(true);
  // Der GEN24 baut die Seite (ca. 15 kB) erst zusammen – das dauert bei manchen Geraeten
  // deutlich laenger als die anderen Abfragen. Laeuft im Hintergrund, die Anzeige wartet nicht.
  http.setTimeout(12000);
  http.setConnectTimeout(3000);
  uint32_t tStart = millis();
  if (!http.begin("http://" + host + "/components/readable")) return false;
  int code = http.GET();
  rdDiag.code = code;
  rdDiag.bytes = 0;
  rdDiag.cut = false;
  if (code != 200) {
    rdDiag.ms = millis() - tStart;
    rdDiag.cnt = false;
    Serial.printf("Fronius /components/readable: HTTP %d nach %lu ms\n", code, (unsigned long)rdDiag.ms);
    http.end();
    return false;
  }
  // Schluessel ohne Anfuehrungszeichen: einige stehen im Typenschild als \"...\" (escaped)
  enum { K_SOH, K_MINSOC, K_MAXSOC, K_CAP, K_PV1, K_PV2, K_PV3, K_PV4, K_BIN, K_BOUT,
         K_P1, K_P2, K_P3, K_A1, K_A2, K_A3, K_V1, K_V2, K_V3, K_BKPSET,
         K_SV1, K_SV2, K_SV3, K_SV4, K_SA1, K_SA2, K_SA3, K_SA4, K_SW1, K_SW2, K_SW3, K_SW4,
         K_TAC, K_TDC, K_TBAT, K_TIN, K_ISO, K_UP, NK };
  // Je nach Firmware heissen die Zaehler mit oder ohne Typ-Endung (_U64),
  // z. B. PV_ENERGYACTIVE_ACTIVE_SUM_01 oder PV_ENERGYACTIVE_ACTIVE_SUM_01_U64.
  struct Key { const char* s; uint8_t slot; };
  static const Key KEYS[] = {
    { "\"BAT_VALUE_STATE_OF_HEALTH_RELATIVE_U16\"", K_SOH }, { "min_soc", K_MINSOC }, { "max_soc", K_MAXSOC },
    { "capacity_wh", K_CAP },
    { "PV_ENERGYACTIVE_ACTIVE_SUM_01\"", K_PV1 }, { "PV_ENERGYACTIVE_ACTIVE_SUM_01_U64\"", K_PV1 },
    { "PV_ENERGYACTIVE_ACTIVE_SUM_02\"", K_PV2 }, { "PV_ENERGYACTIVE_ACTIVE_SUM_02_U64\"", K_PV2 },
    { "PV_ENERGYACTIVE_ACTIVE_SUM_03\"", K_PV3 }, { "PV_ENERGYACTIVE_ACTIVE_SUM_03_U64\"", K_PV3 },
    { "PV_ENERGYACTIVE_ACTIVE_SUM_04\"", K_PV4 }, { "PV_ENERGYACTIVE_ACTIVE_SUM_04_U64\"", K_PV4 },
    { "BAT_ENERGYACTIVE_ACTIVECHARGE_SUM_01\"", K_BIN }, { "BAT_ENERGYACTIVE_ACTIVECHARGE_SUM_01_U64\"", K_BIN },
    { "BAT_ENERGYACTIVE_ACTIVEDISCHARGE_SUM_01\"", K_BOUT },
    { "BAT_ENERGYACTIVE_ACTIVEDISCHARGE_SUM_01_U64\"", K_BOUT },
    { "ACBRIDGE_POWERACTIVE_MEAN_01\"", K_P1 }, { "ACBRIDGE_POWERACTIVE_MEAN_01_F32\"", K_P1 },
    { "ACBRIDGE_POWERACTIVE_MEAN_02\"", K_P2 }, { "ACBRIDGE_POWERACTIVE_MEAN_02_F32\"", K_P2 },
    { "ACBRIDGE_POWERACTIVE_MEAN_03\"", K_P3 }, { "ACBRIDGE_POWERACTIVE_MEAN_03_F32\"", K_P3 },
    { "ACBRIDGE_CURRENT_ACTIVE_MEAN_01\"", K_A1 }, { "ACBRIDGE_CURRENT_ACTIVE_MEAN_01_F32\"", K_A1 },
    { "ACBRIDGE_CURRENT_ACTIVE_MEAN_02\"", K_A2 }, { "ACBRIDGE_CURRENT_ACTIVE_MEAN_02_F32\"", K_A2 },
    { "ACBRIDGE_CURRENT_ACTIVE_MEAN_03\"", K_A3 }, { "ACBRIDGE_CURRENT_ACTIVE_MEAN_03_F32\"", K_A3 },
    { "ACBRIDGE_VOLTAGE_MEAN_01\"", K_V1 }, { "ACBRIDGE_VOLTAGE_MEAN_01_F32\"", K_V1 },
    { "ACBRIDGE_VOLTAGE_MEAN_02\"", K_V2 }, { "ACBRIDGE_VOLTAGE_MEAN_02_F32\"", K_V2 },
    { "ACBRIDGE_VOLTAGE_MEAN_03\"", K_V3 }, { "ACBRIDGE_VOLTAGE_MEAN_03_F32\"", K_V3 },
    { "LEGACY_MODE_BACKUP_OPERATION_SYNC_DM_SYSTEMS_U16\"", K_BKPSET },
    { "PV_VOLTAGE_MEAN_01\"", K_SV1 }, { "PV_VOLTAGE_MEAN_01_F32\"", K_SV1 },
    { "PV_VOLTAGE_MEAN_02\"", K_SV2 }, { "PV_VOLTAGE_MEAN_02_F32\"", K_SV2 },
    { "PV_VOLTAGE_MEAN_03\"", K_SV3 }, { "PV_VOLTAGE_MEAN_03_F32\"", K_SV3 },
    { "PV_VOLTAGE_MEAN_04\"", K_SV4 }, { "PV_VOLTAGE_MEAN_04_F32\"", K_SV4 },
    { "PV_CURRENT_MEAN_01\"", K_SA1 }, { "PV_CURRENT_MEAN_01_F32\"", K_SA1 },
    { "PV_CURRENT_MEAN_02\"", K_SA2 }, { "PV_CURRENT_MEAN_02_F32\"", K_SA2 },
    { "PV_CURRENT_MEAN_03\"", K_SA3 }, { "PV_CURRENT_MEAN_03_F32\"", K_SA3 },
    { "PV_CURRENT_MEAN_04\"", K_SA4 }, { "PV_CURRENT_MEAN_04_F32\"", K_SA4 },
    { "PV_POWERACTIVE_MEAN_01\"", K_SW1 }, { "PV_POWERACTIVE_MEAN_01_F32\"", K_SW1 },
    { "PV_POWERACTIVE_MEAN_02\"", K_SW2 }, { "PV_POWERACTIVE_MEAN_02_F32\"", K_SW2 },
    { "PV_POWERACTIVE_MEAN_03\"", K_SW3 }, { "PV_POWERACTIVE_MEAN_03_F32\"", K_SW3 },
    { "PV_POWERACTIVE_MEAN_04\"", K_SW4 }, { "PV_POWERACTIVE_MEAN_04_F32\"", K_SW4 },
    // Zuordnung der Module laut Foren (Fronius dokumentiert sie nicht): 01 = AC, 03 = DC, 04 = Batterie
    { "MODULE_TEMPERATURE_MEAN_01\"", K_TAC }, { "MODULE_TEMPERATURE_MEAN_01_F32\"", K_TAC },
    { "MODULE_TEMPERATURE_MEAN_03\"", K_TDC }, { "MODULE_TEMPERATURE_MEAN_03_F32\"", K_TDC },
    { "MODULE_TEMPERATURE_MEAN_04\"", K_TBAT }, { "MODULE_TEMPERATURE_MEAN_04_F32\"", K_TBAT },
    // Achtung: DEVICE_TEMPERATURE_AMBIENTEMEAN (mit E, ohne _01) meldet auch der BYD-Speicher – nicht verwenden
    { "DEVICE_TEMPERATURE_AMBIENTMEAN_01\"", K_TIN }, { "DEVICE_TEMPERATURE_AMBIENTMEAN_01_F32\"", K_TIN },
    { "ISO_RESISTANCE_MEAN\"", K_ISO }, { "ISO_RESISTANCE_MEAN_F32\"", K_ISO },
    { "DEVICE_TIME_UPTIME_SUM\"", K_UP }, { "DEVICE_TIME_UPTIME_SUM_F32\"", K_UP } };
  static const int NKEYS = sizeof(KEYS) / sizeof(KEYS[0]);
  static size_t keyLen[NKEYS] = { 0 };
  if (!keyLen[0]) for (int k = 0; k < NKEYS; k++) keyLen[k] = strlen(KEYS[k].s);
  double val[NK];
  for (int k = 0; k < NK; k++) val[k] = NAN;
  char win[64];                     // laengster Schluessel (LEGACY_MODE_...) hat 49 Zeichen
  size_t wl = 0;
  int want = -1;
  char num[24];
  int nl = 0;
  WiFiClient* st = http.getStreamPtr();
  uint32_t t0 = millis(), lastData = millis(), nb = 0;
  bool cut = false;
  while (http.connected() || st->available()) {
    if (millis() - t0 > 20000) { cut = true; break; }
    if (!st->available()) {
      if (millis() - lastData > 6000) { cut = true; break; }
      delay(2);
      continue;
    }
    lastData = millis();
    char c = (char)st->read();
    nb++;
    if (want >= 0) {
      bool digit = c >= '0' && c <= '9';
      if (digit || (nl > 0 && (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-')) || (nl == 0 && c == '-')) {
        if (nl < (int)sizeof(num) - 1) num[nl++] = c;
        continue;
      }
      if (nl == 0 && (c == ' ' || c == '"' || c == '\\' || c == ':')) continue;
      num[nl] = 0;
      if (nl > 0 && isnan(val[want])) val[want] = atof(num);
      want = -1;
      nl = 0;
    }
    if (wl == sizeof(win)) { memmove(win, win + 1, sizeof(win) - 1); wl--; }
    win[wl++] = c;
    if (c != '"' && c != 'h' && c != 'c' && c != '6') continue;   // alle Schluessel enden auf eines davon
    for (int k = 0; k < NKEYS; k++) {
      size_t kl = keyLen[k];
      if (wl >= kl && memcmp(win + wl - kl, KEYS[k].s, kl) == 0) { want = KEYS[k].slot; nl = 0; break; }
    }
  }
  http.end();
  n.soh    = val[K_SOH];
  n.minSoc = val[K_MINSOC];
  n.maxSoc = val[K_MAXSOC];
  n.capWh  = val[K_CAP];
  n.bkpSet = val[K_BKPSET];
  n.valid  = !isnan(val[K_SOH]) || !isnan(val[K_MINSOC]) || !isnan(val[K_CAP]);
  // Zaehler: Ws -> Wh; PV als Summe aller Strings
  double pv = NAN;
  for (int k = K_PV1; k <= K_PV4; k++)
    if (!isnan(val[k]) && val[k] >= 0) pv = (isnan(pv) ? 0 : pv) + val[k] / 3600.0;
  n.cPv = pv;
  n.cBattIn  = isnan(val[K_BIN])  ? NAN : val[K_BIN] / 3600.0;
  n.cBattOut = isnan(val[K_BOUT]) ? NAN : val[K_BOUT] / 3600.0;
  for (int i = 0; i < 3; i++) {
    n.phP[i] = val[K_P1 + i];
    n.phA[i] = val[K_A1 + i];
    n.phV[i] = val[K_V1 + i];
  }
  for (int i = 0; i < MAX_STR; i++) {
    n.strV[i]  = val[K_SV1 + i];
    n.strA[i]  = val[K_SA1 + i];
    n.strW[i]  = val[K_SW1 + i];
    n.strWh[i] = isnan(val[K_PV1 + i]) ? NAN : val[K_PV1 + i] / 3600.0;
  }
  n.tAc    = val[K_TAC];
  n.tDc    = val[K_TDC];
  n.tBat   = val[K_TBAT];
  n.tIn    = val[K_TIN];
  n.isoOhm = val[K_ISO];
  n.upH    = isnan(val[K_UP]) ? NAN : val[K_UP] / 3600.0;
  Serial.printf("Speicher-Typenschild: %.0f Wh, SOC min %.0f / max %.0f %%, SOH %.0f %%\n", n.capWh, n.minSoc,
                n.maxSoc, n.soh);
  rdDiag.ms = millis() - tStart;
  rdDiag.bytes = nb;
  rdDiag.cut = cut;
  rdDiag.cnt = !isnan(n.cPv) || !isnan(n.cBattIn);
  Serial.printf("Zaehler WR: PV %.0f Wh, Batterie geladen %.0f / entladen %.0f Wh (%lu Zeichen, %lu ms%s)\n", n.cPv,
                n.cBattIn, n.cBattOut, (unsigned long)nb, (unsigned long)rdDiag.ms, cut ? ", abgebrochen" : "");
  return n.valid || !isnan(n.cPv) || !isnan(n.cBattIn) || !isnan(n.phP[0]);
}

// ---------------------------------------------------------------
// Abfrage im Hintergrund (zweiter Prozessorkern)
// Die Anfragen an den Wechselrichter dauern je nach Geraet bis zu einigen
// Sekunden. Liefen sie in loop(), waere das Display so lange taub fuer
// Beruehrungen. Darum holt ein eigener Task die Daten und legt sie in
// "pending" ab; loop() uebernimmt sie, sobald sie da sind.
//   netMx  – immer nur ein Netzzugriff gleichzeitig (Abfrage, Test, Update, WLAN-Suche)
//   dataMx – Uebergabe der Daten und der Wechselrichter-Adresse
// ---------------------------------------------------------------
struct PollResult {
  bool ok = false;
  FlowData f;
  bool meterOk = false;
  MeterData m;
  bool storOk = false;
  StorageData st;
  bool binfOk = false;
  BattInfo bi;
  int  xIdx = -1;                  // in diesem Durchgang abgefragter weiterer Fronius (-1 = keiner)
  bool xOk = false;                // ... hat geantwortet
  FlowData fx;
};
static SemaphoreHandle_t netMx = nullptr;
static SemaphoreHandle_t dataMx = nullptr;
static PollResult        pending;
static volatile bool     pendingNew = false;
static volatile bool     pollPaused = false;   // in den Einstellungen keine Abfrage
static volatile bool     pollNow = false;      // sofort abfragen (nach dem Start, nach Speichern)

struct NetLock {
  NetLock() { if (netMx) xSemaphoreTake(netMx, portMAX_DELAY); }
  ~NetLock() { if (netMx) xSemaphoreGive(netMx); }
};

static String hostCopy() {
  if (dataMx) xSemaphoreTake(dataMx, portMAX_DELAY);
  String h = froniusHost;
  if (dataMx) xSemaphoreGive(dataMx);
  return h;
}
static String xHostCopy(int i) {       // leer, wenn der Platz nicht aktiv ist
  if (dataMx) xSemaphoreTake(dataMx, portMAX_DELAY);
  String h = xActive(i) ? xHost[i] : String();
  if (dataMx) xSemaphoreGive(dataMx);
  return h;
}
static uint32_t xNextFetch[MAX_XINV] = { 0, 0, 0, 0 };   // WR antwortet nicht: erst nach 1 min wieder
static int      xTurn = 0;                               // reihum: wer ist als Naechster dran

// Alle Abfragen nacheinander; der Speicher nur jede Minute
static void fetchAll(const String& host, PollResult& r) {
  NetLock lock;
  r.ok = readPowerFlow(host, r.f);
  if (!r.ok) return;
  r.meterOk = readMeters(host, r.f, r.m);       // ohne Smart Meter geht der Energiefluss trotzdem
  if (r.f.hasBatt && millis() >= nextStorageFetch) {
    r.storOk = readStorage(host, r.st);
    nextStorageFetch = millis() + (r.storOk ? 60000UL : 10UL * 60000UL);
  }
  // Typenschild und Zaehler des Wechselrichters – jede Minute, ohne Antwort stuendlich
  // (die Seite gibt es nur beim GEN24)
  // Im Ersatzstrom alle 10 s (Last je Phase), beim Wechsel in den Ersatzstrom sofort
  static bool wasBackup = false;
  if (r.f.backup && !wasBackup) nextBattInfoFetch = 0;
  wasBackup = r.f.backup;
  if (millis() >= nextBattInfoFetch) {
    r.binfOk = readBattInfo(host, r.bi);
    // ohne Antwort alle 5 min neu (frueher stuendlich – ein langsamer GEN24 fiel so den ganzen Tag aus)
    nextBattInfoFetch = millis() + (r.binfOk ? (r.f.backup ? 10000UL : 60000UL) : 5UL * 60000UL);
  }
  // weitere Fronius: pro Durchgang nur EINER (reihum), mit kurzen Wartezeiten –
  // die Anzeige bleibt ruhig, auch wenn einer nicht antwortet (dann 1 min Pause)
  for (int k = 0; k < MAX_XINV; k++) {
    int i = (xTurn + k) % MAX_XINV;
    String hx = xHostCopy(i);
    if (!hx.length() || millis() < xNextFetch[i]) continue;
    int keep = lastHttp;                        // Meldungen beziehen sich auf den ersten WR
    r.xIdx = i;
    r.xOk = readPowerFlow(hx, r.fx, true);
    lastHttp = keep;
    xNextFetch[i] = r.xOk ? 0 : millis() + 60000UL;
    xTurn = (i + 1) % MAX_XINV;
    break;
  }
}

// Werte eines weiteren WR gelten 3 min – bei langsamer Abfrage und mehreren WR entsprechend laenger
static uint32_t xValidMs() {
  uint32_t n = (uint32_t)xActiveCount();
  uint32_t ms = 3UL * n * pollMs;
  return ms > 3UL * 60000UL ? ms : 3UL * 60000UL;
}

// Plausibilitaet: wird der Hausverbrauch mit den weiteren WR laengere Zeit negativ, ist
// vermutlich ein Erzeuger doppelt erfasst (per Smart Meter UND per IP).
static void checkDuplicate(float rawLoad) {   // rawLoad: P_Load(WR1) - P(weitere), API-Vorzeichen
  static uint32_t badSince = 0, okSince = 0;
  uint32_t now = millis();
  bool bad = xActiveCount() > 0 && !isnan(rawLoad) && rawLoad > 100.0f;   // > 100 W "Erzeugung" im Haus
  if (bad) {
    okSince = 0;
    if (!badSince) badSince = now;
    if (now - badSince > 5UL * 60000UL) dupWarn = true;
  } else {
    badSince = 0;
    if (!okSince) okSince = now;
    if (now - okSince > 10UL * 60000UL || xActiveCount() == 0) dupWarn = false;
  }
}

// Ergebnis uebernehmen (nur aus loop() bzw. dem Haupt-Task)
static void applyPoll(const PollResult& r) {
  if (r.ok) {
    flow = r.f;
    if (r.meterOk) meter = r.m;
    if (r.storOk) storage = r.st;
    if (r.binfOk) battInfo = r.bi;
    if (r.xIdx >= 0 && r.xOk && xActive(r.xIdx)) {
      XInvData& x = xinv[r.xIdx];
      // Datamanager nachts: Inverters leer -> keine Leistung = 0 W
      x.p = !isnan(r.fx.pInv) ? r.fx.pInv : (r.fx.nInv == 0 ? 0.0f : NAN);
      if (isnan(x.p) && !isnan(r.fx.pPv)) x.p = r.fx.pPv;
      if (!isnan(r.fx.eInvTotal)) x.eTotal = r.fx.eInvTotal;
      x.nInv = (uint8_t)r.fx.nInv;
      x.snap = !isnan(r.fx.eDay);
      x.lastOk = millis();
    }
    uint32_t vm = xValidMs();
    for (int i = 0; i < MAX_XINV; i++)
      xinv[i].valid = xActive(i) && xinv[i].lastOk && millis() - xinv[i].lastOk < vm;
    // Der erste WR kennt die weiteren nicht: deren Erzeugung fehlt in P_Load
    // (P_Load wird dann sogar positiv). Hausverbrauch = P_Load(WR1) - Summe P(weitere).
    float xp = xInvW();
    if (xp > 0 && !isnan(flow.pLoad)) {
      float raw = flow.pLoad - xp;
      checkDuplicate(raw);
      flow.pLoad = fminf(raw, 0.0f);
    } else {
      checkDuplicate(NAN);
    }
    failCount = 0;
    lastOkTime = uhrzeit();
    dayUpdate();
    histSample();
  } else {
    failCount++;
  }
  lastPoll = millis();
  needRedraw = true;
}

static void pollTask(void*) {
  uint32_t last = 0;
  for (;;) {
    uint32_t iv = (failCount > 0 && pollMs > FAIL_RETRY_MS) ? FAIL_RETRY_MS : pollMs;
    bool due = pollNow || last == 0 || millis() - last >= iv;
    String host = hostCopy();
    if (!pollPaused && due && host.length() && WiFi.status() == WL_CONNECTED) {
      pollNow = false;
      last = millis();
      PollResult r;
      fetchAll(host, r);
      xSemaphoreTake(dataMx, portMAX_DELAY);
      pending = r;
      pendingNew = true;
      xSemaphoreGive(dataMx);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

// Sofort abfragen und warten (Speichern der Einstellungen); true = erreichbar
static bool pollFronius() {
  PollResult r;
  fetchAll(hostCopy(), r);
  applyPoll(r);
  return r.ok;
}

// ---------------------------------------------------------------
// Update: neueste Version auf GitHub abfragen und ggf. installieren
// ---------------------------------------------------------------
static long versionNum(const String& v) {
  int a = 0, b = 0, c = 0;
  const char* p = v.c_str();
  if (*p == 'v' || *p == 'V') p++;
  sscanf(p, "%d.%d.%d", &a, &b, &c);
  return a * 1000000L + b * 1000L + c;
}

static bool otaPossible() { return esp_ota_get_next_update_partition(nullptr) != nullptr; }

static String updateErr;

static bool fetchLatest(JsonDocument& doc) {
  size_t blk = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  String info = " (WLAN " + String(WiFi.RSSI()) + " dBm, RAM " + String((unsigned)(blk / 1024)) + " kB)";
  Serial.printf("Update-Pruefung:%s\n", info.c_str());
  WiFiClientSecure client;
  client.setInsecure();
  client.setHandshakeTimeout(20);
  HTTPClient http;
  http.setTimeout(15000);
  http.setConnectTimeout(10000);
  http.useHTTP10(true);
  if (!http.begin(client, "https://api.github.com/repos/" GITHUB_REPO "/releases/latest")) {
    updateErr = "Verbindung nicht möglich" + info;
    return false;
  }
  http.setUserAgent("fronius-display/" FW_VERSION);
  http.addHeader("Accept", "application/vnd.github+json");
  int code = http.GET();
  if (code != 200) {
    if (code == HTTPC_ERROR_CONNECTION_REFUSED) updateErr = "Verbindung fehlgeschlagen" + info;
    else if (code == HTTPC_ERROR_READ_TIMEOUT) updateErr = "Zeitüberschreitung" + info;
    else if (code < 0) updateErr = HTTPClient::errorToString(code) + info;
    else if (code == 404) updateErr = "noch keine Version veröffentlicht";
    else if (code == 403 || code == 429) updateErr = "GitHub: zu viele Abfragen (HTTP " + String(code) + "), später erneut";
    else updateErr = "GitHub antwortet HTTP " + String(code);
    Serial.printf("Update-Pruefung: HTTP %d %s\n", code, updateErr.c_str());
    http.end();
    return false;
  }
  JsonDocument filter;
  filter["tag_name"] = true;
  filter["assets"][0]["name"] = true;
  filter["assets"][0]["browser_download_url"] = true;
  DeserializationError err = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
  http.end();
  if (err) {
    updateErr = String("Antwort unvollständig (") + err.c_str() + ")" + info;
    return false;
  }
  return true;
}

// Kurze Anfrage an github.com ohne Weiterleitung; liefert den HTTP-Code und ggf. "Location".
static int ghRequest(const char* method, const String& url, String* location, const String& info) {
  WiFiClientSecure client;
  client.setInsecure();
  client.setHandshakeTimeout(20);
  HTTPClient http;
  http.setTimeout(15000);
  http.setConnectTimeout(10000);
  http.useHTTP10(true);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!http.begin(client, url)) {
    updateErr = "Verbindung nicht möglich" + info;
    return HTTPC_ERROR_CONNECTION_REFUSED;
  }
  http.setUserAgent("fronius-display/" FW_VERSION);
  const char* keys[] = { "Location" };
  http.collectHeaders(keys, 1);
  int code = http.sendRequest(method);
  if (location) *location = http.header("Location");
  http.end();
  Serial.printf("Update-Pruefung: %s %s -> %d\n", method, url.c_str(), code);
  if (code < 0)
    updateErr = (code == HTTPC_ERROR_READ_TIMEOUT ? String("Zeitüberschreitung") : HTTPClient::errorToString(code)) + info;
  return code;
}

// Neueste Version ueber die Weiterleitung von github.com/<repo>/releases/latest
// (-> .../releases/tag/vX.Y.Z). Kurze Antwort ohne JSON und ohne die API-Grenze von 60 Abfragen/h.
// true = Abfrage hat geklappt; tag ohne "v", url leer, wenn die Update-Datei (noch) fehlt.
static bool latestByRedirect(String& tag, String& url) {
  size_t blk = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  String info = " (WLAN " + String(WiFi.RSSI()) + " dBm, RAM " + String((unsigned)(blk / 1024)) + " kB)";
  String loc;
  int code = ghRequest("HEAD", "https://github.com/" GITHUB_REPO "/releases/latest", &loc, info);
  int p = loc.lastIndexOf("/tag/");
  if ((code != 301 && code != 302) || p < 0) {
    if (code >= 0) updateErr = "GitHub antwortet HTTP " + String(code) + info;
    return false;
  }
  String t = loc.substring(p + 5);
  t.trim();
  tag = t;
  if (tag.startsWith("v") || tag.startsWith("V")) tag.remove(0, 1);
  url = "";
  if (versionNum(tag) <= versionNum(FW_VERSION)) return true;     // nichts Neues – Datei egal
  String file = "https://github.com/" GITHUB_REPO "/releases/download/" + t + "/" OTA_PREFIX + tag + OTA_SUFFIX;
  int c2 = ghRequest("HEAD", file, nullptr, info);
  if (c2 == 301 || c2 == 302 || c2 == 200) url = file;
  else if (c2 == 404) Serial.println("Update-Pruefung: Update-Datei fehlt noch (Release im Bau?)");
  else return false;
  return true;
}

static bool checkForUpdate() {
  if (WiFi.status() != WL_CONNECTED) { updateErr = "kein WLAN"; return false; }
  NetLock lock;
  String tag, url;
  if (!latestByRedirect(tag, url)) {
    // Ersatzweg: GitHub-API (laengere JSON-Antwort)
    String errRedirect = updateErr;
    JsonDocument doc;
    if (!fetchLatest(doc)) {
      delay(1500);
      doc.clear();
      if (!fetchLatest(doc)) {
        if (errRedirect.length()) updateErr = errRedirect;
        return false;
      }
    }
    tag = doc["tag_name"] | "";
    if (tag.startsWith("v") || tag.startsWith("V")) tag.remove(0, 1);
    url = "";
    for (JsonObject a : doc["assets"].as<JsonArray>()) {
      String name = a["name"] | "";
      if (name.startsWith(OTA_PREFIX) && name.endsWith(OTA_SUFFIX)) url = a["browser_download_url"] | "";
    }
  }
  updateErr = "";
  Serial.printf("Update-Pruefung: installiert %s, aktuell %s\n", FW_VERSION, tag.c_str());
  String neu = (tag.length() && versionNum(tag) > versionNum(FW_VERSION)) ? tag : "";
  if (neu != updateVersion || url != updateUrl) {
    updateVersion = neu;
    updateUrl = neu.length() ? url : "";
    needRedraw = true;
  }
  return true;
}

static int otaLastPct = -1;

static void otaProgressScreen(int pct, const String& title) {
  if (pct >= 0 && pct == otaLastPct) return;
  canvas.setFont(&fT.font);
  canvas.setTextSize(1);
  canvas.setTextDatum(MC_DATUM);
  if (pct < 0) {
    canvas.fillScreen(C_BG);
    canvas.setTextColor(C_TEXT);
    canvas.drawString(title, 400, 180);
    canvas.drawRoundRect(100, 230, 600, 40, 10, C_DIM);
    pushAll();
    otaLastPct = 0;
    return;
  }
  otaLastPct = pct;
  canvas.fillRoundRect(104, 234, 592 * pct / 100, 32, 8, C_ACC_GRN);
  canvas.fillRect(330, 290, 140, 40, C_BG);
  canvas.setTextColor(C_TEXT);
  canvas.drawString(String(pct) + " %", 400, 310);
  disp::copyRect((const uint16_t*)canvas.getBuffer(), 100, 230, 600, 100);
}

static void doOta() {
  if (!otaPossible()) {
    toast("Update nur per Web-Installer möglich", C_ACC_ORG, 8000);
    return;
  }
  if (updateUrl.length() == 0) {
    checkForUpdate();
    if (updateUrl.length() == 0) {
      toast("Update-Datei noch nicht bereit – später erneut versuchen", C_ACC_ORG, 8000);
      return;
    }
  }
  daySave();                                   // Tageswerte vor dem Neustart sichern
  histFlush();
  pollPaused = true;
  NetLock lock;
  baseValid = false;
  otaProgressScreen(-1, "Installiere Update " + updateVersion + " ...");
  WiFiClientSecure client;
  client.setInsecure();
  httpUpdate.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.onProgress([](int cur, int total) {
    if (total > 0) otaProgressScreen((int)((int64_t)cur * 100 / total), "");
  });
  t_httpUpdate_return r = httpUpdate.update(client, updateUrl);
  if (r == HTTP_UPDATE_OK) {
    otaProgressScreen(100, "");
    canvas.fillRect(0, 160, 800, 40, C_BG);
    canvas.setTextColor(C_TEXT);
    canvas.drawString("Update installiert – Neustart", 400, 180);
    pushAll();
    delay(1500);
    ESP.restart();
  }
  Serial.printf("Update fehlgeschlagen: %s\n", httpUpdate.getLastErrorString().c_str());
  toast("Update fehlgeschlagen", C_ACC_ORG, 8000);
  needRedraw = true;
}

// ---------------------------------------------------------------
// Geometrie
// ---------------------------------------------------------------
static const int M = 10;
static const int HEAD = 50;

struct Rect { int x, y, w, h; };
static bool hit(const Rect& r, int px, int py) {
  return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

static const Rect R_HEADER = { 0, 0, 800, HEAD };
static const Rect R_GEAR   = { 112, 0, 60, HEAD };
static const Rect R_BACK   = { 800 - M - 170, 5, 170, HEAD - 8 };
// Kopfzeile rechts: Uhrzeit | i (Info) | WLAN
static const int WIFI_X = 800 - M - 20;
static const int INFO_X = WIFI_X - 44;
static const Rect R_INFO   = { INFO_X - 26, 0, 52, HEAD };
static const Rect R_HIST   = { 178, 0, 56, HEAD };   // Verlauf (neben dem Zahnrad, nur mit SD-Karte)
static const Rect R_EYE    = { 240, 0, 56, HEAD };   // Auge: normale Ansicht <-> grosse Zahlen
static const Rect R_YES    = { 140, 270, 240, 80 };
static const Rect R_NO     = { 420, 270, 240, 80 };

// Energiefluss: linkes Quadrat 480 x 430 unter der Kopfzeile
static const int CX = 240, CY = HEAD + 215;      // Mitte (Wechselrichter)
static const int R_CENTER = 48;
static const int R_OUT = 66, R_IN = 48;          // Segmentring aussen / innen
static const int NODE_X[4] = { 96, 384, 96, 384 };              // PV, Verbraucher, Netz, Batterie
static const int NODE_Y[4] = { HEAD + 82, HEAD + 82, HEAD + 330, HEAD + 330 };

// Rechte Spalte "Heute"
static const Rect R_TODAY = { 490, HEAD + 10, 300, 480 - HEAD - 20 };

// Ansicht "Grosse Zahlen": vier Kacheln, Reihenfolge wie NODE_X/NODE_Y
static Rect bigTile(int i) { return { M + (i % 2) * 395, HEAD + 4 + (i / 2) * 212, 385, 204 }; }

// ---------------------------------------------------------------
// Zeichnen – Bausteine
// ---------------------------------------------------------------
static void text(const String& s, int x, int y, uint16_t col, textdatum_t datum) {
  canvas.setTextColor(col);
  canvas.setTextDatum(datum);
  canvas.drawString(s, x, y);
}

// Zahl gross, Einheit kleiner und grau, gemeinsame Grundlinie.
// align: 0 = mittig um x, 1 = rechtsbuendig an x, 2 = linksbuendig ab x
static void numUnit(const String& num, const String& unit, int x, int yBase, int align, MemFont& fn,
                    MemFont& fu, uint16_t cn, uint16_t cu = C_DIM) {
  useFont(fn);
  int wn = canvas.textWidth(num);
  int wu = 0;
  if (unit.length()) {
    useFont(fu);
    wu = canvas.textWidth(unit) + 4;
  }
  int tot = wn + wu;
  int x0 = align == 0 ? x - tot / 2 : (align == 1 ? x - tot : x);
  useFont(fn);
  text(num, x0, yBase, cn, textdatum_t::baseline_left);
  if (wu) {
    useFont(fu);
    text(unit, x0 + wn + 4, yBase, cu, textdatum_t::baseline_left);
  }
}

static void button(const Rect& r, const String& label, bool selected, uint16_t base = C_BTN,
                   uint16_t txt = C_TEXT, bool small = false) {
  canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 12, selected ? C_BTN_SEL : base);
  if (selected) canvas.drawRoundRect(r.x, r.y, r.w, r.h, 12, C_ACC_GRN);
  if (small) fitFont(label, r.w - 12, &fT, &fS);
  else fitFont(label, r.w - 16, &fB, &fT, &fS);
  text(label, r.x + r.w / 2, r.y + r.h / 2, selected ? C_SEL_TXT : txt, MC_DATUM);
}

static void drawGear(int cx, int cy, uint16_t col, uint16_t hole) {
  for (int i = 0; i < 8; i++) {
    float a = i * 45.0f;
    canvas.fillArc(cx, cy, 11, 17, a - 11, a + 11, col);
  }
  canvas.fillSmoothCircle(cx, cy, 13, col);
  canvas.fillSmoothCircle(cx, cy, 5, hole);
}

// Info-Taste: Ring mit "i"
static void drawInfoIcon(int cx, int cy, uint16_t col, uint16_t bg) {
  canvas.fillSmoothCircle(cx, cy, 13, col);
  canvas.fillSmoothCircle(cx, cy, 11, bg);
  canvas.fillSmoothCircle(cx, cy - 6, 2, col);
  canvas.fillRect(cx - 1, cy - 2, 3, 10, col);
}

// Verlauf-Taste: drei Balken
static void drawHistIcon(int cx, int cy, uint16_t col) {
  canvas.fillRect(cx - 13, cy + 2, 7, 10, col);
  canvas.fillRect(cx - 3, cy - 6, 7, 18, col);
  canvas.fillRect(cx + 7, cy - 12, 7, 24, col);
}

// Auge: Umschalter fuer die Ansicht mit grossen Zahlen
static void drawEyeIcon(int cx, int cy, uint16_t col) {
  canvas.fillArc(cx, cy + 9, 19, 21, 207, 333, col);
  canvas.fillArc(cx, cy - 9, 19, 21, 27, 153, col);
  canvas.fillSmoothCircle(cx, cy, 5, col);
}

static void drawWifi(int cx, int cy, int bars) {
  for (int i = 0; i < 3; i++) {
    int r1 = 8 + i * 7;
    uint16_t col = bars < 0 ? C_ACC_RED : (bars > i ? C_TEXT : C_OFF);
    canvas.fillArc(cx, cy, r1 - 3, r1, 225, 315, col);
  }
  canvas.fillSmoothCircle(cx, cy - 1, 3, bars < 0 ? C_ACC_RED : C_TEXT);
  if (bars < 0) canvas.drawLine(cx - 14, cy - 24, cx + 14, cy + 2, C_ACC_RED);
}

static void pushRegion(const Rect& r) {
  disp::copyRect((const uint16_t*)canvas.getBuffer(), r.x, r.y, r.w, r.h);
}

static void drawDialog() {
  if (confirmAct == A_NONE) return;
  canvas.fillRect(0, 0, 800, 480, 0x0000);
  canvas.fillSmoothRoundRect(110, 100, 580, 280, 16, C_TILE);
  canvas.drawRoundRect(110, 100, 580, 280, 16, C_ACC_ORG);
  fitFont(confirmL1, 540, &fB, &fT);
  text(confirmL1, 400, 160, C_TEXT, MC_DATUM);
  fitFont(confirmL2, 540, &fB, &fT, &fS);
  if (canvas.textWidth(confirmL2) <= 540) {
    text(confirmL2, 400, 205, C_TEXT, MC_DATUM);
  } else {                                     // zu lang: an der Leerstelle nahe der Mitte umbrechen
    int mid = confirmL2.length() / 2, cut = -1;
    for (int d = 0; d < mid && cut < 0; d++) {
      if (confirmL2[mid + d] == ' ') cut = mid + d;
      else if (confirmL2[mid - d] == ' ') cut = mid - d;
    }
    String a = cut > 0 ? confirmL2.substring(0, cut) : confirmL2;
    String b = cut > 0 ? confirmL2.substring(cut + 1) : String();
    fitFont(a.length() > b.length() ? a : b, 540, &fT, &fS, &fXS);
    text(a, 400, 195, C_TEXT, MC_DATUM);
    text(b, 400, 225, C_TEXT, MC_DATUM);
  }
  button(R_YES, "Ja", false, C_BTN_RED);
  button(R_NO, "Abbrechen", false);
}

static void showMessage(const String& s, const String& s2 = String()) {
  baseValid = false;
  canvas.fillScreen(C_BG);
  fitFont(s, 760, &fB, &fT);
  text(s, 400, s2.length() ? 220 : 240, C_TEXT, MC_DATUM);
  if (s2.length()) {
    fitFont(s2, 760, &fT, &fS);
    text(s2, 400, 268, C_DIM, MC_DATUM);
  }
  pushAll();
}

// Startbildschirm beim Hochfahren: Name, Version, Urheber, Lizenz – unten der aktuelle Schritt
static uint32_t splashSince = 0;
static void splash(const String& status) {
  if (!splashSince) splashSince = millis();
  baseValid = false;
  canvas.fillScreen(C_BG);
  int cx = 400, cy = 105;                                   // Sonne
  canvas.fillSmoothCircle(cx, cy, 26, C_SUN);
  for (int i = 0; i < 8; i++) {
    float a = i * PI / 4;
    canvas.drawWideLine(cx + 36 * cosf(a), cy + 36 * sinf(a), cx + 50 * cosf(a), cy + 50 * sinf(a), 3.0f, C_SUN);
  }
  useFont(fM);
  text("Display für Fronius", 400, 196, C_TEXT, MC_DATUM);
  useFont(fB);
  text("Version " FW_VERSION, 400, 248, C_SUN, MC_DATUM);
  useFont(fS);
  text("© 2026 Alexander Pietz (AlPi-BRV)", 400, 304, C_TEXT, MC_DATUM);
  String lic = "PolyForm Noncommercial 1.0.0 – private Nutzung frei, kommerziell nur mit Zustimmung";
  fitFont(lic, 760, &fS, &fXS);
  text(lic, 400, 334, C_DIM, MC_DATUM);
  useFont(fXS);
  text("github.com/AlPi-BRV/fronius-display", 400, 362, C_ACC_BLUE, MC_DATUM);
  text("Kein Produkt der Fronius International GmbH", 400, 390, C_DIM, MC_DATUM);
  if (status.length()) {
    fitFont(status, 760, &fT, &fS);
    text(status, 400, 438, C_DIM, MC_DATUM);
  }
  pushAll();
}

// ---------------------------------------------------------------
// Symbole (eigene, schlichte Formen)
// ---------------------------------------------------------------
static void iconSun(int x, int y, uint16_t c) {
  canvas.fillSmoothCircle(x, y, 11, c);
  for (int i = 0; i < 8; i++) {
    float a = i * PI / 4;
    canvas.drawWideLine(x + 16 * cosf(a), y + 16 * sinf(a), x + 22 * cosf(a), y + 22 * sinf(a), 1.5f, c);
  }
}

static void iconHouse(int x, int y, uint16_t c) {
  canvas.fillTriangle(x - 21, y, x, y - 19, x + 21, y, c);
  canvas.fillRect(x - 14, y, 29, 19, c);
  canvas.fillRect(x - 4, y + 7, 9, 12, C_TILE);
}

static void iconPylon(int x, int y, uint16_t c) {
  canvas.drawWideLine(x - 12, y + 20, x - 3, y - 20, 1.5f, c);
  canvas.drawWideLine(x + 12, y + 20, x + 3, y - 20, 1.5f, c);
  canvas.drawWideLine(x - 16, y - 10, x + 16, y - 10, 1.5f, c);
  canvas.drawWideLine(x - 12, y, x + 12, y, 1.5f, c);
  canvas.drawWideLine(x - 9, y + 6, x + 10, y + 18, 1.0f, c);
  canvas.drawWideLine(x + 9, y + 6, x - 10, y + 18, 1.0f, c);
}

static void iconBattery(int x, int y, float soc, uint16_t c) {
  canvas.fillSmoothRoundRect(x - 13, y - 19, 27, 40, 4, c);
  canvas.fillRect(x - 10, y - 16, 21, 34, C_TILE);
  canvas.fillRect(x - 5, y - 24, 11, 5, c);
  if (!isnan(soc)) {
    int h = (int)lroundf(30 * constrain(soc, 0.0f, 100.0f) / 100.0f);
    if (h > 0) canvas.fillRect(x - 7, y + 15 - h, 15, h, c);
  }
}

static void iconInverter(int x, int y, uint16_t c) {
  canvas.drawRoundRect(x - 24, y - 22, 49, 45, 6, c);
  canvas.drawRoundRect(x - 23, y - 21, 47, 43, 5, c);
  canvas.drawWideLine(x - 23, y - 4, x + 23, y - 4, 1.0f, c);
  // oben: Gleichstrom (zwei Linien), unten: Sinus
  canvas.drawWideLine(x - 10, y - 15, x + 10, y - 15, 1.0f, c);
  for (int i = -10; i <= 10; i += 5) canvas.drawPixel(x + i, y - 10, c);
  float px = x - 14, py = y + 9;
  for (int i = 1; i <= 28; i++) {
    float nx = x - 14 + i, ny = y + 9 - 6 * sinf(i / 28.0f * 2 * PI);
    canvas.drawWideLine(px, py, nx, ny, 1.0f, c);
    px = nx; py = ny;
  }
}

// Segmentring: 20 Kacheln, die ersten "frac" kraeftig, der Rest blass
static void segRing(int cx, int cy, float frac, uint16_t col) {
  const int n = 20;
  uint16_t pale = mix565(C_BG, col, 0.28f);
  int full = isnan(frac) ? 0 : (int)lroundf(constrain(frac, 0.0f, 1.0f) * n);
  for (int i = 0; i < n; i++) {
    float a0 = fmodf(270.0f + i * 18.0f + 2.0f, 360.0f);
    canvas.fillArc(cx, cy, R_IN + 2, R_OUT, a0, a0 + 14.0f, i < full ? col : pale);
  }
  canvas.fillSmoothCircle(cx, cy, R_IN - 6, C_TILE);
}

// ---------------------------------------------------------------
// Startseite: Energiefluss
// ---------------------------------------------------------------
struct FlowLine {
  float x0, y0, x1, y1;   // Knoten-Ende -> Mitte-Ende
  uint16_t col;
  bool active;
  bool toCenter;          // Punkte laufen zur Mitte
  float speed;            // Durchlaeufe pro Sekunde
  float phase;
};
static FlowLine lines[4];

static Rect lineBox(const FlowLine& l) {
  int x0 = (int)floorf(fminf(l.x0, l.x1)) - 8, y0 = (int)floorf(fminf(l.y0, l.y1)) - 8;
  int x1 = (int)ceilf(fmaxf(l.x0, l.x1)) + 8, y1 = (int)ceilf(fmaxf(l.y0, l.y1)) + 8;
  return { x0, y0, x1 - x0, y1 - y0 };
}

static void setupLine(int i, float watt, bool toCenter, uint16_t col, float scaleW) {
  FlowLine& l = lines[i];
  float dx = CX - NODE_X[i], dy = CY - NODE_Y[i];
  float len = sqrtf(dx * dx + dy * dy);
  float ux = dx / len, uy = dy / len;
  float s0 = R_OUT + 6, s1 = len - R_CENTER - 6;
  l.x0 = NODE_X[i] + ux * s0;
  l.y0 = NODE_Y[i] + uy * s0;
  l.x1 = NODE_X[i] + ux * s1;
  l.y1 = NODE_Y[i] + uy * s1;
  bool act = !isnan(watt) && fabsf(watt) >= FLOW_MIN_W;
  l.col = col;
  l.toCenter = toCenter;
  // mehr Leistung = schnellere Punkte
  float rel = isnan(watt) ? 0 : constrain(fabsf(watt) / scaleW, 0.0f, 1.0f);
  l.speed = 0.35f + 0.9f * rel;
  if (act != l.active) l.phase = 0;
  l.active = act;
  canvas.drawWideLine(l.x0, l.y0, l.x1, l.y1, 1.5f, act ? mix565(C_BG, col, 0.45f) : C_LINE);
}

// Laufende Punkte: klein und dicht, damit die Bewegung ruhig wirkt
static const int DOTS = 5;
static void drawDotsOn(const FlowLine& l) {
  for (int k = 0; k < DOTS; k++) {
    float t = fmodf((float)k / DOTS + l.phase, 1.0f);
    if (!l.toCenter) t = 1.0f - t;
    float x = l.x0 + (l.x1 - l.x0) * t, y = l.y0 + (l.y1 - l.y0) * t;
    canvas.fillSmoothCircle((int)lroundf(x), (int)lroundf(y), 3, l.col);
  }
}

// Ruhige Darstellung: zwei feste Pfeile (Winkel) in Flussrichtung
static void drawArrowsOn(const FlowLine& l) {
  float dx = l.x1 - l.x0, dy = l.y1 - l.y0;
  float len = sqrtf(dx * dx + dy * dy);
  float ux = dx / len, uy = dy / len;
  if (!l.toCenter) { ux = -ux; uy = -uy; }
  for (float t : { 0.33f, 0.67f }) {
    float cx = l.x0 + dx * t, cy = l.y0 + dy * t;
    float tipX = cx + ux * 6, tipY = cy + uy * 6;
    // zwei Schenkel, je 35° zur Gegenrichtung
    for (int sgn : { -1, 1 }) {
      float a = 0.61f * sgn;
      float bx = -(ux * cosf(a) - uy * sinf(a)), by = -(ux * sinf(a) + uy * cosf(a));
      canvas.drawWideLine(tipX, tipY, tipX + bx * 11, tipY + by * 11, 1.6f, l.col);
    }
  }
}

// Werte aktuell? Nach 3 fehlgeschlagenen Abrufen grau, Punkte stehen
static bool online() { return flow.valid && failCount < 2; }

// Stoerung fuer das grosse Fehlerbild der Startseite.
// Nur wenn WLAN und Wechselrichter ueberhaupt eingerichtet sind.
enum NetErr { NE_NONE = 0, NE_WIFI, NE_INV };
static uint32_t wifiLostSince = 0;   // 0 = verbunden

static NetErr netError() {
  if (wifiSsid.length() == 0 || froniusHost.length() == 0) return NE_NONE;
  if (WiFi.status() != WL_CONNECTED) {
    if (wifiLostSince == 0) wifiLostSince = millis() ? millis() : 1;
    if (millis() - wifiLostSince >= WIFI_GRACE_MS) return NE_WIFI;
    return NE_NONE;
  }
  wifiLostSince = 0;
  if (failCount >= 2 || (!flow.valid && failCount >= 1)) return NE_INV;
  return NE_NONE;
}

// Dicker Strich mit dunklem Rand, damit er sich vom Symbol abhebt
static void strike(int cx, int cy, int half) {
  canvas.drawWideLine(cx - half, cy - half, cx + half, cy + half, 13, C_BG);
  canvas.drawWideLine(cx - half, cy - half, cx + half, cy + half, 7, C_ACC_RED);
}

static void bigWifiSymbol(int cx, int cy) {
  int by = cy + 55;
  for (int i = 0; i < 3; i++) {
    int r1 = 52 + i * 38;
    canvas.fillArc(cx, by, r1 - 20, r1, 225, 315, C_ACC_ORG);
  }
  canvas.fillSmoothCircle(cx, by - 4, 14, C_ACC_ORG);
  strike(cx, cy - 10, 95);
}

// Das Wechselrichter-Symbol aus der Mitte des Energieflusses, gross
static void bigInverterSymbol(int cx, int cy) {
  const float k = 2.6f;
  int w = (int)(49 * k), h = (int)(45 * k);
  int x = cx - w / 2, y = cy - h / 2;
  uint16_t c = C_ACC_ORG;
  canvas.fillSmoothRoundRect(x, y, w, h, 16, c);
  canvas.fillSmoothRoundRect(x + 8, y + 8, w - 16, h - 16, 10, C_BG);
  int dy = cy - (int)(4 * k);
  canvas.drawWideLine(x + 8, dy, x + w - 8, dy, 3.0f, c);
  // oben: Gleichstrom (Linie und Punkte), unten: Sinus
  canvas.drawWideLine(cx - 10 * k, cy - 15 * k, cx + 10 * k, cy - 15 * k, 3.0f, c);
  for (int i = -10; i <= 10; i += 5) canvas.fillSmoothCircle(cx + (int)(i * k), cy - (int)(10 * k), 3, c);
  float px = cx - 14 * k, py = cy + 9 * k;
  for (int i = 1; i <= 28; i++) {
    float nx = cx - 14 * k + i * k, ny = cy + 9 * k - 6 * k * sinf(i / 28.0f * 2 * PI);
    canvas.drawWideLine(px, py, nx, ny, 3.0f, c);
    px = nx; py = ny;
  }
  strike(cx, cy, 100);
}

// Fehlerbild statt Energiefluss und Tageswerten – keine veralteten Werte wie aktuelle
static void drawErrorPanel(NetErr e) {
  canvas.fillRect(0, HEAD, 800, 480 - HEAD, C_BG);
  int cy = HEAD + 150;
  if (e == NE_WIFI) bigWifiSymbol(400, cy);
  else bigInverterSymbol(400, cy);
  String t1 = e == NE_WIFI ? String("Kein WLAN") : String("Wechselrichter nicht erreichbar");
  String t2 = e == NE_WIFI ? "Suche Netz \"" + wifiSsid + "\" ..."
                           : "Keine Antwort von " + froniusHost + " – frage weiter nach ...";
  fitFont(t1, 760, &fB, &fT);
  text(t1, 400, HEAD + 290, C_TEXT, MC_DATUM);
  fitFont(t2, 760, &fT, &fS);
  text(t2, 400, HEAD + 335, C_DIM, MC_DATUM);
  useFont(fS);
  if (flow.valid && lastOkTime.length())
    text("Letzte Werte von " + lastOkTime + " – werden ausgeblendet, bis wieder Daten kommen",
         400, HEAD + 372, C_DIM, MC_DATUM);
  text("Einstellungen: Zahnrad antippen", 400, 480 - 22, C_DIM, MC_DATUM);
}

static void nodeLabel(int i, float watt, const String& sub, uint16_t subCol) {
  String n, u;
  powerParts(watt, n, u);
  numUnit(n, u, NODE_X[i], NODE_Y[i] + 34, 0, fT, fXS, online() ? C_TEXT : C_DIM);
  if (sub.length()) {
    useFont(fXS);
    text(sub, NODE_X[i], NODE_Y[i] + R_OUT + 14, subCol, MC_DATUM);
  }
}

static uint16_t gridColor() {
  return (!isnan(flow.pGrid) && flow.pGrid >= FLOW_MIN_W) ? C_ACC_ORG : C_TEXT;
}

static void drawFlow() {
  float pv = pvTotalW(), load = loadW();
  float scalePv = pvMaxW ? (float)pvMaxW : (float)PV_MAX_DEFAULT_W;
  float scaleNet = fmaxf(scalePv, 10000.0f);
  uint16_t gcol = gridColor();

  // Leitungen (unter den Ringen); ohne aktuelle Daten kein Fluss
  bool on = online();
  setupLine(N_PV, on ? pv : NAN, true, C_SUN, scalePv);
  setupLine(N_LOAD, on ? load : NAN, false, C_ACC_BLUE, scaleNet);
  setupLine(N_GRID, on ? flow.pGrid : NAN, !isnan(flow.pGrid) && flow.pGrid > 0, gcol, scaleNet);
  setupLine(N_BATT, (on && flow.hasBatt) ? flow.pAkku : NAN, !isnan(flow.pAkku) && flow.pAkku > 0, C_ACC_GRN,
            fmaxf(battCapWh() > 0 ? battCapWh() / 2.0f : 5000.0f, 3000.0f));

  // Mitte: Wechselrichter
  canvas.drawCircle(CX, CY, R_CENTER, C_DIM);
  canvas.drawCircle(CX, CY, R_CENTER - 1, C_DIM);
  iconInverter(CX, CY, C_TEXT);

  // Ringe
  segRing(NODE_X[N_PV], NODE_Y[N_PV], pv / scalePv, C_SUN);
  segRing(NODE_X[N_LOAD], NODE_Y[N_LOAD], load / scaleNet, C_ACC_BLUE);
  segRing(NODE_X[N_GRID], NODE_Y[N_GRID], isnan(flow.pGrid) ? NAN : fabsf(flow.pGrid) / scaleNet, gcol);
  segRing(NODE_X[N_BATT], NODE_Y[N_BATT], flow.hasBatt ? flow.soc / 100.0f : NAN,
          flow.hasBatt ? C_ACC_GRN : C_OFF);

  iconSun(NODE_X[N_PV], NODE_Y[N_PV] - 10, C_SUN);
  iconHouse(NODE_X[N_LOAD], NODE_Y[N_LOAD] - 8, C_ACC_BLUE);
  iconPylon(NODE_X[N_GRID], NODE_Y[N_GRID] - 10, gcol);
  iconBattery(NODE_X[N_BATT], NODE_Y[N_BATT] - 10, flow.soc, flow.hasBatt ? C_ACC_GRN : C_OFF);

  // Werte und Beschriftungen
  nodeLabel(N_PV, pv, "Erzeugung", C_SUN);
  nodeLabel(N_LOAD, load, "Verbrauch", C_ACC_BLUE);
  String gsub = "Netz";
  if (!isnan(flow.pGrid) && fabsf(flow.pGrid) >= FLOW_MIN_W) gsub = flow.pGrid > 0 ? "Bezug" : "Einspeisung";
  nodeLabel(N_GRID, flow.pGrid, gsub, gcol);

  int bx = NODE_X[N_BATT], by = NODE_Y[N_BATT];
  if (flow.hasBatt) {
    numUnit(isnan(flow.soc) ? String("--") : String((int)lroundf(flow.soc)), "%", bx, by + 34, 0, fT, fXS,
            online() ? C_TEXT : C_DIM);
    String bsub = "Batterie";
    if (!isnan(flow.pAkku) && fabsf(flow.pAkku) >= FLOW_MIN_W)
      bsub = (flow.pAkku < 0 ? "lädt " : "entlädt ") + powerText(flow.pAkku);
    useFont(fXS);
    text(bsub, bx, by + R_OUT + 14, C_ACC_GRN, MC_DATUM);
  } else {
    useFont(fXS);
    text("keine Batterie", bx, by + R_OUT + 14, C_DIM, MC_DATUM);
  }
}

// Startseite mit grossen Zahlen: nur Erzeugung, Verbrauch, Netz und Ladestand
static void drawBigTile(int i, const String& name, uint16_t col, const String& num, const String& unit,
                        const String& state = "") {
  Rect r = bigTile(i);
  useFont(fB);
  text(name, r.x + 76, r.y + 38, col, ML_DATUM);
  if (state.length()) {
    useFont(fT);
    text(state, r.x + r.w - 18, r.y + 38, C_TEXT, MR_DATUM);
  }
  numUnit(num, unit, r.x + r.w / 2, r.y + 148, 0, fXL, fM, online() ? C_TEXT : C_DIM);
}

static void drawBigFlow() {
  for (FlowLine& l : lines) l.active = false;   // hier gibt es keine Leitungen
  for (int i = 0; i < 4; i++) {
    Rect r = bigTile(i);
    canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 14, C_TILE);
  }
  uint16_t gcol = gridColor(), bcol = flow.hasBatt ? C_ACC_GRN : C_DIM;
  Rect p = bigTile(N_PV), h = bigTile(N_LOAD), g = bigTile(N_GRID), b = bigTile(N_BATT);
  iconSun(p.x + 40, p.y + 38, C_SUN);
  iconHouse(h.x + 40, h.y + 38, C_ACC_BLUE);
  iconPylon(g.x + 40, g.y + 38, gcol);
  iconBattery(b.x + 40, b.y + 38, flow.soc, bcol);

  String n, u;
  powerParts(pvTotalW(), n, u);
  drawBigTile(N_PV, "Erzeugung", C_SUN, n, u);
  powerParts(loadW(), n, u);
  drawBigTile(N_LOAD, "Verbrauch", C_ACC_BLUE, n, u);
  String gsub = "Netz";
  if (!isnan(flow.pGrid) && fabsf(flow.pGrid) >= FLOW_MIN_W) gsub = flow.pGrid > 0 ? "Netzbezug" : "Einspeisung";
  powerParts(flow.pGrid, n, u);
  drawBigTile(N_GRID, gsub, gcol, n, u);
  if (flow.hasBatt) {
    String st;
    if (!isnan(flow.pAkku) && fabsf(flow.pAkku) >= FLOW_MIN_W) st = flow.pAkku < 0 ? "lädt" : "entlädt";
    drawBigTile(N_BATT, "Batterie", bcol, isnan(flow.soc) ? String("--") : String((int)lroundf(flow.soc)), "%", st);
    // nutzbare Energie oberhalb von Reserve bzw. Entladegrenze (wie auf der Batterie-Seite)
    float drin = battCapWh() > 0 ? battAvailWh(flow.soc) : NAN;
    if (!isnan(drin)) {
      energyParts(drin, n, u);
      String s = (battLimitSoc() > 0 ? "entnehmbar " : "im Speicher ") + n + " " + u;
      fitFont(s, b.w - 24, &fT, &fS);
      text(s, b.x + b.w / 2, b.y + 178, online() ? C_ACC_GRN : C_DIM, MC_DATUM);
    }
  } else {
    drawBigTile(N_BATT, "keine Batterie", bcol, "--", "");
  }
}

// Ersatzstrom: Ampel fuer die Last je Phase (gruen bis 80 %, orange bis 100 %, darueber rot)
static uint16_t phaseColor(float w) {
  if (isnan(w)) return C_TEXT;
  float f = fabsf(w) / (float)bkpLimW;
  return f >= 1.0f ? C_ACC_RED : (f >= 0.8f ? C_ACC_ORG : C_ACC_GRN);
}
static bool phasesKnown() { return !isnan(battInfo.phP[0]) && !isnan(battInfo.phP[1]) && !isnan(battInfo.phP[2]); }

// Im Ersatzstrom ersetzt dieser Kasten "Heute": Last je Phase am Wechselrichter und
// wie lange die Batterie bei der jetzigen Last noch reicht.
static void drawBackupPanel() {
  const Rect& r = R_TODAY;
  canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 14, mix565(C_TILE, C_ACC_RED, 0.18f));
  useFont(fT);
  text("Ersatzstrom", r.x + 16, r.y + 24, C_ACC_RED, ML_DATUM);
  useFont(fXS);
  text("Netz getrennt", r.x + r.w - 16, r.y + 26, C_DIM, MR_DATUM);
  useFont(fS);
  text("Last je Phase", r.x + 16, r.y + 64, C_DIM, ML_DATUM);
  int y = r.y + 104;
  if (phasesKnown()) {
    for (int i = 0; i < 3; i++) {
      float w = fabsf(battInfo.phP[i]);
      uint16_t col = phaseColor(w);
      useFont(fS);
      text("L" + String(i + 1), r.x + 16, y, C_TEXT, ML_DATUM);
      String n, u;
      powerParts(w, n, u);
      numUnit(n, u, r.x + r.w - 16, y + 9, 1, fT, fXS, col);
      int bw = r.w - 32, bx = r.x + 16, by = y + 20;
      float f = fminf(w / (float)bkpLimW, 1.0f);
      canvas.fillSmoothRoundRect(bx, by, bw, 10, 5, mix565(C_TILE, col, 0.25f));
      if (f > 0.02f) canvas.fillSmoothRoundRect(bx, by, (int)(bw * f) < 10 ? 10 : (int)(bw * f), 10, 5, col);
      y += 58;
    }
    useFont(fXS);
    text("Grenze je Phase: " + fmt(bkpLimW / 1000.0f, 1) + " kW", r.x + 16, y - 6, C_DIM, ML_DATUM);
  } else {
    useFont(fS);
    text("keine Werte je Phase", r.x + 16, y, C_DIM, ML_DATUM);
    y += 52;
    String n, u;
    powerParts(loadW(), n, u);
    text("Verbrauch", r.x + 16, y, C_DIM, ML_DATUM);
    numUnit(n, u, r.x + r.w - 16, y + 9, 1, fT, fXS, C_TEXT);
    y += 110;
  }
  y += 34;
  useFont(fS);
  text("Batterie", r.x + 16, y, C_DIM, ML_DATUM);
  bool warnSoc = bkpWarn > 0 && !isnan(flow.soc) && flow.soc <= bkpWarn;
  numUnit(isnan(flow.soc) ? String("--") : fmt(flow.soc, 0), "%", r.x + r.w - 16, y + 9, 1, fT, fXS,
          warnSoc ? C_ACC_ORG : C_ACC_GRN);
  if (warnSoc) {
    useFont(fXS);
    text("Warnlimit " + String(bkpWarn) + " %", r.x + 16, y + 22, C_ACC_ORG, ML_DATUM);
  }
  y += 44;
  String d;
  if (battCapWh() > 0 && !isnan(flow.pAkku) && flow.pAkku >= 100) d = dauerText(battAvailWh(flow.soc) / flow.pAkku);
  useFont(fS);
  text("Reicht noch ca.", r.x + 16, y, C_DIM, ML_DATUM);
  useFont(fT);
  text(d.length() ? d : String("--"), r.x + r.w - 16, y, C_TEXT, MR_DATUM);
}

static void drawTodayPanel() {
  const Rect& r = R_TODAY;
  if (flow.valid && flow.backup) { drawBackupPanel(); return; }
  canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 14, C_TILE);
  useFont(fT);
  text("Heute", r.x + 16, r.y + 24, C_SUN, ML_DATUM);
  if (today.valid && dayS.startMin > 0) {
    char buf[16];
    snprintf(buf, sizeof(buf), "seit %02u:%02u", dayS.startMin / 60, dayS.startMin % 60);
    useFont(fXS);
    text(buf, r.x + r.w - 16, r.y + 26, C_DIM, MR_DATUM);
  }
  if (!today.valid) {
    useFont(fS);
    text(WiFi.status() == WL_CONNECTED ? "warte auf Uhrzeit ..." : "kein WLAN", r.x + 16, r.y + 80, C_DIM,
         ML_DATUM);
    return;
  }
  struct Row { const char* name; float wh; uint16_t col; };
  Row rows[5] = {
    { "PV-Ertrag", today.pv, C_SUN },
    { "Verbrauch", today.load, C_ACC_BLUE },
    { "Netzbezug", today.imp, C_ACC_ORG },
    { "Einspeisung", today.exp, C_TEXT },
    { "Batterie geladen", flow.hasBatt ? today.battIn : NAN, C_ACC_GRN },
  };
  int y = r.y + 70;
  for (const Row& row : rows) {
    canvas.fillSmoothRoundRect(r.x + 16, y - 10, 6, 20, 2, row.col);
    useFont(fS);
    text(row.name, r.x + 32, y, C_DIM, ML_DATUM);
    String n, u;
    energyParts(row.wh, n, u);
    numUnit(n, u, r.x + r.w - 16, y + 9, 1, fT, fXS, C_TEXT);
    y += 44;
  }
  y += 8;
  struct Bar { const char* name; float pct; uint16_t col; };
  Bar bars[2] = { { "Autarkie (Tag)", today.autarkie, C_ACC_GRN }, { "Eigenverbr. (Tag)", today.eigen, C_SUN } };
  for (const Bar& b : bars) {
    useFont(fS);
    text(b.name, r.x + 16, y, C_DIM, ML_DATUM);
    numUnit(isnan(b.pct) ? String("--") : String((int)lroundf(b.pct)), "%", r.x + r.w - 16, y + 9, 1, fT, fXS,
            C_TEXT);
    int bw = r.w - 32, bx = r.x + 16, by = y + 20;
    canvas.fillSmoothRoundRect(bx, by, bw, 10, 5, mix565(C_TILE, b.col, 0.25f));
    if (!isnan(b.pct) && b.pct > 0)
      canvas.fillSmoothRoundRect(bx, by, (int)(bw * b.pct / 100.0f) < 10 ? 10 : (int)(bw * b.pct / 100.0f), 10, 5,
                                 b.col);
    y += 58;
  }
}

static void drawFlowHeader() {
  canvas.fillRect(0, 0, 800, HEAD, C_BG);
  useFont(fT);
  text("Fronius", M + 6, HEAD / 2, C_SUN, ML_DATUM);
  drawGear(R_GEAR.x + R_GEAR.w / 2, HEAD / 2, C_DIM, C_BG);
  if (sdOk) drawHistIcon(R_HIST.x + R_HIST.w / 2, HEAD / 2, C_DIM);
  drawEyeIcon(R_EYE.x + R_EYE.w / 2, HEAD / 2, bigView ? C_SUN : C_DIM);

  drawWifi(WIFI_X, HEAD / 2 + 12, wifiBars());
  drawInfoIcon(INFO_X, HEAD / 2, C_DIM, C_BG);
  int xr = INFO_X - 25;
  String uz = uhrzeit();
  useFont(fT);
  if (millis() < toastUntil) {
    fitFont(toastText, xr - (R_EYE.x + R_EYE.w) - 8, &fT, &fS, &fXS);
    text(toastText, xr, HEAD / 2, toastColor, MR_DATUM);
  } else if (WiFi.status() != WL_CONNECTED) {
    text("WLAN getrennt", xr, HEAD / 2, C_ACC_ORG, MR_DATUM);
  } else if (!online()) {
    fitFont("Wechselrichter nicht erreichbar", xr - (R_EYE.x + R_EYE.w) - 8, &fT, &fS);
    text("Wechselrichter nicht erreichbar", xr, HEAD / 2, C_ACC_ORG, MR_DATUM);
  } else {
    text(uz, xr, HEAD / 2, C_DIM, MR_DATUM);
    if (flow.valid && flow.backup) {
      int w = canvas.textWidth(uz);
      text("ERSATZSTROM", xr - w - 20, HEAD / 2, C_ACC_RED, MR_DATUM);
    } else if (dupWarn) {
      int w = canvas.textWidth(uz);
      useFont(fS);
      text("Erzeuger doppelt erfasst?", xr - w - 20, HEAD / 2, C_ACC_ORG, MR_DATUM);
    } else if (updateVersion.length()) {
      int w = canvas.textWidth(uz);
      useFont(fS);
      text("Update " + updateVersion + " verfügbar", xr - w - 20, HEAD / 2, C_ACC_ORG, MR_DATUM);
    }
  }
}

// ---------------------------------------------------------------
// Detailseiten (Tipp auf einen Kreis)
// ---------------------------------------------------------------
static const char* const DETAIL_TITLE[4] = { "Photovoltaik", "Verbraucher", "Netz", "Batterie" };
static const uint16_t DETAIL_COL[4] = { C_SUN, C_ACC_BLUE, C_TEXT, C_ACC_GRN };

static void pageHeader(const char* title, uint16_t col) {
  useFont(fT);
  text(title, M + 6, HEAD / 2, col, ML_DATUM);
  if (millis() < toastUntil) {
    fitFont(toastText, R_BACK.x - 240, &fT, &fS);
    text(toastText, R_BACK.x - 16, HEAD / 2, toastColor, MR_DATUM);
  }
  button(R_BACK, "< Zurück", false, C_BTN, C_TEXT, true);
}

// Zeile: Name links, Wert rechts (Zahl gross, Einheit klein).
// Viele Zeilen (mehrere Wechselrichter): engerer Abstand und kleinere Zahlen (detailCompact)
static int detailStep = 52;
static void detailCompact(int rows, int yFirst, int yLast) {
  detailStep = 52;
  if (rows > 1 && (yLast - yFirst) / (rows - 1) < 52) detailStep = max(34, (yLast - yFirst) / (rows - 1));
}
static int detailRow(const Rect& box, int y, const String& name, const String& num, const String& unit,
                     uint16_t nameCol = C_DIM, uint16_t valCol = C_TEXT) {
  // Platz fuer den Namen = Kastenbreite minus Wert; zu lange Namen (z. B.
  // "Autarkie ohne Netzladung" neben "100 %") eine Stufe kleiner schreiben
  bool big = detailStep >= 48;
  useFont(big ? fB : fT);
  int wv = canvas.textWidth(num);
  if (unit.length()) { useFont(fS); wv += canvas.textWidth(unit) + 4; }
  useFont(fS);
  if (canvas.textWidth(name) > box.w - 36 - wv - 12) useFont(fXS);
  text(name, box.x + 18, y, nameCol, ML_DATUM);
  if (big) numUnit(num, unit, box.x + box.w - 18, y + 10, 1, fB, fS, valCol);
  else numUnit(num, unit, box.x + box.w - 18, y + 6, 1, fT, fS, valCol);
  return y + detailStep;
}
static int detailPower(const Rect& b, int y, const String& name, float w, uint16_t nameCol = C_DIM) {
  String n, u;
  powerParts(w, n, u);
  return detailRow(b, y, name, n, u, nameCol);
}
static int detailEnergy(const Rect& b, int y, const String& name, float wh) {
  String n, u;
  energyParts(wh, n, u);
  return detailRow(b, y, name, n, u);
}

// Kleiner Hinweis am unteren Rand eines Kastens; bricht bei Bedarf in zwei Zeilen um.
// yBottom = Mitte der untersten Zeile
static void boxNote(const Rect& b, int yBottom, const String& s) {
  useFont(fXS);
  int maxW = b.w - 36;
  String l1 = s, l2;
  if (canvas.textWidth(s) > maxW) {
    // letzte Leerstelle, bis zu der die erste Zeile passt
    int cut = -1;
    for (int i = 0; i < (int)s.length(); i++)
      if (s[i] == ' ' && canvas.textWidth(s.substring(0, i)) <= maxW) cut = i;
    if (cut > 0) { l1 = s.substring(0, cut); l2 = s.substring(cut + 1); }
  }
  if (l2.length()) {
    text(l1, b.x + 18, yBottom - 22, C_DIM, ML_DATUM);
    text(l2, b.x + 18, yBottom, C_DIM, ML_DATUM);
  } else {
    text(l1, b.x + 18, yBottom, C_DIM, ML_DATUM);
  }
}

static void boxTitle(const Rect& b, const char* t, uint16_t col) {
  canvas.fillSmoothRoundRect(b.x, b.y, b.w, b.h, 14, C_TILE);
  useFont(fT);
  text(t, b.x + 18, b.y + 26, col, ML_DATUM);
}

static const Rect R_DL = { M, HEAD + 10, 385, 480 - HEAD - 20 };
static const Rect R_DR = { M + 395, HEAD + 10, 385, 480 - HEAD - 20 };

// Name eines weiteren Fronius auf der PV-Seite: eigener Name, sonst Wechselrichter 2 ... 5
static String xInvName(int i) {
  const String& n = invName[i + 1];
  if (xinv[i].nInv > 1) return (n.length() ? n : "WR " + String(i + 2)) + " (" + String(xinv[i].nInv) + " Stück)";
  return n.length() ? n : "Wechselrichter " + String(i + 2);
}
// Name des ersten Wechselrichters; ohne eigenen Namen je nach Platz kurz oder lang
static String inv1Name(const char* single) {
  if (invName[0].length()) return invName[0];
  return xActiveCount() ? String("Wechselrichter 1") : String(single);
}

// Warum die Zaehler des Wechselrichters fehlen (kurz, fuer die Hinweiszeile)
static String readableWhy() {
  if (rdDiag.code == 0) return "Zähler noch nicht gelesen";
  if (rdDiag.code == 404) return "Zähler: Seite fehlt (kein GEN24?)";
  if (rdDiag.code < 0) return "Zähler: keine Antwort (" + fmt(rdDiag.ms / 1000.0f, 1) + " s)";
  if (rdDiag.code != 200) return "Zähler: HTTP " + String(rdDiag.code);
  if (rdDiag.cut) return "Zähler: abgebrochen (" + String(rdDiag.bytes / 1000) + " kB, " + fmt(rdDiag.ms / 1000.0f, 1) + " s)";
  if (!rdDiag.cnt) return "Zähler nicht gefunden (" + String(rdDiag.bytes / 1000) + " kB)";
  return "Zähler ab nächster Abfrage";
}

static void drawDetailPv() {
  int nX = xActiveCount();
  int nGen = 0;
  for (int i = 0; i < flow.nSec; i++) if (flow.sec[i].gen) nGen++;
  boxTitle(R_DL, "Jetzt", C_SUN);
  int y = R_DL.y + 76;
  bool showKwp = pvMaxW && 1 + nGen + nX + 1 + 2 <= 9;    // sehr viele Quellen: Anlage/Auslastung weglassen
  detailCompact(1 + nGen + nX + 1 + (showKwp ? 2 : 0), y, R_DL.y + R_DL.h - 26);
  y = detailPower(R_DL, y, inv1Name("Fronius Wechselrichter"), flow.pPv);
  for (int i = 0; i < flow.nSec; i++)
    if (flow.sec[i].gen) y = detailPower(R_DL, y, flow.sec[i].label, fabsf(flow.sec[i].p));
  for (int i = 0; i < MAX_XINV; i++)
    if (xActive(i)) y = detailPower(R_DL, y, xInvName(i), xinv[i].valid && !isnan(xinv[i].p) ? fmaxf(xinv[i].p, 0.0f) : NAN);
  float pv = pvTotalW();
  canvas.drawFastHLine(R_DL.x + 18, y - detailStep / 2, R_DL.w - 36, C_BTN);
  y = detailPower(R_DL, y, "Gesamt", pv, C_TEXT);
  if (showKwp) {
    y = detailRow(R_DL, y, "Anlage", fmt(pvMaxW / 1000.0f, 1), "kWp");
    y = detailRow(R_DL, y, "Auslastung", isnan(pv) ? String("--") : String((int)lroundf(pv * 100.0f / pvMaxW)), "%");
  }

  boxTitle(R_DR, "Heute", C_SUN);
  y = R_DR.y + 76;
  detailCompact(1 + nX + (meter.genValid ? 1 : 0) + 1, y, R_DR.y + R_DR.h - 80);
  y = detailEnergy(R_DR, y, inv1Name("Fronius"), today.pvFr);
  for (int i = 0; i < MAX_XINV; i++)
    if (xActive(i)) y = detailEnergy(R_DR, y, xInvName(i), today.pvX[i]);
  if (meter.genValid)
    y = detailEnergy(R_DR, y, nX ? "Weitere (Smart Meter)" : "Weitere Wechselrichter", today.pvGen - today.pvXSum);
  y = detailEnergy(R_DR, y, "Gesamt", today.pv);
  detailStep = 52;
  boxNote(R_DR, R_DR.y + R_DR.h - 28,
          today.pvSrc == 2 ? String("Fronius: Zähler des Wechselrichters (PV, alle Strings).")
          : today.pvSrc == 1 ? String("Fronius: Tageswert des Wechselrichters.")
                             : String("Fronius: Leistung × Zeit – " + readableWhy()));
}

static void drawDetailLoad() {
  boxTitle(R_DL, "Jetzt", C_ACC_BLUE);
  int y = R_DL.y + 76;
  y = detailPower(R_DL, y, "Hausverbrauch", loadW(), C_TEXT);
  for (int i = 0; i < flow.nOhm; i++) {
    y = detailPower(R_DL, y, "Heizstab (Ohmpilot)", flow.ohmP[i]);
    if (!isnan(flow.ohmTemp[i])) y = detailRow(R_DL, y, "Wassertemperatur", fmt(flow.ohmTemp[i], 1), "°C");
  }
  for (int i = 0; i < flow.nSec; i++)
    if (!flow.sec[i].gen) y = detailPower(R_DL, y, flow.sec[i].label, fabsf(flow.sec[i].p));
  if (dupWarn) {
    useFont(fXS);
    text("Verbrauch rechnerisch negativ: Erzeuger doppelt", R_DL.x + 18, R_DL.y + R_DL.h - 50, C_ACC_ORG, ML_DATUM);
    text("erfasst (Smart Meter UND IP)? Einstellungen prüfen", R_DL.x + 18, R_DL.y + R_DL.h - 28, C_ACC_ORG, ML_DATUM);
  } else if (flow.nOhm == 0) {
    boxNote(R_DL, R_DL.y + R_DL.h - 28, "Heizstab erscheint hier, sobald vorhanden. Wallbox: noch im Hausverbrauch enthalten.");
  }

  boxTitle(R_DR, "Heute", C_ACC_BLUE);
  y = R_DR.y + 76;
  y = detailEnergy(R_DR, y, "Verbrauch", today.load);
  y = detailEnergy(R_DR, y, gridChg ? "Netzbezug Haus" : "Netzbezug",
                   gridChg ? today.impHouse : today.imp);
  y = detailRow(R_DR, y, gridChg ? "Autarkie ohne Netzladung" : "Autarkie", isnan(today.autarkie) ? String("--") : String((int)lroundf(today.autarkie)), "%");
  y = detailRow(R_DR, y, "Eigenverbrauch", isnan(today.eigen) ? String("--") : String((int)lroundf(today.eigen)), "%");
}

static void drawDetailGrid() {
  // links: Phasen als Tabelle – im Ersatzstrom die Werte des Wechselrichters (Last je Phase)
  bool bkp = flow.valid && flow.backup;
  bool ok = bkp ? phasesKnown() : meter.valid;
  boxTitle(R_DL, bkp ? "Ersatzstrom" : "Phasen", bkp ? C_ACC_RED : C_TEXT);
  const int c0 = R_DL.x + 18, cw = (R_DL.w - 36 - 70) / 3;
  useFont(fS);
  for (int i = 0; i < 3; i++) text("L" + String(i + 1), c0 + 70 + cw * i + cw - 6, R_DL.y + 70, C_DIM, MR_DATUM);
  const char* rowName[3] = { "V", "A", "W" };
  for (int r = 0; r < 3; r++) {
    int y = R_DL.y + 116 + r * 52;
    useFont(fS);
    text(rowName[r], c0, y, C_DIM, ML_DATUM);
    for (int i = 0; i < 3; i++) {
      float v = bkp ? (r == 0 ? battInfo.phV[i] : (r == 1 ? battInfo.phA[i] : battInfo.phP[i]))
                    : (r == 0 ? meter.v[i] : (r == 1 ? meter.a[i] : meter.p[i]));
      String s = !ok || isnan(v) ? String("--") : (r == 0 ? fmt(v, 0) : (r == 1 ? fmt(fabsf(v), 1) : fmt(fabsf(v), 0)));
      uint16_t col = C_TEXT;
      if (r == 2 && ok && !isnan(v)) {
        if (bkp) col = phaseColor(v);
        else col = v > 5 ? C_ACC_ORG : (v < -5 ? C_ACC_GRN : C_TEXT);
      }
      useFont(fT);
      text(s, c0 + 70 + cw * i + cw - 6, y, col, MR_DATUM);
    }
  }
  int y = R_DL.y + 116 + 3 * 52 + 6;
  useFont(fXS);
  if (bkp) {
    text("Wechselrichter, Grenze je Phase " + fmt(bkpLimW / 1000.0f, 1) + " kW", c0, y, C_DIM, ML_DATUM);
    text("grün / orange ab 80 % / rot ab 100 %", c0, y + 22, C_DIM, ML_DATUM);
  } else {
    text("Leistung: orange = Bezug, grün = Einspeisung", c0, y, C_DIM, ML_DATUM);
    y += 40;
    y = detailRow(R_DL, y, "Frequenz", meter.valid ? fmt(meter.freq, 2) : String("--"), "Hz");
  }

  boxTitle(R_DR, "Netz", C_TEXT);
  y = R_DR.y + 76;
  String gname = "Jetzt";
  if (!isnan(flow.pGrid) && fabsf(flow.pGrid) >= FLOW_MIN_W) gname = flow.pGrid > 0 ? "Bezug jetzt" : "Einspeisung jetzt";
  y = detailPower(R_DR, y, gname, flow.pGrid, gridColor());
  y = detailEnergy(R_DR, y, "Bezug heute", today.imp);
  if (gridChg) y = detailEnergy(R_DR, y, "davon in die Batterie", today.gridBatt);
  y = detailEnergy(R_DR, y, "Einspeisung heute", today.exp);
  y = detailEnergy(R_DR, y, "Bezug gesamt", meter.valid ? (float)meter.eImp : NAN);
  y = detailEnergy(R_DR, y, "Einspeisung gesamt", meter.valid ? (float)meter.eExp : NAN);
}

static void drawDetailBatt() {
  float cap = battCapWh();
  boxTitle(R_DL, "Jetzt", C_ACC_GRN);
  int y = R_DL.y + 76;
  y = detailRow(R_DL, y, "Ladestand", isnan(flow.soc) ? String("--") : fmt(flow.soc, 1), "%", C_TEXT);
  // Balken
  int bx = R_DL.x + 18, bw = R_DL.w - 36;
  canvas.fillSmoothRoundRect(bx, y - 22, bw, 14, 7, mix565(C_TILE, C_ACC_GRN, 0.25f));
  if (!isnan(flow.soc) && flow.soc > 0)
    canvas.fillSmoothRoundRect(bx, y - 22, max(14, (int)(bw * flow.soc / 100.0f)), 14, 7, C_ACC_GRN);
  y += 12;
  String pname = "Leistung";
  if (!isnan(flow.pAkku) && fabsf(flow.pAkku) >= FLOW_MIN_W) pname = flow.pAkku < 0 ? "Lädt mit" : "Entlädt mit";
  y = detailPower(R_DL, y, pname, flow.pAkku);
  y = detailRow(R_DL, y, "Betrieb", battModeText(flow.battMode), "");
  float lim = battLimitSoc();
  if (battLimitIsReserve()) y = detailRow(R_DL, y, "Reserve Ersatzstrom", fmt(lim, 0), "%");
  else if (lim > 0) y = detailRow(R_DL, y, "Entladegrenze", fmt(lim, 0), "%");
  if (cap > 0) {
    // nutzbar = Kapazitaet x Gesundheit, nur oberhalb der Grenze (Reserve bzw. Entladegrenze)
    float drin = battAvailWh(flow.soc);
    String n, u;
    energyParts(drin, n, u);
    y = detailRow(R_DL, y, lim > 0 ? "Noch entnehmbar" : "Energie im Speicher", n, u);
    // grobe Restzeit bei aktueller Leistung
    if (!isnan(flow.pAkku) && fabsf(flow.pAkku) >= 100 && !isnan(flow.soc)) {
      bool unter = flow.pAkku < 0 && lim > 0 && flow.soc < lim;      // Zwangsladung unter der Grenze
      float ziel = unter ? lim : battMaxSoc();
      float bisZiel = battUsableWh() * fmaxf(0.0f, ziel - flow.soc) / 100.0f;
      float h = flow.pAkku > 0 ? drin / flow.pAkku : bisZiel / -flow.pAkku;
      String d = dauerText(h);
      String nm = flow.pAkku > 0 ? (battLimitIsReserve() ? String("Bis Reserve in ca.") : String("Leer in ca."))
                                 : (unter ? String("Bis " + fmt(lim, 0) + " % in ca.") : String("Voll in ca."));
      if (d.length()) y = detailRow(R_DL, y, nm, d, "");
    }
  }

  if (bkpSetNoReserve())
    boxNote(R_DL, R_DL.y + R_DL.h - 28, "Notstrom eingerichtet – Reserve eintragen: Zahnrad > Anzeige > Ersatzstrom");

  boxTitle(R_DR, "Speicher", C_ACC_GRN);
  if (storage.model.length()) {
    fitFont(storage.model, R_DR.w - 150, &fXS);
    text(storage.model, R_DR.x + R_DR.w - 18, R_DR.y + 26, C_DIM, MR_DATUM);
  }
  y = R_DR.y + 76;
  if (cap > 0) {
    String n, u;
    energyParts(cap, n, u);
    y = detailRow(R_DR, y, battCapAuto() ? "Kapazität" : "Kapazität (eingestellt)", n, u);
  }
  if (battSoh() < 100) y = detailRow(R_DR, y, "Zustand (SOH)", fmt(battSoh(), 0), "%");
  if (storage.valid) {
    y = detailRow(R_DR, y, "Zelltemperatur", fmt(storage.tempC, 0), "°C");
    y = detailRow(R_DR, y, "Spannung", fmt(storage.voltDc, 0), "V");
  }
  y = detailEnergy(R_DR, y, "Heute geladen", today.battIn);
  y = detailEnergy(R_DR, y, "Heute entladen", today.battOut);
  boxNote(R_DR, R_DR.y + R_DR.h - 28, cap <= 0 ? String("Kapazität einstellen: Zahnrad > Fronius")
                   : today.battCnt ? String("Heute: Zähler des Wechselrichters.")
                                   : String("Heute: Leistung × Zeit – " + readableWhy()));
}

// ---------------------------------------------------------------
// Info-Seite (Taste i in der Kopfzeile): Version, Urheber, Lizenz, Geraet
// ---------------------------------------------------------------
static String laufzeitText() {
  uint32_t m = (uint32_t)(esp_timer_get_time() / 60000000ULL);
  uint32_t d = m / 1440, h = (m / 60) % 24, mi = m % 60;
  char buf[24];
  if (d) snprintf(buf, sizeof(buf), "%u T %u:%02u h", (unsigned)d, (unsigned)h, (unsigned)mi);
  else snprintf(buf, sizeof(buf), "%u:%02u h", (unsigned)h, (unsigned)mi);
  return String(buf);
}

// Zeile: Name links, Wert rechts – Wert so gross, wie er neben den Namen passt
static int infoRow(const Rect& b, int y, const String& name, const String& val, uint16_t valCol = C_TEXT,
                   int step = 46) {
  useFont(fS);
  int wn = canvas.textWidth(name);
  text(name, b.x + 18, y, C_DIM, ML_DATUM);
  fitFont(val, b.w - 36 - wn - 16, &fB, &fT, &fS);
  text(val, b.x + b.w - 18, y, valCol, MR_DATUM);
  return y + step;
}

static void infoLine(const Rect& b, int y, const String& s, uint16_t col) {
  fitFont(s, b.w - 30, &fS, &fXS);
  text(s, b.x + 18, y, col, ML_DATUM);
}

static void drawInfo() {
  pageHeader("Info", C_TEXT);
  boxTitle(R_DL, "Display für Fronius", C_SUN);
  int y = R_DL.y + 76;
  const int RS = 40;    // Zeilenschritt links (rechts 46) – Platz fuer die Lizenzzeile
  y = infoRow(R_DL, y, "Version", FW_VERSION, C_TEXT, RS);
  y = infoRow(R_DL, y, "Lizenz", LICENSE_TEXT, C_TEXT, RS);
  y = infoRow(R_DL, y, "CrowPanel", BOARD_NAME, C_TEXT, RS);
  if (updateVersion.length()) y = infoRow(R_DL, y, "Update verfügbar", updateVersion, C_ACC_ORG, RS);
  canvas.drawFastHLine(R_DL.x + 18, y - 22, R_DL.w - 36, C_BTN);
  y += 4;
  infoLine(R_DL, y, "© 2026 Alexander Pietz (AlPi-BRV)", C_TEXT);
  y += 36;
  infoLine(R_DL, y, "Lizenz PolyForm Noncommercial", C_TEXT);
  y += 28;
  infoLine(R_DL, y, "1.0.0 – private Nutzung frei,", C_DIM);
  y += 26;
  infoLine(R_DL, y, "kommerziell nur mit Zustimmung", C_DIM);
  y += 36;
  infoLine(R_DL, y, "github.com/AlPi-BRV/fronius-display", C_ACC_BLUE);
  if (updateVersion.length() == 0) infoLine(R_DL, y + 48, "Hier tippen: Neu in Version " NEWS_VERSION, C_SUN);

  boxTitle(R_DR, "Gerät", C_ACC_BLUE);
  y = R_DR.y + 76;
  bool wl = WiFi.status() == WL_CONNECTED;
  y = infoRow(R_DR, y, "Laufzeit", laufzeitText());
  y = infoRow(R_DR, y, "Display-IP", wl ? WiFi.localIP().toString() : String("--"));
  y = infoRow(R_DR, y, "WLAN", wl ? String(WiFi.RSSI()) + " dBm" : String("nicht verbunden"),
              wl ? C_TEXT : C_ACC_ORG);
  y = infoRow(R_DR, y, "Wechselrichter", froniusHost.length() ? froniusHost : String("--"));
  if (xActiveCount()) y = infoRow(R_DR, y, "Weitere WR", String(xActiveCount()));
  y = infoRow(R_DR, y, "Freier Speicher",
              String((unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024)) + " kB");
  y = infoRow(R_DR, y, "SD-Karte", sdInfoText(), sdOk ? C_TEXT : C_DIM);
  boxNote(R_DR, R_DR.y + R_DR.h - 28, "Tippen: zurück zum Energiefluss");
}

static void drawDetail() {
  pageHeader(DETAIL_TITLE[detailSel], DETAIL_COL[detailSel]);
  switch (detailSel) {
    case N_PV:   drawDetailPv(); break;
    case N_LOAD: drawDetailLoad(); break;
    case N_GRID: drawDetailGrid(); break;
    default:     drawDetailBatt(); break;
  }
}

// ---------------------------------------------------------------
// Einstellungen – Reiter Fronius | WLAN | IP | Anzeige | System
// ---------------------------------------------------------------
// Felder: 0 IP Wechselrichter, 1 PV-Leistung kWp, 2 Batterie kWh,
//         3 WLAN, 4 WLAN-Passwort, 5 feste IP, 6 Subnetz, 7 Gateway, 8 DNS,
//         9..12 IP weitere Wechselrichter (Seite "Weitere Wechselrichter"),
//         13..17 Namen der Wechselrichter 1..5 (Seite "Name", Tastatur)
//         18..21 Namen der Strings (Seite "Wechselrichter" > "Namen"), eigenes Speichern
static const int XF0 = 9;               // erstes Feld der weiteren WR
static const int NAMEF0 = XF0 + MAX_XINV;   // erstes Namensfeld (Wechselrichter 1)
static const int STRF0 = NAMEF0 + 1 + MAX_XINV;   // erstes Feld der String-Namen
static const int NF = STRF0 + MAX_STR;
static String   edVal[NF];
static int      edField = 0;
static int      edTab = 0;
static bool     edShowPass = false;
static bool     edIpFixed = false;
static uint32_t edPoll = 5000;
static bool     edAnim = true;
static bool     edGridChg = false;
static uint16_t edBkpLim = 2000;
static uint8_t  edBkpRes = 0;
static uint8_t  edBkpWarn = 0;
static bool     bkpPage = false;        // Seite "Ersatzstrom" (aus Reiter Anzeige)
static bool     edXOn = false;
static bool     picPage = false;
static bool     nightPage = false;
static bool     xinvPage = false;       // Seite "Weitere Wechselrichter"
static bool     sdPage = false;         // Seite "SD-Karte" (verlauf.h)
static int      namePage = -1;          // Seite "Name": 0 = Wechselrichter 1, 1..4 = weitere (-1 = zu)
static String   xTest[MAX_XINV];        // Ergebnis "Verbindung testen" je Feld (leer = noch nicht getestet)
enum KbLayer { KB_LOWER, KB_UPPER, KB_SYM };
static KbLayer  kbLayer = KB_LOWER;

static bool   wifiList = false;
static int    scanN = 0;
static String scanSsid[8];
static int    scanRssi[8];

static const char* const FIELD_LABEL[NF] = { "IP Wechselrichter", "PV-Leistung kWp", "Batterie kWh", "WLAN",
                                             "WLAN-Passwort", "IP-Adresse", "Subnetz", "Gateway", "DNS",
                                             "Wechselrichter 2", "Wechselrichter 3", "Wechselrichter 4",
                                             "Wechselrichter 5", "Name WR 1", "Name WR 2", "Name WR 3",
                                             "Name WR 4", "Name WR 5", "Name String 1",
                                             "Name String 2", "Name String 3", "Name String 4" };
// Reiter Fronius: Felder in dieser Reihenfolge (-1 = Zeile "Weitere WR" mit Haken und Knopf)
static const int FRO_FIELDS[4] = { 0, -1, 1, 2 };
static const int NTAB = 5;
static const char* const TAB_NAME[NTAB] = { "Fronius", "WLAN", "IP", "Anzeige", "System" };

static const int FY0 = HEAD + 4;
static const int FH  = 42;
static const int FG  = 6;
static const int FX  = 230;
static const int SIDE_BTN_W = 130;
static Rect tabRect(int i) { return { M + i * 98, 5, 92, HEAD - 8 }; }
static const Rect R_CANCEL = { 800 - M - 140 - 8 - 140, 5, 140, HEAD - 8 };
static const Rect R_SAVE   = { 800 - M - 140, 5, 140, HEAD - 8 };

static bool isPassField(int i) { return i == 4; }
static bool hasSideBtn(int i) { return i == 3 || i == 4; }
static bool isPadField(int i) { return i <= 2 || (i >= 5 && i < NAMEF0); }

// Reiter WLAN: Felder 3 und 4 mit Tastatur
static Rect fieldRect(int i) {
  int row = i - 3;
  int w = hasSideBtn(i) ? (800 - M - FX - SIDE_BTN_W - 10) : (800 - M - FX);
  return { FX, FY0 + row * (FH + FG), w, FH };
}
static Rect sideBtn(int i) {
  int row = i - 3;
  return { 800 - M - SIDE_BTN_W, FY0 + row * (FH + FG), SIDE_BTN_W, FH };
}

// Reiter Fronius und IP: links Felder, rechts Ziffernblock (froField: Zeile 0..3)
static Rect froField(int row) { return { M + 170, HEAD + 12 + row * 60, 300, 48 }; }
static const Rect R_TEST = { M, HEAD + 12 + 4 * 60, 470, 52 };
static const Rect R_TEST1 = { M, HEAD + 12 + 4 * 60, 300, 52 };      // Reiter Fronius: Test ...
static const Rect R_NAME1 = { M + 310, HEAD + 12 + 4 * 60, 160, 52 }; // ... und Name von WR 1
// Seite "Weitere Wechselrichter": oben WR 1 (IP nur zur Ansicht), darunter WR 2..5 – je IP-Feld und Knopf "Name"
static Rect xRow(int r, int x, int w) { return { x, HEAD + 12 + r * 54, w, 46 }; }
static Rect xField(int k)   { return xRow(k + 1, M + 70, 240); }
static Rect xNameBtn(int k) { return xRow(k + 1, M + 320, 150); }     // k = -1: WR 1
static const Rect R_XTEST = { M, HEAD + 12 + 5 * 54 + 4, 470, 48 };
static const Rect R_XCHK = { M + 170, HEAD + 12 + 60, 110, 48 };      // Haken "Weitere WR" ein/aus
static const Rect R_XBTN = { M + 290, HEAD + 12 + 60, 180, 48 };      // -> Seite mit den IPs
static const Rect R_IP_AUTO = { M, HEAD + 10, 225, 56 };
static const Rect R_IP_FIX  = { M + 235, HEAD + 10, 225, 56 };
static Rect ipField(int i) { return { M + 160, HEAD + 86 + (i - 5) * 68, 310, 50 }; }
static const int PAD_X = 490, PAD_Y = HEAD + 10;
static const int PAD_W = (800 - M - PAD_X - 2 * 8) / 3;
static const int PAD_H = (480 - M - PAD_Y - 3 * 8) / 4;
static const char* const PAD_KEYS[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", ".", "0", "<-" };
static Rect padKey(int i) { return { PAD_X + (i % 3) * (PAD_W + 8), PAD_Y + (i / 3) * (PAD_H + 8), PAD_W, PAD_H }; }

// Reiter Anzeige
static Rect optBtn(int row, int col) { return { 250 + col * 190, HEAD + 18 + row * 92, 180, 60 }; }

// Reiter System: 5 Zeilen
static const int SYS_Y0 = HEAD + 12, SYS_STEP = 74, SYS_H = 56;
static Rect pollBtn(int i) { return { 250 + i * 108, SYS_Y0, 100, SYS_H }; }
static const Rect R_UPD     = { 250, SYS_Y0 + SYS_STEP, 540, SYS_H };
static const Rect R_PIC     = { 250, SYS_Y0 + 2 * SYS_STEP, 265, SYS_H };
static const Rect R_NIGHT   = { 525, SYS_Y0 + 2 * SYS_STEP, 265, SYS_H };
static const Rect R_FACT    = { 250, SYS_Y0 + 3 * SYS_STEP, 265, SYS_H };
static const Rect R_DAYRST  = { 525, SYS_Y0 + 3 * SYS_STEP, 265, SYS_H };
static const Rect R_SDPG    = { 250, SYS_Y0 + 4 * SYS_STEP, 265, SYS_H };   // -> Seite SD-Karte

// Unterseite Helligkeit & Kontrast
static const int PIC_RAMP_Y = HEAD + 10, PIC_RAMP_H = 26, PIC_RAMP_G = 6, PIC_STEP = 24, PIC_X0 = 16;
static Rect contrastBtn(int i) { return { 250 + i * 136, HEAD + 202, 128, 56 }; }
static Rect brightBtn(int i)   { return { 250 + i * 108, HEAD + 270, 100, 56 }; }
static Rect sleepBtn(int i)    { return { 250 + i * 274, HEAD + 360, 266, 56 }; }

// Unterseite Nachtschaltung
static Rect nightOnBtn(int i)  { return { 250 + i * 190, HEAD + 20, 180, 60 }; }
static Rect nightMinus(int row) { return { 250, HEAD + 100 + row * 80, 90, 60 }; }
static Rect nightVal(int row)   { return { 350, HEAD + 100 + row * 80, 170, 60 }; }
static Rect nightPlus(int row)  { return { 530, HEAD + 100 + row * 80, 90, 60 }; }
static Rect nightLvlBtn(int i) {
  static const int X[3] = { 250, 380, 510 }, W[3] = { 120, 120, 280 };
  return { X[i], HEAD + 270, W[i], 60 };
}

// Tastatur (WLAN)
static const char* const KB_ROWS[3][5][11] = {
  { { "1","2","3","4","5","6","7","8","9","0", nullptr },
    { "q","w","e","r","t","z","u","i","o","p", nullptr },
    { "a","s","d","f","g","h","j","k","l","-", nullptr },
    { "#SHIFT|1.5","y","x","c","v","b","n","m","#BS|1.5", nullptr },
    { "#SYM|2",".","#SPACE|5","@","_", nullptr } },
  { { "1","2","3","4","5","6","7","8","9","0", nullptr },
    { "Q","W","E","R","T","Z","U","I","O","P", nullptr },
    { "A","S","D","F","G","H","J","K","L","-", nullptr },
    { "#SHIFT|1.5","Y","X","C","V","B","N","M","#BS|1.5", nullptr },
    { "#SYM|2",".","#SPACE|5","@","_", nullptr } },
  { { "ä","ö","ü","Ä","Ö","Ü","ß","€","§","°", nullptr },
    { "!","\"","#","$","%","&","/","(",")","=", nullptr },
    { "?","+","*","~","'",":",";","<",">","|", nullptr },
    { "#ABC|1.5","[","]","{","}","\\","^","´","#BS|1.5", nullptr },
    { "#ABC|2",",","#SPACE|5","@","_", nullptr } },
};
static const int KB_Y0 = FY0 + 3 * (FH + FG) + 8;
static const int KB_RH = (480 - KB_Y0 - M) / 5;
static const int KB_GAP = 6;

static bool kbKey(int r, int i, Rect& out, String& t) {
  const char* const* row = KB_ROWS[kbLayer][r];
  float total = 0;
  int n = 0;
  for (; row[n]; n++) {
    const char* bar = strchr(row[n], '|');
    total += bar ? atof(bar + 1) : 1.0f;
  }
  if (i >= n) return false;
  float unit = (800 - 2 * M) / total;
  float x = M;
  for (int k = 0; k < i; k++) {
    const char* bar = strchr(row[k], '|');
    x += unit * (bar ? atof(bar + 1) : 1.0f);
  }
  const char* bar = strchr(row[i], '|');
  float w = unit * (bar ? atof(bar + 1) : 1.0f);
  out = { (int)x + KB_GAP / 2, KB_Y0 + r * KB_RH, (int)w - KB_GAP, KB_RH - KB_GAP };
  t = bar ? String(row[i]).substring(0, bar - row[i]) : String(row[i]);
  return true;
}

static String keyLabel(const String& t) {
  if (t == "#SHIFT") return kbLayer == KB_UPPER ? "ABC" : "abc";
  if (t == "#BS")    return "<-";
  if (t == "#SYM")   return "äö!#";
  if (t == "#ABC")   return "abc";
  if (t == "#SPACE") return "Leerzeichen";
  return t;
}

// kWp / kWh als Text mit Punkt (Eingabe) <-> Zahl
static String numEdit(uint32_t milli) {   // 10240 -> "10.24", 13300 -> "13.3"
  if (milli == 0) return "";
  String s = String(milli / 1000.0f, 2);
  if (s.endsWith("0")) s.remove(s.length() - 1);
  if (s.endsWith(".0")) s.remove(s.length() - 2);
  return s;
}
static bool parseKilo(const String& s, uint32_t& out) {   // "13.3" -> 13300
  String t = s;
  t.trim();
  t.replace(",", ".");
  if (t.length() == 0) { out = 0; return true; }
  char* end = nullptr;
  float v = strtof(t.c_str(), &end);
  if (!end || *end != 0 || v < 0 || v > 1000) return false;
  out = (uint32_t)lroundf(v * 1000.0f);
  return true;
}

static void openSettings(int tab) {
  edVal[0] = froniusHost;
  edVal[1] = numEdit(pvMaxW);
  edVal[2] = numEdit(battWh);
  edVal[3] = wifiSsid;
  edVal[4] = wifiPass;
  edVal[5] = ipAddr;
  edVal[6] = ipMask;
  edVal[7] = ipGw;
  edVal[8] = ipDns;
  for (int i = 0; i < MAX_XINV; i++) { edVal[XF0 + i] = xHost[i]; xTest[i] = ""; }
  for (int i = 0; i <= MAX_XINV; i++) edVal[NAMEF0 + i] = invName[i];
  edXOn = xInvOn;
  xinvPage = false;
  namePage = -1;
  edIpFixed = ipFixed;
  edPoll = pollMs;
  edAnim = animOn;
  edGridChg = gridChg;
  edBkpLim = bkpLimW;
  edBkpRes = bkpReserve;
  edBkpWarn = bkpWarn;
  bkpPage = false;
  picPage = false;
  nightPage = false;
  sdPage = false;
  edTab = tab;
  edField = tab == 0 ? 0 : (tab == 1 ? 3 : 5);
  edShowPass = false;
  kbLayer = KB_LOWER;
  wifiList = false;
  confirmAct = A_NONE;
  screen = SCR_SETTINGS;
  needRedraw = true;
}

static void scanWifi() {
  showMessage("Suche WLAN-Netze ...");
  NetLock lock;
  if (WiFi.status() != WL_CONNECTED) { WiFi.disconnect(); delay(300); }
  int n = WiFi.scanNetworks();
  if (n <= 0) {
    WiFi.disconnect();
    delay(500);
    n = WiFi.scanNetworks();
  }
  scanN = 0;
  for (int pass = 0; pass < n && scanN < 8; pass++) {
    int best = -1;
    for (int i = 0; i < n; i++) {
      String s = WiFi.SSID(i);
      if (s.length() == 0) continue;
      bool dup = false;
      for (int k = 0; k < scanN; k++) if (scanSsid[k] == s) dup = true;
      if (dup) continue;
      if (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best)) best = i;
    }
    if (best < 0) break;
    scanSsid[scanN] = WiFi.SSID(best);
    scanRssi[scanN] = WiFi.RSSI(best);
    scanN++;
  }
  WiFi.scanDelete();
  wifiList = true;
  needRedraw = true;
}

static Rect listRow(int i) { return { M, FY0 + 4 + i * 52, 800 - 2 * M, 46 }; }

static void drawWifiList() {
  useFont(fT);
  text("WLAN wählen", M + 6, HEAD / 2, C_ACC_BLUE, ML_DATUM);
  button(R_SAVE, "Abbrechen", false, C_BTN, C_TEXT, true);
  if (scanN == 0) {
    useFont(fB);
    text("Keine Netze gefunden", 400, 240, C_TEXT, MC_DATUM);
    return;
  }
  for (int i = 0; i < scanN; i++) {
    Rect r = listRow(i);
    bool cur = scanSsid[i] == edVal[3];
    canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 8, cur ? C_BTN_SEL : C_BTN);
    useFont(fT);
    text(scanSsid[i], r.x + 14, r.y + r.h / 2, cur ? C_ACC_GRN : C_TEXT, ML_DATUM);
    int q = scanRssi[i];
    const char* stufe = q > -60 ? "stark" : (q > -72 ? "mittel" : "schwach");
    useFont(fS);
    text(String(stufe) + "  " + String(q) + " dBm", r.x + r.w - 14, r.y + r.h / 2, C_DIM, MR_DATUM);
  }
}

static void drawField(const Rect& r, int i, bool active) {
  canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 8, C_TILE);
  canvas.drawRoundRect(r.x, r.y, r.w, r.h, 8, active ? C_ACC_GRN : C_BTN);
  String shown = edVal[i];
  if (isPassField(i) && !edShowPass) {
    shown = "";
    for (size_t k = 0; k < edVal[i].length(); k++)
      if (((uint8_t)edVal[i][k] & 0xC0) != 0x80) shown += "*";
  }
  if (active) shown += "_";
  useFont(fT);
  while (shown.length() > 1 && canvas.textWidth(shown) > r.w - 20) shown.remove(0, 1);
  text(shown, r.x + 10, r.y + r.h / 2, C_TEXT, ML_DATUM);
}

static void drawKeyboard() {
  for (int r = 0; r < 5; r++) {
    for (int i = 0;; i++) {
      Rect k;
      String t;
      if (!kbKey(r, i, k, t)) break;
      bool special = t.startsWith("#");
      bool active = (t == "#SHIFT" && kbLayer == KB_UPPER);
      canvas.fillSmoothRoundRect(k.x, k.y, k.w, k.h, 8, active ? C_BTN_SEL : (special ? C_TILE : C_BTN));
      useFont(special ? fS : fB);
      text(keyLabel(t), k.x + k.w / 2, k.y + k.h / 2, C_TEXT, MC_DATUM);
    }
  }
}

static void drawPad() {
  for (int i = 0; i < 12; i++) {
    Rect k = padKey(i);
    canvas.fillSmoothRoundRect(k.x, k.y, k.w, k.h, 10, i == 11 ? C_TILE : C_BTN);
    useFont(fB);
    text(PAD_KEYS[i], k.x + k.w / 2, k.y + k.h / 2, C_TEXT, MC_DATUM);
  }
}

static void drawSettingsBody();

static void drawSettings() {
  drawSettingsBody();
  if (millis() < toastUntil) {
    canvas.fillRect(0, 0, 800, HEAD, C_TILE);
    canvas.drawFastHLine(0, HEAD - 1, 800, toastColor);
    fitFont(toastText, 760, &fT, &fS);
    text(toastText, 400, HEAD / 2, toastColor, MC_DATUM);
  }
}

// ---------------------------------------------------------------
// Nachtschaltung
// ---------------------------------------------------------------
static int nowMinutes() {
  struct tm t;
  if (!localTime(t)) return -1;
  return t.tm_hour * 60 + t.tm_min;
}
static bool nightNow() {
  if (!nightOn || nightFrom == nightTo) return false;
  int m = nowMinutes();
  if (m < 0) return false;                       // Uhrzeit noch unbekannt
  return nightFrom < nightTo ? (m >= nightFrom && m < nightTo) : (m >= nightFrom || m < nightTo);
}
// Helligkeit fuer jetzt: Tag/Nacht, wach/Ruhezustand. Bei einer Stoerung leuchtet
// das Display auch im Ruhezustand gedimmt, damit man das Symbol sieht.
static int wantedDuty() {
  bool err = netError() != NE_NONE;
  if (!nightNow()) {
    if (!dimmed) return brightDuty(brightPct);
    return (!sleepBlack || err) ? dimDuty() : 0;
  }
  uint8_t np = NIGHT_PCT[nightLvl];
  if (np == 0) {                                 // nachts aus – nach Beruehrung kurz an
    if (!dimmed) return brightDuty(min(brightPct, NIGHT_WAKE_PCT));
    return err ? brightDuty(10) : 0;
  }
  int d = brightDuty(min(brightPct, np));
  if (!dimmed) return d;
  return (!sleepBlack || err) ? min(d, (int)BRIGHT_DIM) : 0;
}
static String hhmm(int m) {
  char b[8];
  snprintf(b, sizeof(b), "%02d:%02d", m / 60, m % 60);
  return String(b);
}

static void drawPicture() {
  useFont(fT);
  text("Helligkeit & Kontrast", M + 6, HEAD / 2, C_TEXT, ML_DATUM);
  button(R_SAVE, "Fertig", false, C_BTN, C_ACC_GRN, true);
  for (int row = 0; row < 4; row++) {
    int y = PIC_RAMP_Y + row * (PIC_RAMP_H + PIC_RAMP_G);
    for (int i = 0; i < 32; i++) {
      uint16_t r = (row == 0 || row == 1) ? i : 0;
      uint16_t g = (row == 0 || row == 2) ? (i * 63 + 15) / 31 : 0;
      uint16_t b = (row == 0 || row == 3) ? i : 0;
      canvas.fillRect(PIC_X0 + i * PIC_STEP, y, PIC_STEP, PIC_RAMP_H, (uint16_t)((r << 11) | (g << 5) | b));
    }
  }
  int yh = PIC_RAMP_Y + 4 * (PIC_RAMP_H + PIC_RAMP_G) + 10;
  useFont(fS);
  text("Jede Leiste soll gleichmäßig von Schwarz nach hell verlaufen.", M + 6, yh, C_DIM, ML_DATUM);
  text("Kontrast: Hintergrund dunkel, die linken Stufen noch erkennbar.", M + 6, yh + 24, C_DIM, ML_DATUM);
  useFont(fT);
  text("Kontrast", M + 6, contrastBtn(0).y + 30, C_TEXT, ML_DATUM);
  for (int i = 0; i < 4; i++) button(contrastBtn(i), CONTRAST_LABEL[i], contrastLvl == i);
  useFont(fT);
  text("Helligkeit", M + 6, brightBtn(0).y + 30, C_TEXT, ML_DATUM);
  for (int i = 0; i < 5; i++) button(brightBtn(i), String(BRIGHT_CHOICES[i]) + " %", brightPct == BRIGHT_CHOICES[i]);
  useFont(fT);
  text("Nach 5 min", M + 6, sleepBtn(0).y + 16, C_TEXT, ML_DATUM);
  useFont(fS);
  text("ohne Berührung", M + 6, sleepBtn(0).y + 42, C_DIM, ML_DATUM);
  button(sleepBtn(0), "Abdimmen", !sleepBlack);
  button(sleepBtn(1), "Schwarz (schont Licht)", sleepBlack);
}

static void pictureTap(int x, int y) {
  if (hit(R_SAVE, x, y)) { picPage = false; return; }
  for (int i = 0; i < 4; i++)
    if (hit(contrastBtn(i), x, y)) {
      contrastLvl = i;
      disp::setGamma(CONTRAST_GAMMA[i]);
      prefs.begin(NVS_NS, false);
      prefs.putUChar("contrast", contrastLvl);
      prefs.end();
      return;
    }
  for (int i = 0; i < 5; i++)
    if (hit(brightBtn(i), x, y)) {
      brightPct = BRIGHT_CHOICES[i];
      appliedDuty = -1;
      prefs.begin(NVS_NS, false);
      prefs.putUChar("bright", brightPct);
      prefs.end();
      return;
    }
  for (int i = 0; i < 2; i++)
    if (hit(sleepBtn(i), x, y)) {
      sleepBlack = i == 1;
      prefs.begin(NVS_NS, false);
      prefs.putBool("sleepblk", sleepBlack);
      prefs.end();
      return;
    }
}

static void drawNight() {
  useFont(fT);
  text("Nachtschaltung", M + 6, HEAD / 2, C_TEXT, ML_DATUM);
  button(R_SAVE, "Fertig", false, C_BTN, C_ACC_GRN, true);
  useFont(fT);
  text("Nachtschaltung", M + 6, nightOnBtn(0).y + 30, C_TEXT, ML_DATUM);
  button(nightOnBtn(0), "Aus", !nightOn);
  button(nightOnBtn(1), "Ein", nightOn);
  static const char* const ROW[2] = { "Von", "Bis" };
  for (int r = 0; r < 2; r++) {
    uint16_t col = nightOn ? C_TEXT : C_DIM;
    useFont(fT);
    text(ROW[r], M + 6, nightVal(r).y + 30, col, ML_DATUM);
    button(nightMinus(r), "-", false);
    button(nightPlus(r), "+", false);
    Rect v = nightVal(r);
    canvas.drawRoundRect(v.x, v.y, v.w, v.h, 12, C_BTN);
    String t = hhmm(r == 0 ? nightFrom : nightTo) + " Uhr";
    fitFont(t, v.w - 16, &fB, &fT);
    text(t, v.x + v.w / 2, v.y + v.h / 2, col, MC_DATUM);
  }
  useFont(fT);
  text("Helligkeit", M + 6, nightLvlBtn(0).y + 16, nightOn ? C_TEXT : C_DIM, ML_DATUM);
  useFont(fS);
  text("nachts höchstens", M + 6, nightLvlBtn(0).y + 42, C_DIM, ML_DATUM);
  for (int i = 0; i < 3; i++) button(nightLvlBtn(i), NIGHT_LABEL[i], nightLvl == i);
  useFont(fS);
  int y = nightLvlBtn(0).y + 90;
  text("Gilt auch nach Berührung; der Ruhezustand nach 5 min bleibt.", M + 6, y, C_DIM, ML_DATUM);
  text("Bei \"Aus\" leuchtet das Display nach Berührung mit " + String(NIGHT_WAKE_PCT) + " % auf.", M + 6, y + 24,
       C_DIM, ML_DATUM);
  int m = nowMinutes();
  String st = m < 0 ? String("Uhrzeit noch unbekannt") : "Jetzt " + hhmm(m) + " Uhr – " + (nightNow() ? "Nacht" : "Tag");
  text(st, M + 6, 480 - M - 4, nightNow() ? C_ACC_GRN : C_DIM, BL_DATUM);
}

static void nightSave() {
  prefs.begin(NVS_NS, false);
  prefs.putBool("nighton", nightOn);
  prefs.putUShort("nightfrom", nightFrom);
  prefs.putUShort("nightto", nightTo);
  prefs.putUChar("nightlvl", nightLvl);
  prefs.end();
  appliedDuty = -1;
}

static void nightTap(int x, int y) {
  if (hit(R_SAVE, x, y)) { nightPage = false; return; }
  for (int i = 0; i < 2; i++)
    if (hit(nightOnBtn(i), x, y)) { nightOn = i == 1; nightSave(); return; }
  for (int r = 0; r < 2; r++) {
    uint16_t& v = r == 0 ? nightFrom : nightTo;
    if (hit(nightMinus(r), x, y)) { v = (v + 1440 - 30) % 1440; v -= v % 30; nightSave(); return; }
    if (hit(nightPlus(r), x, y))  { v = (v - v % 30 + 30) % 1440; nightSave(); return; }
  }
  for (int i = 0; i < 3; i++)
    if (hit(nightLvlBtn(i), x, y)) { nightLvl = i; nightSave(); return; }
}

// ---------------------------------------------------------------
// Seite "Ersatzstrom" (Reiter Anzeige): Reserve, Warnlimit, Grenze je Phase.
// Reserve und Warnlimit stehen im Wechselrichter unter Notstrom, liefert die Solar API aber nicht.
// ---------------------------------------------------------------
static Rect bkpMinus(int row) { return { 330, HEAD + 20 + row * 100, 90, 60 }; }
static Rect bkpVal(int row)   { return { 430, HEAD + 20 + row * 100, 170, 60 }; }
static Rect bkpPlus(int row)  { return { 610, HEAD + 20 + row * 100, 90, 60 }; }

static void bkpStep(int row, int dir) {
  if (row == 0) {             // Reserve: keine <-> 5..80 %
    int v = edBkpRes;
    if (dir > 0) v = v == 0 ? BKP_RES_MIN : min(v + 1, (int)BKP_RES_MAX);
    else v = v <= BKP_RES_MIN ? 0 : v - 1;
    edBkpRes = (uint8_t)v;
  } else if (row == 1) {      // Warnlimit: keins <-> 5..50 %
    int v = edBkpWarn;
    if (dir > 0) v = v == 0 ? 5 : min(v + 1, (int)BKP_WARN_MAX);
    else v = v <= 5 ? 0 : v - 1;
    edBkpWarn = (uint8_t)v;
  } else {                    // Grenze je Phase 0,5..6 kW in 0,25-kW-Schritten
    if (dir > 0 && edBkpLim < 6000) edBkpLim += 250;
    if (dir < 0 && edBkpLim > 500) edBkpLim -= 250;
  }
}

static void drawBkpPage() {
  useFont(fT);
  text("Ersatzstrom", M + 6, HEAD / 2, C_TEXT, ML_DATUM);
  button(R_SAVE, "Fertig", false, C_BTN, C_ACC_GRN, true);
  static const char* const NAME[3] = { "Reserve", "Warnlimit", "Grenze je Phase" };
  static const char* const SUB[3] = { "wie im Wechselrichter", "Ladestand orange", "Ampel Last je Phase" };
  for (int r = 0; r < 3; r++) {
    useFont(fT);
    text(NAME[r], M + 6, bkpVal(r).y + 16, C_TEXT, ML_DATUM);
    useFont(fXS);
    text(SUB[r], M + 6, bkpVal(r).y + 44, C_DIM, ML_DATUM);
    button(bkpMinus(r), "-", false);
    button(bkpPlus(r), "+", false);
    Rect v = bkpVal(r);
    canvas.drawRoundRect(v.x, v.y, v.w, v.h, 12, C_BTN);
    String t;
    bool off = false;
    if (r == 0) { off = edBkpRes == 0; t = off ? String("keine") : String(String(edBkpRes) + " %"); }
    else if (r == 1) { off = edBkpWarn == 0; t = off ? String("keins") : String(String(edBkpWarn) + " %"); }
    else t = fmt(edBkpLim / 1000.0f, 2) + " kW";
    fitFont(t, v.w - 16, &fB, &fT);
    text(t, v.x + v.w / 2, v.y + v.h / 2, off ? C_DIM : C_ACC_GRN, MC_DATUM);
  }
  useFont(fXS);
  int y = bkpVal(2).y + 90;
  float ms = battMinSoc();
  text("Reserve: bis dahin entlädt der Wechselrichter im Normalbetrieb.", M + 6, y, C_DIM, ML_DATUM);
  text("Im Ersatzstrom gibt er sie frei – dann gilt die Entladegrenze" +
           (ms > 0 ? String(" des Speichers (" + fmt(ms, 0) + " %).") : String(" des Speichers.")),
       M + 6, y + 22, C_DIM, ML_DATUM);
  text("Werte stehen im Wechselrichter unter Notstrom – bitte von dort abschreiben.", M + 6, y + 44, C_DIM,
       ML_DATUM);
  String st = "Gespeichert wird mit \"Speichern\".";
  uint16_t sc = C_DIM;
  if (battInfo.valid && !isnan(battInfo.bkpSet)) {
    bool on = battInfo.bkpSet >= 0.5f;
    st += on ? "   Wechselrichter meldet: Notstrom eingerichtet" : "   Wechselrichter meldet: kein Notstrom";
    if (on && edBkpRes == 0) sc = C_ACC_ORG;
  }
  fitFont(st, 800 - 2 * M - 12, &fXS);
  text(st, M + 6, y + 66, sc, ML_DATUM);
}

static void bkpTap(int x, int y) {
  if (hit(R_SAVE, x, y)) { bkpPage = false; return; }
  for (int r = 0; r < 3; r++) {
    if (hit(bkpMinus(r), x, y)) { bkpStep(r, -1); return; }
    if (hit(bkpPlus(r), x, y))  { bkpStep(r, +1); return; }
  }
}

// ---------------------------------------------------------------
// Verlauf auf SD-Karte (Aufzeichnung, Seite "Verlauf", Seite "SD-Karte")
// ---------------------------------------------------------------
#include "verlauf.h"

// Haken-Feld: Kaestchen links, "Ein"/"Aus" rechts daneben
static void drawCheck(const Rect& r, bool on) {
  canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 10, on ? C_BTN_SEL : C_BTN);
  if (on) canvas.drawRoundRect(r.x, r.y, r.w, r.h, 10, C_ACC_GRN);
  int bx = r.x + 10, by = r.y + (r.h - 28) / 2;
  canvas.drawRoundRect(bx, by, 28, 28, 5, on ? C_ACC_GRN : C_DIM);
  if (on) {
    canvas.drawWideLine(bx + 6, by + 15, bx + 12, by + 21, 2.0f, C_ACC_GRN);
    canvas.drawWideLine(bx + 12, by + 21, bx + 23, by + 7, 2.0f, C_ACC_GRN);
  }
  useFont(fT);
  text(on ? "Ein" : "Aus", bx + 40, r.y + r.h / 2, on ? C_TEXT : C_DIM, ML_DATUM);
}

static void keyInput(const String& t);

// Knopf "Name": zeigt den eigenen Namen, sonst "Name ..."
static void nameButton(const Rect& r, int idx) {
  const String& n = edVal[NAMEF0 + idx];
  canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 12, C_BTN);
  String t = n.length() ? n : String(idx == 0 && !xinvPage ? "Name WR 1 ..." : "Name ...");
  fitFont(t, r.w - 12, &fT, &fS, &fXS);
  while (t.length() > 1 && canvas.textWidth(t) > r.w - 12) {     // sehr lang: hinten kuerzen
    t.remove(t.length() - 1);
    while (t.length() && ((uint8_t)t[t.length() - 1] & 0xC0) == 0x80) t.remove(t.length() - 1);
  }
  text(t, r.x + r.w / 2, r.y + r.h / 2, n.length() ? C_TEXT : C_DIM, MC_DATUM);
}

// Anzahl Zeichen (UTF-8: Folgebytes nicht mitzaehlen)
static int charCount(const String& s) {
  int n = 0;
  for (size_t i = 0; i < s.length(); i++) if (((uint8_t)s[i] & 0xC0) != 0x80) n++;
  return n;
}

// Seite "Name": eigener Name fuer einen Wechselrichter, Bildschirmtastatur wie beim WLAN
static void drawNamePage() {
  int f = NAMEF0 + namePage;
  useFont(fT);
  text("Name Wechselrichter " + String(namePage + 1), M + 6, HEAD / 2, C_TEXT, ML_DATUM);
  button(R_SAVE, "Fertig", false, C_BTN, C_ACC_GRN, true);
  Rect r = { FX, FY0, 800 - M - FX, FH };
  useFont(fS);
  text("Name", M + 6, r.y + r.h / 2, C_ACC_GRN, ML_DATUM);
  drawField(r, f, true);
  String ip = namePage == 0 ? edVal[0] : edVal[XF0 + namePage - 1];
  useFont(fS);
  text("Leer lassen = \"Wechselrichter " + String(namePage + 1) + "\"   –   höchstens " + String(INV_NAME_MAX) +
           " Zeichen (" + String(charCount(edVal[f])) + ")",
       M + 6, FY0 + (FH + FG) + FH / 2, C_DIM, ML_DATUM);
  if (ip.length()) text("IP " + ip, M + 6, FY0 + 2 * (FH + FG) + FH / 2, C_DIM, ML_DATUM);
  drawKeyboard();
}

static void nameTap(int x, int y) {
  if (hit(R_SAVE, x, y)) {
    int idx = namePage;
    edVal[NAMEF0 + idx].trim();
    namePage = -1;
    kbLayer = KB_LOWER;
    // zurueck: Seite "Weitere WR" (dort geoeffnet) bzw. Reiter Fronius
    edField = xinvPage ? (idx == 0 ? XF0 : XF0 + idx - 1) : 0;
    return;
  }
  for (int r = 0; r < 5; r++) {
    for (int i = 0;; i++) {
      Rect k;
      String t;
      if (!kbKey(r, i, k, t)) break;
      if (!hit(k, x, y)) continue;
      bool ctrl = t == "#SHIFT" || t == "#SYM" || t == "#ABC" || t == "#BS";
      if (ctrl || charCount(edVal[edField]) < INV_NAME_MAX) keyInput(t);
      return;
    }
  }
}

// Seite "Weitere Wechselrichter": bis zu 4 IPs, Verbindung testen, Ziffernblock
static void drawXInv() {
  useFont(fT);
  text("Weitere Wechselrichter", M + 6, HEAD / 2, C_TEXT, ML_DATUM);
  button(R_SAVE, "Fertig", false, C_BTN, C_ACC_GRN, true);
  {                                                // WR 1: IP steht im Reiter Fronius
    Rect r = xRow(0, M + 70, 240);
    useFont(fS);
    text("WR 1", M + 4, r.y + r.h / 2, C_DIM, ML_DATUM);
    canvas.drawRoundRect(r.x, r.y, r.w, r.h, 8, C_BTN);
    useFont(fT);
    text(edVal[0].length() ? edVal[0] : String("--"), r.x + 10, r.y + r.h / 2, C_DIM, ML_DATUM);
    nameButton(xNameBtn(-1), 0);
  }
  for (int k = 0; k < MAX_XINV; k++) {
    int i = XF0 + k;
    Rect r = xField(k);
    useFont(fS);
    text("WR " + String(k + 2), M + 4, r.y + r.h / 2, i == edField ? C_ACC_GRN : C_DIM, ML_DATUM);
    drawField(r, i, i == edField);
    nameButton(xNameBtn(k), k + 1);
  }
  button(R_XTEST, "Verbindung testen", false);
  useFont(fXS);
  int y = R_XTEST.y + R_XTEST.h + 18;
  bool tested = false;
  for (int k = 0; k < MAX_XINV; k++) if (xTest[k].length()) tested = true;
  if (tested) {
    for (int k = 0; k < MAX_XINV; k++) {
      if (!edVal[XF0 + k].length()) continue;
      String nm = edVal[NAMEF0 + k + 1].length() ? edVal[NAMEF0 + k + 1] : "WR " + String(k + 2);
      String t = nm + ": " + (xTest[k].length() ? xTest[k] : String("--"));
      fitFont(t, PAD_X - M - 14, &fXS);
      text(t, M + 4, y, xTest[k].startsWith("ok") && xTest[k].indexOf('!') < 0 ? C_ACC_GRN : C_ACC_ORG, ML_DATUM);
      y += 20;
    }
  } else {
    text("Nur Fronius, die beim ersten NICHT schon", M + 4, y, C_DIM, ML_DATUM);
    text("per Smart Meter erscheinen – nie beides.", M + 4, y + 20, C_DIM, ML_DATUM);
    text("Ein Datamanager mit mehreren WR = eine IP.", M + 4, y + 40, C_DIM, ML_DATUM);
    text("Höchstens 4 – größere Anlagen per Smart Meter.", M + 4, y + 60, C_DIM, ML_DATUM);
  }
  drawPad();
}

static bool testXInv(int k);
static void keyInput(const String& t);

static void xinvTap(int x, int y) {
  if (hit(R_SAVE, x, y)) { xinvPage = false; edField = 0; return; }
  for (int k = 0; k < MAX_XINV; k++) {
    if (hit(xField(k), x, y)) { edField = XF0 + k; return; }
    if (hit(xNameBtn(k), x, y)) { namePage = k + 1; edField = NAMEF0 + k + 1; kbLayer = KB_LOWER; return; }
  }
  if (hit(xNameBtn(-1), x, y)) { namePage = 0; edField = NAMEF0; kbLayer = KB_LOWER; return; }
  if (hit(R_XTEST, x, y)) {
    showMessage("Prüfe weitere Wechselrichter ...");
    int n = 0;
    for (int k = 0; k < MAX_XINV; k++) {
      edVal[XF0 + k].trim();
      if (edVal[XF0 + k].length()) { testXInv(k); n++; } else xTest[k] = "";
    }
    if (!n) toast("Keine IP eingetragen", C_ACC_ORG);
    return;
  }
  for (int i = 0; i < 12; i++) {
    if (hit(padKey(i), x, y)) {
      if (edField >= XF0 && edField < NAMEF0 && (edVal[edField].length() < 15 || i == 11)) {
        keyInput(PAD_KEYS[i]);
        xTest[edField - XF0] = "";
      }
      return;
    }
  }
}

static void drawSettingsBody() {
  if (picPage) { drawPicture(); return; }
  if (nightPage) { drawNight(); return; }
  if (bkpPage) { drawBkpPage(); return; }
  if (sdPage) { drawSdPage(); return; }
  if (namePage >= 0) { drawNamePage(); return; }
  if (xinvPage) { drawXInv(); return; }
  if (wifiList) { drawWifiList(); return; }
  for (int i = 0; i < NTAB; i++) button(tabRect(i), TAB_NAME[i], edTab == i, C_BTN, C_TEXT, true);
  button(R_CANCEL, "Abbrechen", false, C_BTN, C_TEXT, true);
  button(R_SAVE, "Speichern", false, C_BTN, C_ACC_GRN, true);

  if (edTab == 0) {
    for (int row = 0; row < 4; row++) {
      int i = FRO_FIELDS[row];
      Rect r = froField(row);
      if (i < 0) {                                   // Zeile "Weitere WR"
        useFont(fS);
        text("Weitere WR", M + 4, r.y + r.h / 2, C_DIM, ML_DATUM);
        drawCheck(R_XCHK, edXOn);
        int n = 0;
        for (int k = 0; k < MAX_XINV; k++) if (edVal[XF0 + k].length()) n++;
        button(R_XBTN, edXOn ? (n ? String("IPs (" + String(n) + ") ...") : String("IPs eintragen ...")) : String("IPs ..."),
               false, C_BTN, edXOn ? C_TEXT : C_DIM, true);
        continue;
      }
      fitFont(FIELD_LABEL[i], r.x - M - 10, &fS, &fXS);
      text(FIELD_LABEL[i], M + 4, r.y + r.h / 2, i == edField ? C_ACC_GRN : C_DIM, ML_DATUM);
      drawField(r, i, i == edField);
    }
    button(R_TEST1, "Verbindung testen", false);
    nameButton(R_NAME1, 0);
    useFont(fXS);
    int y = R_TEST.y + R_TEST.h + 20;
    text("Weitere WR: bis zu 4 Fronius ohne eigenen Smart Meter", M + 4, y, C_DIM, ML_DATUM);
    text("PV-Leistung: Vollausschlag des PV-Rings (z. B. 13.3)", M + 4, y + 22, C_DIM, ML_DATUM);
    text(battCapReported() > 0 ? "Batterie: meldet " + fmt(battCapReported() / 1000.0f, 2) +
                                     " kWh – eigener Wert hat Vorrang"
                               : String("Batterie: nur nötig, wenn der Speicher nichts meldet"),
         M + 4, y + 44, C_DIM, ML_DATUM);
    text("Solar API am Wechselrichter einschalten!", M + 4, y + 66, C_DIM, ML_DATUM);
    drawPad();
  } else if (edTab == 1) {
    for (int i = 3; i <= 4; i++) {
      Rect r = fieldRect(i);
      useFont(fS);
      text(FIELD_LABEL[i], M + 6, r.y + r.h / 2, i == edField ? C_ACC_GRN : C_DIM, ML_DATUM);
      drawField(r, i, i == edField);
      if (isPassField(i)) button(sideBtn(i), edShowPass ? "Verbergen" : "Zeigen", edShowPass);
      if (i == 3) button(sideBtn(i), "Suchen", false);
    }
    String st = WiFi.status() == WL_CONNECTED
                  ? "Verbunden: " + WiFi.SSID() + "   " + String(WiFi.RSSI()) + " dBm"
                  : String("Nicht verbunden");
    fitFont(st, 800 - 2 * M - 12, &fT, &fS);
    text(st, M + 6, FY0 + 2 * (FH + FG) + FH / 2, WiFi.status() == WL_CONNECTED ? C_DIM : C_ACC_ORG, ML_DATUM);
    drawKeyboard();
  } else if (edTab == 2) {
    button(R_IP_AUTO, "Automatisch", !edIpFixed);
    button(R_IP_FIX, "Feste IP", edIpFixed);
    String cur[4] = { WiFi.localIP().toString(), WiFi.subnetMask().toString(),
                      WiFi.gatewayIP().toString(), WiFi.dnsIP().toString() };
    for (int i = 5; i <= 8; i++) {
      Rect r = ipField(i);
      useFont(fT);
      text(FIELD_LABEL[i], M + 4, r.y + r.h / 2, edIpFixed && i == edField ? C_ACC_GRN : C_DIM, ML_DATUM);
      if (edIpFixed) {
        drawField(r, i, i == edField);
      } else {
        canvas.drawRoundRect(r.x, r.y, r.w, r.h, 8, C_BTN);
        useFont(fT);
        text(cur[i - 5], r.x + 10, r.y + r.h / 2, C_DIM, ML_DATUM);
      }
    }
    useFont(fS);
    text(edIpFixed ? "Feste IP außerhalb des DHCP-Bereichs wählen" : "Aktuelle Werte vom Router (DHCP)",
         M + 4, 480 - M - 4, C_DIM, BL_DATUM);
    if (edIpFixed) drawPad();
  } else if (edTab == 3) {
    // Ausrichtung wirkt sofort (wird direkt gespeichert)
    useFont(fT);
    text("Ausrichtung", M + 6, optBtn(0, 0).y + 16, C_TEXT, ML_DATUM);
    useFont(fXS);
    text("USB-Anschluss links", M + 6, optBtn(0, 0).y + 44, C_DIM, ML_DATUM);
    text("oder rechts", M + 6, optBtn(0, 0).y + 64, C_DIM, ML_DATUM);
    button(optBtn(0, 0), "Normal", !rot180);
    button(optBtn(0, 1), "Gedreht 180°", rot180);
    useFont(fT);
    text("Energiefluss", M + 6, optBtn(1, 0).y + 16, C_TEXT, ML_DATUM);
    useFont(fXS);
    text("Flussrichtung", M + 6, optBtn(1, 0).y + 44, C_DIM, ML_DATUM);
    button(optBtn(1, 0), "Pfeile", !edAnim);
    button(optBtn(1, 1), "Laufende Punkte", edAnim);
    useFont(fT);
    text("Netzladung", M + 6, optBtn(2, 0).y + 16, C_TEXT, ML_DATUM);
    useFont(fXS);
    text("Batterie lädt auch", M + 6, optBtn(2, 0).y + 44, C_DIM, ML_DATUM);
    text("aus dem Netz", M + 6, optBtn(2, 0).y + 64, C_DIM, ML_DATUM);
    button(optBtn(2, 0), "Nein", !edGridChg);
    button(optBtn(2, 1), "Ja", edGridChg);
    useFont(fT);
    text("Ersatzstrom", M + 6, optBtn(3, 0).y + 16, C_TEXT, ML_DATUM);
    useFont(fXS);
    text("Reserve, Warnlimit, Phasen", M + 6, optBtn(3, 0).y + 44, C_DIM, ML_DATUM);
    {
      Rect b = { optBtn(3, 0).x, optBtn(3, 0).y, optBtn(3, 1).x + optBtn(3, 1).w - optBtn(3, 0).x, optBtn(3, 0).h };
      String t = "Reserve " + (edBkpRes ? String(String(edBkpRes) + " %") : String("keine")) + " – " +
                 fmt(edBkpLim / 1000.0f, 1) + " kW je Phase ...";
      button(b, t, false, C_BTN, C_TEXT, true);
    }
    useFont(fXS);
    text("Ausrichtung gilt sofort – Netzladung zählt bei Ja nicht als Verbrauch", M + 6,
         480 - M - 10, C_DIM, BL_DATUM);
  } else {
    useFont(fT);
    text("Abfrage alle", M + 6, pollBtn(0).y + 30, C_TEXT, ML_DATUM);
    for (int i = 0; i < 5; i++) button(pollBtn(i), POLL_LABEL[i], edPoll == POLL_CHOICES[i]);
    useFont(fT);
    text("Firmware " FW_VERSION, M + 6, R_UPD.y + 16, C_TEXT, ML_DATUM);
    useFont(fS);
    text("CrowPanel " BOARD_NAME, M + 6, R_UPD.y + 46, C_DIM, ML_DATUM);
    if (updateVersion.length())
      button(R_UPD, "Update " + updateVersion + " installieren", false, C_BTN_SEL, C_SEL_TXT);
    else
      button(R_UPD, "Nach Update suchen", false);
    useFont(fT);
    text("Bild", M + 6, R_PIC.y + 30, C_TEXT, ML_DATUM);
    button(R_PIC, "Helligkeit & Kontrast ...", false, C_BTN, C_TEXT, true);
    button(R_NIGHT, nightOn ? "Nacht " + hhmm(nightFrom) + "–" + hhmm(nightTo) + " ..." : String("Nachtschaltung ..."),
           false, C_BTN, C_TEXT, true);
    useFont(fT);
    text("Zurücksetzen", M + 6, R_FACT.y + 30, C_TEXT, ML_DATUM);
    button(R_FACT, "Werkseinstellungen", false, C_BTN_RED);
    button(R_DAYRST, "Tageswerte", false, C_BTN_RED);
    useFont(fT);
    text("Verlauf", M + 6, R_SDPG.y + 28, C_TEXT, ML_DATUM);
    button(R_SDPG, "SD-Karte ...", false, C_BTN, C_TEXT, true);
    useFont(fS);
    text(sdOk ? "SD-Karte: " + sdInfoText() : String("keine SD-Karte"), R_SDPG.x + R_SDPG.w + 14, R_SDPG.y + 28,
         sdOk ? C_DIM : C_OFF, ML_DATUM);
    String info = WiFi.status() == WL_CONNECTED
                    ? "Display-IP " + WiFi.localIP().toString() + "   WLAN " + WiFi.SSID() + "   " +
                        String(WiFi.RSSI()) + " dBm"
                    : String("WLAN nicht verbunden");
    fitFont(info, 800 - 2 * M, &fS);
    text(info, M + 6, 480 - M - 4, C_DIM, BL_DATUM);
  }
}

// ---------------------------------------------------------------
// Einstellungen speichern
// ---------------------------------------------------------------
static bool parseIp(const String& s, IPAddress& out) { return s.length() && out.fromString(s); }

static uint32_t ipU32(const IPAddress& a) {
  return ((uint32_t)a[0] << 24) | ((uint32_t)a[1] << 16) | ((uint32_t)a[2] << 8) | a[3];
}

static bool validMask(const IPAddress& m) {
  uint32_t v = ipU32(m);
  if (v == 0) return false;
  uint32_t inv = ~v;
  return (inv & (inv + 1)) == 0;
}

static bool connectWifi(uint32_t timeoutMs);

static void setRotation(bool on) {
  if (on == rot180) return;
  rot180 = on;
  disp::setRotate180(on);
  prefs.begin(NVS_NS, false);
  prefs.putBool("rot180", rot180);
  prefs.end();
}

static void saveSettings() {
  for (int i = 0; i < NF; i++) if (!isPassField(i)) edVal[i].trim();
  IPAddress hostIp;
  if (!parseIp(edVal[0], hostIp)) { edTab = 0; edField = 0; toast("IP des Wechselrichters fehlt oder ungültig", C_ACC_ORG); return; }
  if (edXOn) {
    IPAddress xi[MAX_XINV];
    int n = 0;
    for (int k = 0; k < MAX_XINV; k++) {
      int f = XF0 + k;
      if (!edVal[f].length()) continue;
      String nm = "Wechselrichter " + String(k + 2);
      auto bad = [&](const String& m) { edTab = 0; xinvPage = true; edField = f; toast(m, C_ACC_ORG); };
      if (!parseIp(edVal[f], xi[k])) { bad(nm + ": IP ungültig (oder leer lassen)"); return; }
      if (xi[k] == hostIp) { bad(nm + ": andere IP als Wechselrichter 1 eintragen"); return; }
      for (int j = 0; j < k; j++)
        if (edVal[XF0 + j].length() && xi[j] == xi[k]) { bad(nm + ": IP schon bei Wechselrichter " + String(j + 2)); return; }
      n++;
    }
    if (n == 0) edXOn = false;             // Haken ohne IP: nichts zu tun
  }
  uint32_t pv, bat;
  if (!parseKilo(edVal[1], pv)) { edTab = 0; edField = 1; toast("PV-Leistung ungültig (z. B. 13.3)", C_ACC_ORG); return; }
  if (!parseKilo(edVal[2], bat)) { edTab = 0; edField = 2; toast("Batterie ungültig (z. B. 12.8)", C_ACC_ORG); return; }
  if (edVal[3].length() == 0) { edTab = 1; edField = 3; toast("WLAN-Name fehlt", C_ACC_ORG); return; }
  if (edIpFixed) {
    IPAddress ip, mask, gw, dns;
    if (!parseIp(edVal[5], ip)) { edTab = 2; edField = 5; toast("IP-Adresse ungültig", C_ACC_ORG); return; }
    if (!parseIp(edVal[6], mask) || !validMask(mask)) { edTab = 2; edField = 6; toast("Subnetz ungültig", C_ACC_ORG); return; }
    if (!parseIp(edVal[7], gw)) { edTab = 2; edField = 7; toast("Gateway ungültig", C_ACC_ORG); return; }
    if (edVal[8].length() == 0) edVal[8] = edVal[7];
    if (!parseIp(edVal[8], dns)) { edTab = 2; edField = 8; toast("DNS ungültig", C_ACC_ORG); return; }
    if ((ipU32(ip) & ipU32(mask)) != (ipU32(gw) & ipU32(mask))) {
      edTab = 2; edField = 7; toast("Gateway liegt nicht im Subnetz", C_ACC_ORG); return;
    }
  }
  static String ipWarnedFor;
  if (edIpFixed && edVal[3] != wifiSsid && ipWarnedFor != edVal[3]) {
    ipWarnedFor = edVal[3];
    edTab = 2;
    edField = 5;
    toast("Feste IP aktiv – passt sie zum neuen WLAN? Dann nochmal Speichern", C_ACC_ORG, 10000);
    return;
  }

  bool netChanged = edVal[3] != wifiSsid || edVal[4] != wifiPass || edIpFixed != ipFixed ||
                    (edIpFixed && (edVal[5] != ipAddr || edVal[6] != ipMask || edVal[7] != ipGw ||
                                   edVal[8] != ipDns));
  bool hostChanged = edVal[0] != froniusHost;
  bool xChanged[MAX_XINV];
  for (int k = 0; k < MAX_XINV; k++) {
    bool wasOn = xActive(k);
    bool nowOn = edXOn && edVal[XF0 + k].length();
    xChanged[k] = wasOn != nowOn || (nowOn && edVal[XF0 + k] != xHost[k]);
  }
  if (dataMx) xSemaphoreTake(dataMx, portMAX_DELAY);
  froniusHost = edVal[0];
  xInvOn = edXOn;
  for (int k = 0; k < MAX_XINV; k++) xHost[k] = edVal[XF0 + k];
  for (int k = 0; k <= MAX_XINV; k++) invName[k] = edVal[NAMEF0 + k];
  if (dataMx) xSemaphoreGive(dataMx);
  pvMaxW = pv;
  battWh = bat;
  wifiSsid = edVal[3];
  wifiPass = edVal[4];
  ipFixed  = edIpFixed;
  ipAddr = edVal[5];
  ipMask = edVal[6];
  ipGw   = edVal[7];
  ipDns  = edVal[8];
  pollMs = edPoll;
  animOn = edAnim;
  gridChg = edGridChg;
  bkpLimW = edBkpLim;
  bkpReserve = edBkpRes;
  bkpWarn = edBkpWarn;

  prefs.begin(NVS_NS, false);
  prefs.putString("host", froniusHost);
  prefs.putBool("xinv", xInvOn);
  for (int k = 0; k < MAX_XINV; k++) prefs.putString(("xh" + String(k)).c_str(), xHost[k]);
  for (int k = 0; k <= MAX_XINV; k++) prefs.putString(("wn" + String(k)).c_str(), invName[k]);
  prefs.putUInt("pvmax", pvMaxW);
  prefs.putUInt("battwh", battWh);
  prefs.putString("ssid", wifiSsid);
  prefs.putString("wpass", wifiPass);
  prefs.putBool("ipfix", ipFixed);
  prefs.putString("ip", ipAddr);
  prefs.putString("mask", ipMask);
  prefs.putString("gw", ipGw);
  prefs.putString("dns", ipDns);
  prefs.putUInt("poll", pollMs);
  prefs.putBool("anim2", animOn);
  prefs.putBool("gridchg", gridChg);
  prefs.putUShort("bkplim", bkpLimW);
  prefs.putUChar("bkpres", bkpReserve);
  prefs.putUChar("bkpwarn", bkpWarn);
  prefs.end();
  Serial.printf("Einstellungen gespeichert: Fronius %s, WLAN %s, IP %s\n", froniusHost.c_str(),
                wifiSsid.c_str(), ipFixed ? ipAddr.c_str() : "DHCP");

  if (netChanged) {
    daySave();
    histFlush();
    showMessage("Gespeichert – Neustart ...");
    delay(1200);
    ESP.restart();
  }
  if (hostChanged) {                    // anderer Wechselrichter: Tageswerte neu beginnen
    dayS = DayStore();
    lastIntegMs = 0;
    daySave();
    storage = StorageData();             // Speicherangaben vom neuen Geraet holen
    battInfo = BattInfo();
    nextStorageFetch = 0;
    nextBattInfoFetch = 0;
  }
  bool anyX = false;
  for (int k = 0; k < MAX_XINV; k++) {
    if (!xChanged[k]) continue;         // weiterer WR neu/anders/entfernt: seinen Zaehler neu beginnen
    xinv[k] = XInvData();
    dayS.eX[k] = NAN;
    xNextFetch[k] = 0;
    anyX = true;
  }
  if (anyX) { dupWarn = false; daySave(); }

  screen = SCR_FLOW;
  if (WiFi.status() != WL_CONNECTED) connectWifi(15000);
  showMessage("Teste Verbindung zum Wechselrichter ...");
  if (pollFronius()) {
    toast("Gespeichert – Wechselrichter erreichbar", C_ACC_GRN, 5000);
  } else {
    failCount = 3;
    toast("Gespeichert – Wechselrichter NICHT erreichbar", C_ACC_ORG, 8000);
  }
  needRedraw = true;
}

static void keyInput(const String& t) {
  String& v = edVal[edField];
  if (t == "#SHIFT")      kbLayer = (kbLayer == KB_UPPER) ? KB_LOWER : KB_UPPER;
  else if (t == "#SYM")   kbLayer = KB_SYM;
  else if (t == "#ABC")   kbLayer = KB_LOWER;
  else if (t == "#BS" || t == "<-") {
    while (v.length() && ((uint8_t)v[v.length() - 1] & 0xC0) == 0x80) v.remove(v.length() - 1);
    if (v.length()) v.remove(v.length() - 1);
  }
  else if (t == "#SPACE") { if (v.length() < 63) v += ' '; }
  else {
    if (v.length() < 63) v += t;
    if (kbLayer == KB_UPPER) kbLayer = KB_LOWER;
  }
}

// Einen weiteren WR pruefen: antwortet er, was ist es, wie viele WR dahinter, Leistung
static bool testXInv(int k) {
  String h = edVal[XF0 + k];
  h.trim();
  if (!h.length()) { xTest[k] = ""; return false; }
  FlowData f;
  bool ok;
  int keep = lastHttp;
  {
    NetLock lock;
    ok = readPowerFlow(h, f, true);
  }
  int code = lastHttp;
  lastHttp = keep;
  if (ok) {
    bool snap = !isnan(f.eDay);
    String t = snap ? "Datamanager" : "GEN24";
    if (snap || f.nInv > 1) t += ", " + String(f.nInv) + " WR";
    float p = !isnan(f.pInv) ? f.pInv : (f.nInv == 0 ? 0.0f : f.pPv);
    t += ", jetzt " + powerText(isnan(p) ? NAN : fmaxf(p, 0.0f));
    if (f.hasBatt) t += " – hat Batterie!";
    xTest[k] = "ok: " + t;
  } else if (code == 404) {
    xTest[k] = "antwortet, aber keine Solar API (HTTP 404)";
  } else if (code > 0) {
    xTest[k] = "antwortet mit HTTP " + String(code);
  } else {
    xTest[k] = "NICHT erreichbar";
  }
  return ok;
}

static void testConnection() {
  String h = edVal[0];
  h.trim();
  showMessage("Prüfe Verbindung ...");
  FlowData f;
  bool ok;
  {
    NetLock lock;
    ok = readPowerFlow(h, f);
  }
  if (ok) {
    String s = "Wechselrichter erreichbar – PV " + powerText(f.pPv);
    if (f.hasBatt && !isnan(f.soc)) s += ", Batterie " + String((int)lroundf(f.soc)) + " %";
    bool ok2 = true;
    if (edXOn) {
      int n = 0, nOk = 0;
      for (int k = 0; k < MAX_XINV; k++) {
        if (!edVal[XF0 + k].length()) continue;
        n++;
        if (testXInv(k)) nOk++;
      }
      if (n) {
        ok2 = nOk == n;
        s += ", weitere WR " + String(nOk) + " von " + String(n) + " erreichbar";
      }
    }
    toast(s, ok2 ? C_ACC_GRN : C_ACC_ORG, 10000);
  } else if (lastHttp == 404) {
    toast("Gerät antwortet, aber keine Solar API (HTTP 404) – Solar API einschalten?", C_ACC_ORG, 12000);
  } else if (lastHttp > 0) {
    toast("Wechselrichter antwortet mit HTTP " + String(lastHttp), C_ACC_ORG, 8000);
  } else {
    toast("Wechselrichter nicht erreichbar – IP prüfen", C_ACC_ORG, 8000);
  }
}

static void settingsTap(int x, int y) {
  needRedraw = true;
  if (picPage) { pictureTap(x, y); return; }
  if (nightPage) { nightTap(x, y); return; }
  if (bkpPage) { bkpTap(x, y); return; }
  if (sdPage) { sdPageTap(x, y); return; }
  if (namePage >= 0) { nameTap(x, y); return; }
  if (xinvPage) { xinvTap(x, y); return; }
  if (wifiList) {
    if (hit(R_SAVE, x, y)) { wifiList = false; return; }
    for (int i = 0; i < scanN; i++) {
      if (hit(listRow(i), x, y)) {
        edVal[3] = scanSsid[i];
        if (edVal[3] != wifiSsid) edVal[4] = "";
        edField = 4;
        wifiList = false;
        return;
      }
    }
    return;
  }
  for (int i = 0; i < NTAB; i++) {
    if (hit(tabRect(i), x, y)) {
      edTab = i;
      edField = i == 0 ? 0 : (i == 1 ? 3 : 5);
      return;
    }
  }
  if (hit(R_CANCEL, x, y)) { screen = SCR_FLOW; pollNow = true; return; }
  if (hit(R_SAVE, x, y))   { saveSettings(); return; }

  if (edTab == 0 || (edTab == 2 && edIpFixed)) {
    if (edTab == 0) {
      if (hit(R_XCHK, x, y)) { edXOn = !edXOn; if (edXOn) { xinvPage = true; edField = XF0; } return; }
      if (hit(R_XBTN, x, y)) { if (edXOn) { xinvPage = true; edField = XF0; } else toast("Erst den Haken setzen", C_ACC_ORG); return; }
      for (int row = 0; row < 4; row++)
        if (FRO_FIELDS[row] >= 0 && hit(froField(row), x, y)) { edField = FRO_FIELDS[row]; return; }
      if (hit(R_TEST1, x, y)) { testConnection(); return; }
      if (hit(R_NAME1, x, y)) { namePage = 0; edField = NAMEF0; kbLayer = KB_LOWER; return; }
    }
    for (int i = 0; i < 12; i++) {
      if (hit(padKey(i), x, y)) {
        if (isPadField(edField) && (edVal[edField].length() < 15 || i == 11)) keyInput(PAD_KEYS[i]);
        return;
      }
    }
  }
  if (edTab == 1) {
    for (int i = 3; i <= 4; i++) {
      if (hasSideBtn(i) && hit(sideBtn(i), x, y)) {
        if (i == 3) scanWifi();
        else edShowPass = !edShowPass;
        return;
      }
      if (hit(fieldRect(i), x, y)) { edField = i; return; }
    }
    for (int r = 0; r < 5; r++) {
      for (int i = 0;; i++) {
        Rect k;
        String t;
        if (!kbKey(r, i, k, t)) break;
        if (hit(k, x, y)) { keyInput(t); return; }
      }
    }
  } else if (edTab == 2) {
    if (hit(R_IP_AUTO, x, y)) { edIpFixed = false; return; }
    if (hit(R_IP_FIX, x, y)) {
      if (!edIpFixed && WiFi.status() == WL_CONNECTED) {
        if (edVal[5].length() == 0) edVal[5] = WiFi.localIP().toString();
        if (edVal[6].length() == 0) edVal[6] = WiFi.subnetMask().toString();
        if (edVal[7].length() == 0) edVal[7] = WiFi.gatewayIP().toString();
        if (edVal[8].length() == 0) edVal[8] = WiFi.dnsIP().toString();
      }
      edIpFixed = true;
      edField = 5;
      return;
    }
    if (!edIpFixed) return;
    for (int i = 5; i <= 8; i++) if (hit(ipField(i), x, y)) { edField = i; return; }
  } else if (edTab == 3) {
    if (hit(optBtn(0, 0), x, y)) { setRotation(false); return; }
    if (hit(optBtn(0, 1), x, y)) { setRotation(true); return; }
    if (hit(optBtn(1, 0), x, y)) { edAnim = false; return; }
    if (hit(optBtn(1, 1), x, y)) { edAnim = true; return; }
    if (hit(optBtn(2, 0), x, y)) { edGridChg = false; return; }
    if (hit(optBtn(2, 1), x, y)) { edGridChg = true; return; }
    if (y >= optBtn(3, 0).y && y < optBtn(3, 0).y + optBtn(3, 0).h && x >= optBtn(3, 0).x &&
        x < optBtn(3, 1).x + optBtn(3, 1).w) { bkpPage = true; return; }
  } else if (edTab == 4) {
    for (int i = 0; i < 5; i++) if (hit(pollBtn(i), x, y)) { edPoll = POLL_CHOICES[i]; return; }
    if (hit(R_PIC, x, y)) { picPage = true; return; }
    if (hit(R_NIGHT, x, y)) { nightPage = true; return; }
    if (hit(R_SDPG, x, y)) { sdPage = true; return; }
    if (hit(R_UPD, x, y)) {
      if (updateVersion.length()) {
        askConfirm(A_OTA, "Update " + updateVersion + " installieren?", "Das Display startet danach neu.");
      } else {
        showMessage("Suche nach Updates ...");
        if (!checkForUpdate()) toast("Keine Update-Info: " + updateErr, C_ACC_ORG, 15000);
        else if (updateVersion.length() == 0) toast("Firmware ist aktuell", C_ACC_GRN, 4000);
        lastUpdateCheck = millis();
        updateWaitMs = UPDATE_CHECK_EVERY_MS;
      }
      return;
    }
    if (hit(R_FACT, x, y)) {
      askConfirm(A_FACTORY, "Alle Einstellungen löschen?", "WLAN und Wechselrichter müssen neu eingerichtet werden.");
      return;
    }
    if (hit(R_DAYRST, x, y)) {
      askConfirm(A_DAYRESET, "Tageswerte von heute löschen?", "Einstellungen bleiben – gezählt wird ab jetzt neu.");
      return;
    }
  }
}

// ---------------------------------------------------------------
// Seite "Wechselrichter" (Tipp auf das Symbol in der Mitte der Startseite): was man
// sich zweimal im Jahr ansieht. Links aktuelle Werte, rechts Gesamtwerte und Isolation.
// Alles aus /components/readable (nur GEN24, jede Minute) – keine eigene Abfrage.
// ---------------------------------------------------------------
static const Rect R_STRN = { R_BACK.x - 8 - 150, 5, 150, HEAD - 8 };   // Knopf "Namen"

// Belegt? Nachts fehlen evtl. die aktuellen Werte, dann zaehlt der Gesamtertrag (> 1 kWh).
static bool strUsed(int i) {
  return !isnan(battInfo.strV[i]) || !isnan(battInfo.strW[i]) || battInfo.strWh[i] > 1000.0;
}
static int strCount() { int n = 0; for (int i = 0; i < MAX_STR; i++) if (strUsed(i)) n++; return n; }
static String strLabel(int i) { return strName[i].length() ? strName[i] : "String " + String(i + 1); }

// Ganze Zahl mit Tausenderpunkt: 10317 -> "10.317"
static String tausend(double v) {
  if (isnan(v)) return "--";
  String s = String((long)lround(v));
  for (int i = (int)s.length() - 3; i > 0; i -= 3) s = s.substring(0, i) + "." + s.substring(i);
  return s;
}

static void drawInv() {
  pageHeader("Wechselrichter", C_TEXT);
  const BattInfo& b = battInfo;
  int n = strCount();
  if (n && millis() >= toastUntil) button(R_STRN, "Namen", false, C_BTN, C_TEXT, true);
  if (invName[0].length() && millis() >= toastUntil) {
    useFont(fT);
    int x = M + 6 + canvas.textWidth("Wechselrichter") + 16;
    fitFont(invName[0], R_STRN.x - 12 - x, &fS, &fXS);
    text(invName[0], x, HEAD / 2 + 2, C_DIM, ML_DATUM);
  }

  boxTitle(R_DL, "Jetzt", C_SUN);
  // Mit Namen: es geht nur um diesen einen Wechselrichter, nicht um alle
  canvas.fillSmoothRoundRect(R_DR.x, R_DR.y, R_DR.w, R_DR.h, 14, C_TILE);
  String ges = "Gesamt – " + inv1Name("Wechselrichter");
  fitFont(ges, R_DR.w - 36, &fT, &fS, &fXS);
  text(ges, R_DR.x + 18, R_DR.y + 26, C_ACC_BLUE, ML_DATUM);
  bool temps = !isnan(b.tAc) || !isnan(b.tDc) || !isnan(b.tBat) || !isnan(b.tIn);
  if (!n && !temps && isnan(b.isoOhm) && isnan(b.upH)) {
    boxNote(R_DL, R_DL.y + 104, rdDiag.code == 0     ? "Werte noch nicht gelesen – bitte kurz warten."
                                : rdDiag.code == 404 ? "Diese Werte liefert nur der GEN24."
                                                     : "Der Wechselrichter liefert diese Werte gerade nicht.");
    return;
  }

  // links: je String Leistung, darunter Spannung und Strom; dann die Temperaturen
  bool eng = n > 2;
  int y = R_DL.y + 76;
  detailStep = 48;
  if (eng) detailStep = 34;
  for (int i = 0; i < MAX_STR; i++) {
    if (!strUsed(i)) continue;
    detailPower(R_DL, y, strLabel(i), b.strW[i], C_SUN);
    useFont(eng ? fXS : fS);
    text(fmt(b.strV[i], 0) + " V  ·  " + fmt(b.strA[i], 1) + " A", R_DL.x + 18, y + (eng ? 20 : 27), C_DIM, ML_DATUM);
    y += eng ? 46 : 66;
  }
  if (n && temps) canvas.drawFastHLine(R_DL.x + 18, y - (eng ? 16 : 20), R_DL.w - 36, C_BTN);
  if (n) y += eng ? 4 : 8;
  if (!isnan(b.tAc))  y = detailRow(R_DL, y, "AC-Modul", fmt(b.tAc, 0), "°C");
  if (!isnan(b.tDc))  y = detailRow(R_DL, y, "DC-Modul", fmt(b.tDc, 0), "°C");
  if (!isnan(b.tBat)) y = detailRow(R_DL, y, "Batterie-Modul", fmt(b.tBat, 0), "°C");
  if (!isnan(b.tIn))  y = detailRow(R_DL, y, "Innenraum", fmt(b.tIn, 0), "°C");

  // rechts: Gesamtertrag je String (Gleichstromseite), Isolation, Betriebsstunden
  y = R_DR.y + 76;
  detailCompact(n + (n > 1 ? 1 : 0) + 2, y, R_DR.y + R_DR.h - 84);
  double sum = 0;                          // aus den gerundeten Werten, damit es beim Nachrechnen stimmt
  String which = "String";
  for (int i = 0; i < MAX_STR; i++) {
    if (!strUsed(i)) continue;
    y = detailRow(R_DR, y, strLabel(i), tausend(b.strWh[i] / 1000.0), "kWh", C_SUN);
    if (!isnan(b.strWh[i])) sum += round(b.strWh[i] / 1000.0);
    which += (which.length() > 6 ? " + " : " ") + String(i + 1);
  }
  if (n > 1) y = detailRow(R_DR, y, which, tausend(sum), "kWh", C_TEXT);
  if (n) canvas.drawFastHLine(R_DR.x + 18, y - detailStep / 2, R_DR.w - 36, C_BTN);
  if (b.isoOhm > 0) {
    bool mega = b.isoOhm >= 1e6f;
    y = detailRow(R_DR, y, "Isolation", fmt(b.isoOhm / (mega ? 1e6f : 1e3f), mega ? 1 : 0), mega ? "MΩ" : "kΩ");
  }
  if (!isnan(b.upH)) y = detailRow(R_DR, y, "Betriebsstunden", tausend(b.upH), "h");
  detailStep = 52;
  boxNote(R_DR, R_DR.y + R_DR.h - 28,
          rdDiag.code == 200 && !rdDiag.cut ? "Ertrag: Gleichstromseite. Werte werden jede Minute gelesen."
                                            : "Letzte Abfrage ohne Antwort – Werte evtl. veraltet.");
}

// Namen der Strings: bis zu vier Felder (2 x 2) ueber der Tastatur
static Rect strField(int i) { return { M + (i % 2) * 395 + 88, FY0 + (i / 2) * (FH + FG), 385 - 88, FH }; }

static void openStrNames() {
  edField = -1;
  for (int i = 0; i < MAX_STR; i++) {
    edVal[STRF0 + i] = strName[i];
    if (edField < 0 && strUsed(i)) edField = STRF0 + i;
  }
  if (edField < 0) { edField = 0; return; }
  kbLayer = KB_UPPER;
  screen = SCR_STRN;
}

static void drawStrNames() {
  useFont(fT);
  text("Namen der Strings", M + 6, HEAD / 2, C_TEXT, ML_DATUM);
  button(R_CANCEL, "Abbrechen", false, C_BTN, C_TEXT, true);
  button(R_SAVE, "Fertig", false, C_BTN, C_ACC_GRN, true);
  for (int i = 0; i < MAX_STR; i++) {
    if (!strUsed(i)) continue;
    Rect r = strField(i);
    bool act = edField == STRF0 + i;
    useFont(fS);
    text("String " + String(i + 1), r.x - 84, r.y + r.h / 2, act ? C_ACC_GRN : C_DIM, ML_DATUM);
    drawField(r, STRF0 + i, act);
  }
  int a = edField - STRF0;
  if (a < 0 || a >= MAX_STR) return;
  // aktuelle Leistung dazu: hilft beim Zuordnen (morgens liefert der Ost-String mehr)
  String t = "String " + String(a + 1) + " jetzt: " + powerText(battInfo.strW[a]) + "   –   höchstens " +
             String(INV_NAME_MAX) + " Zeichen (" + String(charCount(edVal[edField])) + "), leer = \"String " +
             String(a + 1) + "\"";
  fitFont(t, 800 - 2 * M - 12, &fS, &fXS);
  text(t, M + 6, FY0 + 2 * (FH + FG) + FH / 2, C_DIM, ML_DATUM);
  drawKeyboard();
}

static void strNamesTap(int x, int y) {
  needRedraw = true;
  if (hit(R_CANCEL, x, y)) { kbLayer = KB_LOWER; screen = SCR_INV; return; }
  if (hit(R_SAVE, x, y)) {
    prefs.begin(NVS_NS, false);
    for (int i = 0; i < MAX_STR; i++) {
      edVal[STRF0 + i].trim();
      strName[i] = edVal[STRF0 + i];
      prefs.putString(("sn" + String(i)).c_str(), strName[i]);
    }
    prefs.end();
    kbLayer = KB_LOWER;
    screen = SCR_INV;
    return;
  }
  for (int i = 0; i < MAX_STR; i++)
    if (strUsed(i) && hit(strField(i), x, y)) {
      edField = STRF0 + i;
      kbLayer = edVal[edField].length() ? KB_LOWER : KB_UPPER;
      return;
    }
  for (int r = 0; r < 5; r++) {
    for (int i = 0;; i++) {
      Rect k;
      String t;
      if (!kbKey(r, i, k, t)) break;
      if (!hit(k, x, y)) continue;
      bool ctrl = t == "#SHIFT" || t == "#SYM" || t == "#ABC" || t == "#BS";
      if (ctrl || charCount(edVal[edField]) < INV_NAME_MAX) keyInput(t);
      return;
    }
  }
}

// ---------------------------------------------------------------
// Seite "Neu in Version ..." (nach einem Update, spaeter ueber die Info-Seite)
// ---------------------------------------------------------------
struct NewsItem { const char* title; const char* line; };
static const NewsItem NEWS[] = {
  { "Seite Wechselrichter", "Symbol in der Mitte antippen: Strings, Temperaturen, Isolation" },
  { "Namen für die Strings", "Dort oben auf \"Namen\" tippen, zum Beispiel Ost und West" },
  { "Verlauf",              "Nach dem Jahreswechsel stimmt beim Blättern das Datum wieder" },
};
static const Rect R_NEWS   = { M, HEAD + 10, 780, 340 };
static const Rect R_NEWSOK = { 250, 410, 300, 60 };

static void drawNews() {
  useFont(fT);
  text("Neu in Version " NEWS_VERSION, M + 6, HEAD / 2, C_SUN, ML_DATUM);
  canvas.fillSmoothRoundRect(R_NEWS.x, R_NEWS.y, R_NEWS.w, R_NEWS.h, 14, C_TILE);
  const int n = sizeof(NEWS) / sizeof(NEWS[0]);
  const int step = R_NEWS.h / n;
  for (int i = 0; i < n; i++) {
    int y = R_NEWS.y + i * step + step / 2;
    if (i == 0) iconInverter(R_NEWS.x + 42, y, C_SUN);
    else canvas.fillSmoothCircle(R_NEWS.x + 42, y, 7, C_ACC_GRN);
    useFont(fT);
    text(NEWS[i].title, R_NEWS.x + 84, y - 17, C_TEXT, ML_DATUM);
    fitFont(NEWS[i].line, R_NEWS.w - 84 - 18, &fS, &fXS);
    text(NEWS[i].line, R_NEWS.x + 84, y + 16, C_DIM, ML_DATUM);
    if (i) canvas.drawFastHLine(R_NEWS.x + 18, R_NEWS.y + i * step, R_NEWS.w - 36, C_BTN);
  }
  button(R_NEWSOK, "OK", false, C_BTN_SEL, C_SEL_TXT);
}

static void newsClose() {
  if (newsPending) {
    newsPending = false;
    prefs.begin(NVS_NS, false);
    prefs.putString("news", NEWS_VERSION);
    prefs.end();
  }
  screen = SCR_FLOW;
  needRedraw = true;
}

// ---------------------------------------------------------------
// Zeichnen (ganzer Bildschirm)
// ---------------------------------------------------------------
static void draw() {
  canvas.fillScreen(C_BG);
  if (screen == SCR_FLOW) {
    drawFlowHeader();
    NetErr err = netError();
    if (err != NE_NONE) {
      for (FlowLine& l : lines) l.active = false;   // keine laufenden Punkte ueber dem Fehlerbild
      drawErrorPanel(err);
    } else if (bigView) {
      drawBigFlow();
    } else {
      drawFlow();
      drawTodayPanel();
    }
  } else if (screen == SCR_DETAIL) {
    drawDetail();
  } else if (screen == SCR_INFO) {
    drawInfo();
  } else if (screen == SCR_HIST) {
    drawHist();
  } else if (screen == SCR_NEWS) {
    drawNews();
  } else if (screen == SCR_INV) {
    drawInv();
  } else if (screen == SCR_STRN) {
    drawStrNames();
  } else {
    drawSettings();
  }
  drawDialog();
  // Grundbild fuer die laufenden Punkte merken (ohne Punkte)
  baseValid = false;
  if (screen == SCR_FLOW && confirmAct == A_NONE && base.getBuffer()) {
    memcpy(base.getBuffer(), canvas.getBuffer(), disp::W * disp::H * 2);
    baseValid = true;
    for (FlowLine& l : lines) if (l.active && animOn) drawDotsOn(l);
  }
  if (screen == SCR_FLOW && confirmAct == A_NONE && !animOn) {
    for (FlowLine& l : lines) if (l.active) drawArrowsOn(l);
  }
  pushAll();
  needRedraw = false;
}

// Ein Animationsbild: nur die Bereiche der aktiven Leitungen erneuern
static void animFrame(float dtS) {
  if (!baseValid) return;
  uint16_t* cb = (uint16_t*)canvas.getBuffer();
  const uint16_t* bb = (const uint16_t*)base.getBuffer();
  for (FlowLine& l : lines) {
    if (!l.active) continue;
    l.phase = fmodf(l.phase + dtS * l.speed / DOTS, 1.0f);   // ein Punktabstand = 1/DOTS
    Rect r = lineBox(l);
    if (r.x < 0) { r.w += r.x; r.x = 0; }
    if (r.y < 0) { r.h += r.y; r.y = 0; }
    if (r.x + r.w > disp::W) r.w = disp::W - r.x;
    if (r.y + r.h > disp::H) r.h = disp::H - r.y;
    for (int row = r.y; row < r.y + r.h; row++)
      memcpy(cb + row * disp::W + r.x, bb + row * disp::W + r.x, r.w * 2);
    drawDotsOn(l);
    pushRegion(r);
  }
}

// ---------------------------------------------------------------
// Bestaetigte Aktionen
// ---------------------------------------------------------------
static void runAction(Action a) {
  switch (a) {
    case A_OTA: doOta(); break;
    case A_FACTORY:
      histFlush();                      // Verlauf auf der Karte bleibt erhalten
      prefs.begin(NVS_NS, false);
      prefs.clear();
      prefs.end();
      showMessage("Werkseinstellungen – Neustart ...");
      delay(1200);
      ESP.restart();
      break;
    case A_DAYRESET:                    // nur die Tageswerte, Einstellungen bleiben
      dayS = DayStore();                 // naechste Abfrage beginnt den Tag ab jetzt neu
      lastIntegMs = 0;
      daySave();
      today = Today();
      toast("Tageswerte gelöscht – Zählung ab jetzt", C_ACC_GRN, 6000);
      break;
    case A_SDFORMAT: sdFormatAction(); break;
    default: break;
  }
}

// ---------------------------------------------------------------
// Beruehrung
// ---------------------------------------------------------------
static int nodeAt(int x, int y) {
  if (bigView) {
    for (int i = 0; i < 4; i++) if (hit(bigTile(i), x, y)) return i;
    return -1;
  }
  for (int i = 0; i < 4; i++) {
    int dx = x - NODE_X[i], dy = y - NODE_Y[i];
    if (dx * dx + dy * dy <= (R_OUT + 16) * (R_OUT + 16)) return i;
  }
  return -1;
}

static void onTap(int x, int y) {
  Serial.printf("Touch %d/%d\n", x, y);
  if (confirmAct != A_NONE) {
    if (hit(R_YES, x, y)) {
      Action a = confirmAct;
      confirmAct = A_NONE;
      draw();
      runAction(a);
    } else if (hit(R_NO, x, y)) {
      confirmAct = A_NONE;
    }
    needRedraw = true;
    return;
  }
  switch (screen) {
    case SCR_SETTINGS: settingsTap(x, y); return;
    case SCR_HIST:     histTap(x, y); return;
    case SCR_NEWS:     newsClose(); return;
    case SCR_STRN:     strNamesTap(x, y); return;
    case SCR_INV:                 // Knopf "Namen", sonst zurueck zum Energiefluss
      if (strCount() && hit(R_STRN, x, y)) openStrNames();
      else screen = SCR_FLOW;
      needRedraw = true;
      return;
    case SCR_DETAIL:              // Tipp irgendwohin: zurueck zum Energiefluss
    case SCR_INFO:
      screen = (screen == SCR_INFO && updateVersion.length() == 0 && hit(R_DL, x, y)) ? SCR_NEWS : SCR_FLOW;
      needRedraw = true;
      return;
    default: break;
  }
  if (hit(R_GEAR, x, y)) { openSettings(netError() == NE_WIFI ? 1 : 0); return; }
  if (hit(R_INFO, x, y)) { screen = SCR_INFO; needRedraw = true; return; }
  if (sdOk && hit(R_HIST, x, y)) { openHist(); return; }
  if (hit(R_EYE, x, y)) {              // Ansicht umschalten, bleibt auch nach einem Neustart so
    bigView = !bigView;
    prefs.begin(NVS_NS, false);
    prefs.putBool("bigview", bigView);
    prefs.end();
    needRedraw = true;
    return;
  }
  if (netError() != NE_NONE) return;   // Fehlerbild: nichts weiter bedienbar
  int n = nodeAt(x, y);
  if (n >= 0) {
    detailSel = n;
    screen = SCR_DETAIL;
  } else if (!bigView && (x - CX) * (x - CX) + (y - CY) * (y - CY) <= (R_CENTER + 12) * (R_CENTER + 12)) {
    screen = SCR_INV;                  // Wechselrichter-Symbol in der Mitte
  } else if (!bigView && hit(R_TODAY, x, y)) {
    detailSel = N_LOAD;
    screen = SCR_DETAIL;
  }
  needRedraw = true;
}

static void handleTouch() {
  static bool wasDown = false;
  static uint32_t downSince = 0;
  static int32_t downX = 0, downY = 0, lastX = 0, lastY = 0;
  static bool longDone = false;
  static bool pendingTap = false;   // Startseite: Tipp erst beim Loslassen (Kopfzeile lange halten)
  int32_t tx, ty;
  bool down = disp::getTouch(&tx, &ty);
  if (down) { lastX = tx; lastY = ty; }

  // Kopfzeile der Startseite 2 s gedrueckt halten -> Einstellungen
  if (down && wasDown && !longDone && screen == SCR_FLOW && confirmAct == A_NONE && !dimmed &&
      downY < HEAD && abs((int)(lastX - downX)) < 40 && millis() - downSince > 2000) {
    longDone = true;
    pendingTap = false;
    lastTouchMs = millis();
    openSettings(0);
  }

  if (down && !wasDown) {
    downSince = millis();
    downX = tx;
    downY = ty;
    longDone = false;
    pendingTap = false;
    lastTouchMs = millis();
    if (dimmed) {
      dimmed = false;
      appliedDuty = -1;
    } else if (screen == SCR_FLOW && confirmAct == A_NONE) {
      pendingTap = true;
    } else {
      onTap(tx, ty);
    }
  }

  if (!down && wasDown && pendingTap) {
    pendingTap = false;
    lastTouchMs = millis();
    int dx = (int)(lastX - downX), dy = (int)(lastY - downY);
    if (abs(dx) < 40 && abs(dy) < 40) onTap(downX, downY);
  }
  wasDown = down;
}

// ---------------------------------------------------------------
// WLAN
// ---------------------------------------------------------------
static bool connectWifi(uint32_t timeoutMs) {
  if (wifiSsid.length() == 0) return false;
  WiFi.disconnect();
  delay(100);
  if (ipFixed) {
    IPAddress ip, mask, gw, dns;
    if (parseIp(ipAddr, ip) && parseIp(ipMask, mask) && parseIp(ipGw, gw)) {
      if (!parseIp(ipDns, dns)) dns = gw;
      WiFi.config(ip, gw, mask, dns);
    }
  }
  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) delay(250);
  Serial.printf("WLAN: %s  IP: %s\n", WiFi.status() == WL_CONNECTED ? "verbunden" : "FEHLER",
                WiFi.localIP().toString().c_str());
  return WiFi.status() == WL_CONNECTED;
}

// ---------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("Display für Fronius " FW_VERSION " (" BOARD_NAME ") startet");

  loadSettings();
  dayLoad();
  Serial.printf("Fronius: %s  Abfrage: %u ms  PV %u W  Batterie %u Wh\n", froniusHost.c_str(), (unsigned)pollMs,
                (unsigned)pvMaxW, (unsigned)battWh);

  disp::backlightBegin();
  disp::setBrightness(0);
  disp::setGamma(CONTRAST_GAMMA[contrastLvl]);
  disp::setRotate180(rot180);
  if (!disp::begin()) Serial.println("Display konnte nicht gestartet werden");
  disp::touchBegin();
  canvas.setPsram(true);
  canvas.setColorDepth(16);
  if (!canvas.createSprite(disp::W, disp::H)) Serial.println("Zwischenbild konnte nicht angelegt werden (PSRAM?)");
  base.setPsram(true);
  base.setColorDepth(16);
  if (!base.createSprite(disp::W, disp::H)) Serial.println("Grundbild konnte nicht angelegt werden – ohne Animation");
  disp::setBrightness(brightDuty(brightPct));

  fXS.begin(FONT_XS, sizeof(FONT_XS));
  fS.begin(FONT_S, sizeof(FONT_S));
  fT.begin(FONT_T, sizeof(FONT_T));
  fB.begin(FONT_B, sizeof(FONT_B));
  fM.begin(FONT_M, sizeof(FONT_M));
  fL.begin(FONT_L, sizeof(FONT_L));
  fXL.begin(FONT_XL, sizeof(FONT_XL));

  splash("Starte ...");
  sdMount();                        // Verlauf (nach dayLoad: braucht den gespeicherten Tag)

  splash(wifiSsid.length() ? "Verbinde mit WLAN " + wifiSsid + " ..." : String("Erste Einrichtung ..."));
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  connectWifi(20000);
  // Uhrzeit fuer Kopfzeile und Tageswechsel; Router zuerst, dann oeffentliche Server.
  // SNTP merkt sich nur den Zeiger auf den Namen – daher ein dauerhafter Puffer.
  static char ntpGw[16];
  strlcpy(ntpGw, WiFi.status() == WL_CONNECTED ? WiFi.gatewayIP().toString().c_str() : "pool.ntp.org",
          sizeof(ntpGw));
  configTzTime(TIMEZONE, ntpGw, "pool.ntp.org", "time.google.com");

  // Abfrage-Task auf Kern 0 (loop() laeuft auf Kern 1)
  netMx = xSemaphoreCreateMutex();
  dataMx = xSemaphoreCreateMutex();
  pollNow = true;
  xTaskCreatePinnedToCore(pollTask, "poll", 12288, nullptr, 1, nullptr, 0);

  // Startbildschirm mindestens 5 s zeigen (bei schnellem WLAN sonst kaum lesbar)
  if (WiFi.status() == WL_CONNECTED) splash("WLAN verbunden – " + WiFi.localIP().toString());
  while (millis() - splashSince < 5000) delay(20);   // Startbildschirm mindestens 5 s (Nutzer 13.12.)

  lastTouchMs = millis();
  lastPoll = millis();
  if (wifiSsid.length() == 0) {      // noch nie eingerichtet
    openSettings(1);
    return;
  }
  if (WiFi.status() != WL_CONNECTED) {
    // Eingerichtet, aber (noch) kein Netz – z. B. Router nach Stromausfall langsamer.
    // Nicht in den Einstellungen haengen bleiben: Fehlerbild zeigen und weiter verbinden.
    wifiLostSince = millis() - WIFI_GRACE_MS;   // Symbol sofort zeigen
    needRedraw = true;
    return;
  }
  if (froniusHost.length() == 0) {
    openSettings(0);
    return;
  }
  splash("Lese Wechselrichter " + froniusHost + " ...");
  if (newsPending) screen = SCR_NEWS;
  else if (fwUpdatedFrom.length())
    toast("Firmware aktualisiert: " + fwUpdatedFrom + " > " FW_VERSION, C_ACC_GRN, 15000);
}

void loop() {
  handleTouch();

  // Abfrage laeuft im Hintergrund; hier nur die Ergebnisse uebernehmen.
  // In den Einstellungen pausiert sie (WLAN-Suche, Tests).
  pollPaused = (screen == SCR_SETTINGS);
  if (pendingNew) {
    xSemaphoreTake(dataMx, portMAX_DELAY);
    PollResult r = pending;
    pendingNew = false;
    xSemaphoreGive(dataMx);
    applyPoll(r);
  }

  // Kopfzeile (Uhrzeit, WLAN) regelmaessig auffrischen
  static uint32_t lastHdr = 0;
  if ((screen == SCR_FLOW || screen == SCR_INFO) && millis() - lastHdr > 15000) {
    lastHdr = millis();
    needRedraw = true;
  }

  // Update-Pruefung einmal am Tag, nur auf der Startseite
  if (screen == SCR_FLOW && millis() - lastUpdateCheck >= updateWaitMs) {
    lastUpdateCheck = millis();
    updateWaitMs = checkForUpdate() ? UPDATE_CHECK_EVERY_MS : UPDATE_RETRY_MS;
  }

  static bool toastShown = false;
  if (millis() < toastUntil) toastShown = true;
  else if (toastShown) { toastShown = false; needRedraw = true; }

  // Stoerung beginnt oder endet: sofort neu zeichnen
  static NetErr shownErr = NE_NONE;
  NetErr err = netError();
  if (err != shownErr) {
    shownErr = err;
    needRedraw = true;
  }

  // WLAN weg: selbst neu verbinden (nicht waehrend der Einstellungen – dort laeuft ggf. die Netzsuche).
  // Nach der Rueckkehr sofort abfragen.
  bool wifiOk = WiFi.status() == WL_CONNECTED;
  static bool wifiWasOk = true;
  if (wifiOk && !wifiWasOk) { failCount = 0; pollNow = true; }
  wifiWasOk = wifiOk;
  static uint32_t lastWifiTry = 0;
  if (!wifiOk && wifiSsid.length() && screen != SCR_SETTINGS && millis() - lastWifiTry >= WIFI_RETRY_MS) {
    lastWifiTry = millis();
    Serial.println("WLAN getrennt – neuer Verbindungsversuch");
    NetLock lock;                                     // nicht mitten in eine Abfrage hinein
    WiFi.disconnect();
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());  // kehrt sofort zurueck
  }

  // Detail- und Einstellungsseiten schliessen sich selbst
  bool unfertig = froniusHost.length() == 0 || wifiSsid.length() == 0;
  uint32_t pageTo = screen == SCR_HIST ? 3 * PAGE_TIMEOUT_MS : screen == SCR_NEWS ? 5 * PAGE_TIMEOUT_MS : PAGE_TIMEOUT_MS;   // Verlauf: 3 min zum Blaettern
  if (screen != SCR_FLOW && !(screen == SCR_SETTINGS && unfertig) && millis() - lastTouchMs > pageTo) {
    screen = SCR_FLOW;
    confirmAct = A_NONE;
    wifiList = false;
    picPage = false;
    nightPage = false;
    bkpPage = false;
    sdPage = false;
    needRedraw = true;
  }

  // Ruhezustand nach 5 min ohne Beruehrung: abdimmen oder ganz dunkel.
  // Bei "Schwarz" leuchtet das Display gedimmt auf, solange eine Stoerung besteht –
  // so sieht man das durchgestrichene Symbol auch im Ruhezustand.
  if (!dimmed && millis() - lastTouchMs > DIM_AFTER_MS) dimmed = true;
  int duty = wantedDuty();
  if (duty != appliedDuty) {
    appliedDuty = duty;
    disp::setBrightness((uint8_t)duty);
  }

  // SD-Karte war da, ist nach einem Fehler abgemeldet: nach 1 min, dann alle 10 min neu versuchen
  if (!sdOk && sdEverOk && screen == SCR_FLOW && (int32_t)(millis() - sdNextTry) >= 0) {
    sdNextTry = millis() + 600000;
    if (sdMount()) needRedraw = true;
  }

  if (needRedraw) draw();

  // laufende Punkte
  static uint32_t lastFrame = 0;
  uint32_t now = millis();
  if (animOn && screen == SCR_FLOW && confirmAct == A_NONE && now - lastFrame >= ANIM_FRAME_MS) {
    float dt = lastFrame ? (now - lastFrame) / 1000.0f : 0;
    if (dt > 0.2f) dt = 0.2f;
    lastFrame = now;
    animFrame(dt);
  }
  delay(5);
}
