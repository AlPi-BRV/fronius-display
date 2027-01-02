// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2026 AlPi-BRV – https://github.com/AlPi-BRV/fronius-display
#pragma once
// ---------------------------------------------------------------
// Verlauf auf SD-Karte (ab 0.3.0)
// Wird in main.cpp eingebunden (gleiche Uebersetzungseinheit, nutzt deren Daten und Zeichenfunktionen).
//
// Dateien – reiner Text, ';' getrennt, Dezimalkomma (direkt in Excel / LibreOffice lesbar):
//   /verlauf/tage.csv          ein Satz je Tag (Tageswerte in kWh), wird um Mitternacht ergaenzt
//   /verlauf/heute.csv         der laufende Tag, alle 5 min ueberschrieben (uebersteht Stromausfall)
//   /verlauf/JJJJ/MM/TT.csv    Minutenwerte des Tages (Mittel je Minute, W bzw. %)
// Testdaten (Einstellungen > System > SD-Karte) liegen getrennt unter /verlauf-test/ und
// werden mit denselben Schreibfunktionen angelegt – zum Pruefen von Monats- und Jahreswechsel.
//
// SD-Karte am CrowPanel 5" und 7" (V3.0): SPI, CS 10, MOSI 11, CLK 12, MISO 13.
// Empfohlen: microSDHC bis 32 GB, FAT32.
// ---------------------------------------------------------------
#include <SD.h>
#include <SPI.h>

static const int SD_PIN_CS = 10, SD_PIN_MOSI = 11, SD_PIN_SCK = 12, SD_PIN_MISO = 13;
static const char* const HIST_DIR = "/verlauf";
static const char* const HIST_TEST_DIR = "/verlauf-test";
static bool     histTest = false;          // Anzeige zeigt die Testdaten (nur bis zum Neustart)
static bool     sdEverOk = false;          // Karte war seit dem Start schon einmal da
static uint32_t sdNextTry = 0;
static const char* histBase(bool test) { return test ? HIST_TEST_DIR : HIST_DIR; }

// ---------------------------------------------------------------
// Datum (JJJJMMTT) <-> fortlaufende Tage (seit 01.01.1970)
// ---------------------------------------------------------------
static uint32_t ymd(int y, int m, int d) { return (uint32_t)y * 10000UL + m * 100UL + d; }
static int32_t dateToDays(uint32_t v) {
  int y = v / 10000, m = v / 100 % 100, d = v % 100;
  y -= m <= 2;
  int era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int32_t)doe - 719468;
}
static uint32_t daysToDate(int32_t z) {
  z += 719468;
  int era = (z >= 0 ? z : z - 146096) / 146097;
  unsigned doe = (unsigned)(z - era * 146097);
  unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int y = (int)yoe + era * 400;
  unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  unsigned mp = (5 * doy + 2) / 153;
  unsigned d = doy - (153 * mp + 2) / 5 + 1;
  unsigned m = mp < 10 ? mp + 3 : mp - 9;
  y += m <= 2;
  return ymd(y, m, d);
}
static int weekdayMo0(int32_t days) { return (int)(((days % 7) + 7 + 3) % 7); }   // 0 = Montag
static int daysInMonth(int y, int m) {
  static const uint8_t n[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
  return (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) ? 29 : n[m - 1];
}
static int isoWeek(uint32_t v) {
  int32_t dd = dateToDays(v);
  int32_t thu = dd - weekdayMo0(dd) + 3;               // Donnerstag derselben Woche
  int y = daysToDate(thu) / 10000;
  return (thu - dateToDays(ymd(y, 1, 1))) / 7 + 1;
}
static String dateText(uint32_t v, bool year = true) {
  char b[16];
  if (year) snprintf(b, sizeof(b), "%02u.%02u.%04u", (unsigned)(v % 100), (unsigned)(v / 100 % 100), (unsigned)(v / 10000));
  else snprintf(b, sizeof(b), "%02u.%02u.", (unsigned)(v % 100), (unsigned)(v / 100 % 100));
  return String(b);
}
static const char* const WD_SHORT[7] = { "Mo", "Di", "Mi", "Do", "Fr", "Sa", "So" };
static const char* const MON_SHORT[12] = { "Jan", "Feb", "Mär", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt", "Nov", "Dez" };
static const char* const MON_LONG[12] = { "Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August",
                                          "September", "Oktober", "November", "Dezember" };

// ---------------------------------------------------------------
// SD-Karte einbinden
// ---------------------------------------------------------------
static uint32_t histLastDay[2] = { 0, 0 };   // letzter Tag in tage.csv (echt / Test)
static void histAfterMount();

// Takt: normal 16 MHz. Manche Karten machen dabei Aussetzer – nach einem Fehler geht es langsamer weiter
// (bis zum Neustart oder "Neu einbinden").
static const uint32_t SD_HZ[] = { 16000000, 8000000, 4000000 };
static const uint8_t  SD_HZ_LAST = 2;
static uint8_t  sdHz = 0;            // Stufe in SD_HZ
static uint32_t sdErrCount = 0;      // Kartenfehler seit dem Start

static bool sdBegin() {
  SPI.begin(SD_PIN_SCK, SD_PIN_MISO, SD_PIN_MOSI, SD_PIN_CS);
  if (SD.begin(SD_PIN_CS, SPI, SD_HZ[sdHz]) && SD.cardType() != CARD_NONE) return true;
  SD.end();
  return false;
}

// allSpeeds: auch langsamer probieren (von Hand) – beim Start nicht, sonst dauert er ohne Karte laenger
static bool sdMount(bool allSpeeds = false) {
  if (allSpeeds) sdHz = 0;
  bool ok = sdBegin();
  while (!ok && allSpeeds && sdHz < SD_HZ_LAST) { sdHz++; ok = sdBegin(); }
  if (!ok) {
    if (allSpeeds) sdHz = 0;
    sdOk = false;
    Serial.println("SD-Karte: keine gefunden");
    return false;
  }
  sdOk = true;
  sdEverOk = true;
  Serial.printf("SD-Karte: %llu MB, belegt %llu MB\n", SD.totalBytes() >> 20, SD.usedBytes() >> 20);
  histAfterMount();
  return true;
}

// Schreib-/Lesefehler: Karte abmelden, spaeter neu versuchen (z. B. kurz herausgezogen)
static bool sdFail(const char* what) {
  Serial.printf("SD-Karte: Fehler bei %s – abgemeldet\n", what);
  SD.end();
  sdOk = false;
  sdNextTry = millis() + 60000;
  needRedraw = true;
  return false;
}

// Zugriff mit Geduld: nach einem Fehler die Karte sofort neu einbinden (eine Stufe langsamer) und noch
// zweimal versuchen; erst dann abmelden. fn(versuch) muss alle Dateien geschlossen haben, wenn es zurueckkehrt.
template <typename F>
static bool sdTry(const char* what, F fn) {
  if (fn(0)) return true;
  sdErrCount++;
  for (int i = 1; i <= 2; i++) {
    if (sdHz < SD_HZ_LAST) sdHz++;
    Serial.printf("SD-Karte: Fehler bei %s – neuer Versuch mit %lu MHz\n", what, (unsigned long)(SD_HZ[sdHz] / 1000000));
    SD.end();
    delay(20);
    if (sdBegin() && fn(i)) return true;
  }
  return sdFail(what);
}

// Datei schliessen und pruefen, ob wirklich alles angekommen ist
static bool sdCloseCheck(File& f, const String& fn, size_t expect) {
  f.close();
  File c = SD.open(fn);
  if (!c) return false;
  bool ok = c.size() >= expect;
  c.close();
  return ok;
}

// Zum Anhaengen oeffnen. Nach einem abgebrochenen Schreiben (repair) zuerst die halbe Zeile abschliessen.
static File sdOpenAppend(const String& fn, const char* head, bool repair, size_t& len) {
  bool torn = false;
  len = 0;
  if (SD.exists(fn)) {
    File c = SD.open(fn);
    if (!c) return File();
    len = c.size();
    if (repair && len > 0 && c.seek(len - 1)) torn = c.read() != '\n';
    c.close();
  }
  File f = SD.open(fn, FILE_APPEND);
  if (!f) return f;
  if (len == 0) len += f.println(head);
  else if (torn) len += f.println();
  return f;
}

static bool sdMkdirs(const String& dir) {             // "/verlauf/2026/12" Stufe fuer Stufe
  int p = 1;
  while (true) {
    int s = dir.indexOf('/', p);
    String sub = s < 0 ? dir : dir.substring(0, s);
    if (!SD.exists(sub) && !SD.mkdir(sub)) return false;
    if (s < 0) return true;
    p = s + 1;
  }
}

// Ordner samt Inhalt loeschen. Erst Namen sammeln, dann loeschen (nicht waehrend des Durchlaufens).
static bool sdRemoveTree(const String& path, int depth = 0) {
  File d = SD.open(path);
  if (!d) return true;
  if (!d.isDirectory()) { d.close(); return SD.remove(path); }
  d.close();
  if (depth > 6) return false;
  for (int pass = 0; pass < 100; pass++) {
    String name[32];
    bool dir[32];
    int n = 0;
    File dd = SD.open(path);
    if (!dd) return false;
    while (n < 32) {
      File e = dd.openNextFile();
      if (!e) break;
      name[n] = e.path();
      dir[n] = e.isDirectory();
      e.close();
      n++;
    }
    dd.close();
    if (n == 0) break;
    for (int i = 0; i < n; i++) {
      if (dir[i]) sdRemoveTree(name[i], depth + 1);
      else SD.remove(name[i]);
      delay(1);
    }
  }
  return SD.rmdir(path);
}

static String gbText(uint64_t bytes) {
  float gb = bytes / 1073741824.0f;
  return gb >= 10 ? fmt(gb, 0) + " GB" : fmt(gb, 1) + " GB";
}
static String sdInfoText() {
  if (!sdOk) return sdEverOk ? "Fehler – neu einbinden" : "keine";
  return gbText(SD.totalBytes() - SD.usedBytes()) + " frei";
}

// Zeile lesen (ohne \r\n); false am Dateiende ohne Inhalt
static bool readLine(File& f, char* buf, int cap) {
  int n = 0;
  bool any = false;
  while (f.available()) {
    int c = f.read();
    any = true;
    if (c == '\n') break;
    if (c == '\r') continue;
    if (n < cap - 1) buf[n++] = (char)c;
  }
  buf[n] = 0;
  return any;
}

// ---------------------------------------------------------------
// Tageswerte (tage.csv / heute.csv)
// ---------------------------------------------------------------
// Felder: 0 PV, 1 Verbrauch, 2 Netzbezug, 3 Einspeisung, 4 Batterie geladen, 5 Batterie entladen, 6 Netz->Batterie
static const int HV_N = 7;
struct DayRec {
  uint32_t day = 0;
  uint16_t startMin = 0;          // ab dieser Minute gezaehlt (Display erst im Laufe des Tages gestartet)
  float    v[HV_N] = { NAN, NAN, NAN, NAN, NAN, NAN, NAN };   // Wh
  int8_t   socMin = -1, socMax = -1;   // Ladestand min/max des Tages in %, -1 = unbekannt (ab 0.3.0 gespeichert,
                                       // Anzeige ab 1.0.0; aeltere Zeilen ohne diese Spalten bleiben lesbar)
};
static DayRec histCur;            // laufender Tag
static DayRec histPend;           // abgeschlossener Tag, der noch nicht auf der Karte steht (Kartenfehler)

static const char* const DAYS_HEAD =
    "Datum;ab;PV kWh;Verbrauch kWh;Netzbezug kWh;Einspeisung kWh;Batterie geladen kWh;Batterie entladen kWh;"
    "Netz in Batterie kWh;Ladestand min %;Ladestand max %";
static const char* const MIN_HEAD = "Zeit;PV W;Verbrauch W;Netz W (+ Bezug);Batterie W (+ entladen);Ladestand %";

static String csvKwh(float wh) {
  if (isnan(wh)) return "";
  char b[20];
  snprintf(b, sizeof(b), "%.3f", wh / 1000.0f);
  for (char* p = b; *p; ++p) if (*p == '.') *p = ',';
  return String(b);
}
static float csvNum(const char* s) {
  while (*s == ' ') s++;
  if (!*s) return NAN;
  char b[24];
  strlcpy(b, s, sizeof(b));
  for (char* p = b; *p; ++p) if (*p == ',') *p = '.';
  char* e = nullptr;
  float v = strtof(b, &e);
  return e == b ? NAN : v;
}

static String dayLine(const DayRec& r) {
  char b[24];
  snprintf(b, sizeof(b), "%04u-%02u-%02u;%02u:%02u", (unsigned)(r.day / 10000), (unsigned)(r.day / 100 % 100),
           (unsigned)(r.day % 100), (unsigned)(r.startMin / 60), (unsigned)(r.startMin % 60));
  String s = b;
  for (int i = 0; i < HV_N; i++) s += ";" + csvKwh(r.v[i]);
  s += ";";
  if (r.socMin >= 0) s += String((int)r.socMin);
  s += ";";
  if (r.socMax >= 0) s += String((int)r.socMax);
  return s;
}

static bool parseDayLine(char* line, DayRec& r) {
  char* f[2 + HV_N + 2];
  int n = 0;
  f[n++] = line;
  for (char* p = line; *p && n < 2 + HV_N + 2; ++p)
    if (*p == ';') { *p = 0; f[n++] = p + 1; }
  if (n < 3) return false;
  int y, m, d, hh = 0, mm = 0;
  if (sscanf(f[0], "%d-%d-%d", &y, &m, &d) != 3 || y < 2000 || m < 1 || m > 12 || d < 1 || d > 31) return false;
  sscanf(f[1], "%d:%d", &hh, &mm);
  r = DayRec();
  r.day = ymd(y, m, d);
  r.startMin = (uint16_t)constrain(hh * 60 + mm, 0, 1439);
  for (int i = 0; i < HV_N && 2 + i < n; i++) {
    float k = csvNum(f[2 + i]);
    r.v[i] = isnan(k) ? NAN : k * 1000.0f;
  }
  for (int i = 0; i < 2 && 2 + HV_N + i < n; i++) {          // Ladestand min/max (fehlt in Zeilen vor 13.12.2026)
    float k = csvNum(f[2 + HV_N + i]);
    int8_t v = isnan(k) ? -1 : (int8_t)constrain((int)lroundf(k), 0, 100);
    if (i == 0) r.socMin = v; else r.socMax = v;
  }
  return true;
}

// tage.csv aus 0.3.0-Tests vor dem 13.12.2026: Kopfzeile ohne "Ladestand min/max" einmalig ersetzen
// (Datei klein, ca. 100 Byte je Tag; alte Zeilen bleiben unveraendert, ihre Ladestand-Felder sind leer)
static void histUpgradeHead(bool test) {
  String fn = String(histBase(test)) + "/tage.csv";
  File f = SD.open(fn);
  if (!f) return;
  char line[200];
  bool old = readLine(f, line, sizeof(line)) && strncmp(line, "Datum;", 6) == 0 && !strstr(line, "Ladestand");
  if (!old) { f.close(); return; }
  String tmp = fn + ".neu";
  SD.remove(tmp);
  File o = SD.open(tmp, FILE_WRITE);
  if (!o) { f.close(); return; }
  o.println(DAYS_HEAD);
  while (readLine(f, line, sizeof(line))) o.println(line);
  f.close();
  o.close();
  if (SD.remove(fn) && SD.rename(tmp, fn)) Serial.printf("Verlauf: Kopfzeile tage.csv ergaenzt%s\n", test ? " (Test)" : "");
}

// letzter Tag einer tage.csv (nur das Ende der Datei lesen)
static uint32_t histScanLast(bool test) {
  File f = SD.open(String(histBase(test)) + "/tage.csv");
  if (!f) return 0;
  size_t sz = f.size();
  if (sz > 400) f.seek(sz - 400);
  char line[160];
  uint32_t last = 0;
  while (readLine(f, line, sizeof(line))) {
    DayRec r;
    if (parseDayLine(line, r) && r.day > last) last = r.day;
  }
  f.close();
  return last;
}

static bool histAppendDay(bool test, const DayRec& r) {
  if (!sdOk || r.day == 0) return false;
  if (r.day <= histLastDay[test]) return true;          // schon drin (oder aelter)
  String fn = String(histBase(test)) + "/tage.csv";
  if (!sdTry("tage.csv", [&](int again) {
        if (!sdMkdirs(histBase(test))) return false;
        size_t len;
        File f = sdOpenAppend(fn, DAYS_HEAD, again > 0, len);
        if (!f) return false;
        String l = dayLine(r);
        f.println(l);
        return sdCloseCheck(f, fn, len + l.length() + 2);
      })) return false;
  histLastDay[test] = r.day;
  Serial.printf("Verlauf: Tag %lu gespeichert%s\n", (unsigned long)r.day, test ? " (Test)" : "");
  return true;
}

static void histWriteCur() {
  if (!sdOk || histCur.day == 0) return;
  String fn = String(HIST_DIR) + "/heute.csv";
  sdTry("heute.csv", [&](int) {
    if (!sdMkdirs(HIST_DIR)) return false;
    File f = SD.open(fn, FILE_WRITE);
    if (!f) return false;
    String l = dayLine(histCur);
    f.println(DAYS_HEAD);
    f.println(l);
    return sdCloseCheck(f, fn, strlen(DAYS_HEAD) + l.length() + 4);
  });
}

// Tageswerte von "Heute" uebernehmen
static void histUpdateCur() {
  if (!today.valid || dayS.day == 0) return;
  if (histCur.day && histCur.day != dayS.day) {            // gemerkter alter Tag (z. B. aus heute.csv)
    if (histCur.day < dayS.day && !histAppendDay(false, histCur)) histPend = histCur;
    histCur = DayRec();
  }
  histCur.day = dayS.day;
  histCur.startMin = dayS.startMin;
  histCur.v[0] = today.pv;
  histCur.v[1] = today.load;
  histCur.v[2] = today.imp;
  histCur.v[3] = today.exp;
  histCur.v[4] = flow.hasBatt ? today.battIn : NAN;
  histCur.v[5] = flow.hasBatt ? today.battOut : NAN;
  histCur.v[6] = gridChg ? today.gridBatt : NAN;
}

// ---------------------------------------------------------------
// Minutenwerte
// ---------------------------------------------------------------
struct MinRec {
  uint32_t day;
  uint16_t min;
  int32_t  pv, load, grid, batt;   // W
  int8_t   soc;                    // %, -1 = keine Batterie
};
static const int HIST_BUF = 60;       // geschrieben wird alle 5 min; bei Kartenfehlern bleibt bis zu 1 Stunde erhalten
static MinRec   histBuf[HIST_BUF];
static int      histBufN = 0;
static uint32_t histAccDay = 0;
static int      histAccMin = -1;
static double   accPv = 0, accLoad = 0, accGrid = 0, accBatt = 0, accSoc = 0;
static int      accN = 0, accSocN = 0;
static uint32_t histLastFlush = 0;
static uint32_t histLastWrite = 0;     // Uhrzeit (Minute des Tages + 1) des letzten Schreibens, 0 = noch nie

static String dayFile(bool test, uint32_t day) {
  char b[40];
  snprintf(b, sizeof(b), "%s/%04u/%02u/%02u.csv", histBase(test), (unsigned)(day / 10000), (unsigned)(day / 100 % 100),
           (unsigned)(day % 100));
  return String(b);
}

// Rueckgabe: Anzahl der sicher geschriebenen Saetze (n = alles)
static int histWriteMinutes(bool test, const MinRec* r, int n) {
  int i = 0;
  while (i < n) {
    uint32_t day = r[i].day;
    String fn = dayFile(test, day);
    int e = i;
    while (e < n && r[e].day == day) e++;
    if (!sdTry("Minutendatei", [&](int again) {
          if (!sdMkdirs(fn.substring(0, fn.lastIndexOf('/')))) return false;
          size_t len;
          File f = sdOpenAppend(fn, MIN_HEAD, again > 0, len);
          if (!f) return false;
          for (int j = i; j < e; j++) {
            char b[72];
            int k = snprintf(b, sizeof(b), "%02u:%02u;%ld;%ld;%ld;%ld;", (unsigned)(r[j].min / 60),
                             (unsigned)(r[j].min % 60), (long)r[j].pv, (long)r[j].load, (long)r[j].grid, (long)r[j].batt);
            if (r[j].soc >= 0) k += snprintf(b + k, sizeof(b) - k, "%d", (int)r[j].soc);
            f.println(b);
            len += k + 2;
          }
          return sdCloseCheck(f, fn, len);
        })) return i;
    i = e;
  }
  return n;
}

static void histDrop(int n) {                            // die n aeltesten Minuten aus dem Puffer nehmen
  if (n <= 0) return;
  histBufN -= n;
  if (histBufN > 0) memmove(histBuf, histBuf + n, histBufN * sizeof(MinRec));
}

static void histFlush() {
  histLastFlush = millis();
  if (!sdOk) return;                                     // ohne Karte: Puffer behalten (hoechstens 1 Stunde)
  if (histBufN) {
    int n = histWriteMinutes(false, histBuf, histBufN);
    if (n) histLastWrite = histBuf[n - 1].min + 1;
    histDrop(n);
  }
  histWriteCur();
}

static void histCloseMinute() {
  if (accN > 0 && histAccDay) {
    if (histBufN >= HIST_BUF) histFlush();
    if (histBufN >= HIST_BUF) histDrop(1);               // Karte fehlt weiter: aelteste Minute verwerfen
    {
      MinRec& r = histBuf[histBufN++];
      r.day = histAccDay;
      r.min = (uint16_t)histAccMin;
      r.pv = (int32_t)lround(accPv / accN);
      r.load = (int32_t)lround(accLoad / accN);
      r.grid = (int32_t)lround(accGrid / accN);
      r.batt = (int32_t)lround(accBatt / accN);
      int s = accSocN ? (int)lround(accSoc / accSocN) : -1;
      r.soc = (int8_t)(s < 0 ? -1 : (s > 100 ? 100 : s));
    }
  }
  accPv = accLoad = accGrid = accBatt = accSoc = 0;
  accN = accSocN = 0;
}

// Nach jeder erfolgreichen Abfrage (aus applyPoll): Minute mitteln, Tageswerte merken, gepuffert schreiben
static void histSample() {
  struct tm tm;
  if (!localTime(tm)) return;
  uint32_t d = ymd(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
  int mi = tm.tm_hour * 60 + tm.tm_min;
  if (d != histAccDay || mi != histAccMin) {
    histCloseMinute();
    histAccDay = d;
    histAccMin = mi;
  }
  float pv = pvTotalW(), l = loadW();
  if (!isnan(pv) && !isnan(l)) {
    accPv += pv;
    accLoad += l;
    accGrid += isnan(flow.pGrid) ? 0 : flow.pGrid;
    accBatt += isnan(flow.pAkku) ? 0 : flow.pAkku;
    accN++;
    if (flow.hasBatt && !isnan(flow.soc)) { accSoc += flow.soc; accSocN++; }
  }
  histUpdateCur();
  if (histCur.day && histCur.day == dayS.day && flow.hasBatt && !isnan(flow.soc)) {   // Ladestand min/max des Tages
    int8_t s = (int8_t)constrain((int)lroundf(flow.soc), 0, 100);
    if (histCur.socMin < 0 || s < histCur.socMin) histCur.socMin = s;
    if (histCur.socMax < 0 || s > histCur.socMax) histCur.socMax = s;
  }
  if (sdOk && (histBufN >= 10 || (histBufN && millis() - histLastFlush > DAY_SAVE_MS))) histFlush();
}

// Tageswechsel (aus dayUpdate, bevor die Tageswerte neu beginnen): Tag abschliessen
static void histDayEnd(uint32_t oldDay) {
  histCloseMinute();                // letzte Minute des alten Tages
  histUpdateCur();                  // "Heute" enthaelt noch den alten Tag
  histFlush();
  if (histCur.day && !histAppendDay(false, histCur)) histPend = histCur;   // Karte fehlt gerade: nach dem Einbinden nachtragen
  (void)oldDay;
  histCur = DayRec();
  histAccDay = 0;
  histAccMin = -1;
}

// Nach dem Einbinden: letzten gespeicherten Tag und den gesicherten laufenden Tag lesen
static void histAfterMount() {
  histUpgradeHead(false);
  histUpgradeHead(true);
  histLastDay[0] = histScanLast(false);
  histLastDay[1] = histScanLast(true);
  if (histPend.day && histAppendDay(false, histPend)) histPend = DayRec();
  File f = SD.open(String(HIST_DIR) + "/heute.csv");
  if (!f) return;
  char line[160];
  DayRec r;
  bool got = false;
  while (readLine(f, line, sizeof(line))) {
    DayRec t;
    if (parseDayLine(line, t)) { r = t; got = true; }
  }
  f.close();
  if (!got) return;
  if (dayS.day && r.day < dayS.day) {
    histAppendDay(false, r);        // aelterer Tag (Karte zwischendurch nicht da): jetzt nachtragen
  } else if (histCur.day == 0) {
    histCur = r;                    // laufender Tag – wird um Mitternacht abgeschlossen
  } else if (histCur.day == r.day) {  // Karte erst spaeter eingebunden: Ladestand min/max von vorher behalten
    if (r.socMin >= 0 && (histCur.socMin < 0 || r.socMin < histCur.socMin)) histCur.socMin = r.socMin;
    if (r.socMax >= 0 && (histCur.socMax < 0 || r.socMax > histCur.socMax)) histCur.socMax = r.socMax;
  }
}

// Karte formatieren (FAT32) – immer erst nach Rueckfrage, loescht alles auf der Karte.
// SD.begin(..., format_if_empty = true) formatiert nur, wenn kein lesbares FAT gefunden wird. Bei einer
// lesbaren Karte wird deshalb vorher der erste Sektor geleert. Klappt es nicht, langsamer noch einmal.
static bool sdFormat() {
  static uint8_t zero[512];                              // bleibt immer 0
  for (int i = 0; i < 3; i++) {
    if (i && sdHz < SD_HZ_LAST) sdHz++;
    bool wiped = true;
    if (sdBegin()) wiped = SD.writeRAW(zero, 0);
    SD.end();
    if (!wiped) continue;
    delay(20);
    SPI.begin(SD_PIN_SCK, SD_PIN_MISO, SD_PIN_MOSI, SD_PIN_CS);
    if (SD.begin(SD_PIN_CS, SPI, SD_HZ[sdHz], "/sd", 5, true) && SD.cardType() != CARD_NONE) return true;
    SD.end();
  }
  return false;
}

static void sdFormatAction() {
  showMessage("Formatiere SD-Karte (FAT32) ...", "bitte warten");
  uint32_t t0 = millis();
  sdOk = false;
  SD.end();
  sdHz = 0;
  bool ok = sdFormat();
  Serial.printf("SD-Karte formatieren: %s nach %lu ms\n", ok ? "ok" : "Fehler", (unsigned long)(millis() - t0));
  histLastDay[0] = histLastDay[1] = 0;
  histLastWrite = 0;
  if (!ok) {
    sdHz = 0;
    toast("Formatieren fehlgeschlagen – Karte steckt? Sonst am PC als FAT32 formatieren", C_ACC_ORG, 9000);
    return;
  }
  sdOk = true;
  sdEverOk = true;
  sdErrCount = 0;
  histTest = false;                                      // Testdaten sind jetzt auch weg
  histAfterMount();
  histFlush();                                           // Minuten im Puffer und der laufende Tag gehen gleich wieder auf die Karte
  toast("Karte formatiert (" + gbText(SD.totalBytes()) + ", " + String((millis() - t0) / 1000) + " s) – Verlauf beginnt neu",
        C_ACC_GRN, 8000);
}

// ---------------------------------------------------------------
// Daten fuer die Anzeige
// ---------------------------------------------------------------
static const int HIST_DAYS_MAX = 5000;          // gut 13 Jahre
static DayRec*   histDays = nullptr;
static int       histDaysN = 0;

static void histLoadDays(bool test) {
  if (!histDays) histDays = (DayRec*)heap_caps_malloc(sizeof(DayRec) * HIST_DAYS_MAX, MALLOC_CAP_SPIRAM);
  histDaysN = 0;
  if (!histDays) return;
  if (sdOk) {
    File f = SD.open(String(histBase(test)) + "/tage.csv");
    if (f) {
      char line[160];
      while (readLine(f, line, sizeof(line))) {
        DayRec r;
        if (!parseDayLine(line, r)) continue;               // Kopfzeile, Unlesbares
        if (histDaysN && r.day < histDays[histDaysN - 1].day) continue;
        if (histDaysN && r.day == histDays[histDaysN - 1].day) {   // doppelt (nach Kartenfehler neu geschrieben): letzte gilt
          histDays[histDaysN - 1] = r;
          continue;
        }
        if (histDaysN >= HIST_DAYS_MAX) {                    // voll: die aeltesten fallen heraus
          memmove(histDays, histDays + 1, sizeof(DayRec) * (HIST_DAYS_MAX - 1));
          histDaysN--;
        }
        histDays[histDaysN++] = r;
      }
      f.close();
    }
  }
  if (!test && histCur.day && (histDaysN == 0 || histCur.day > histDays[histDaysN - 1].day) &&
      histDaysN < HIST_DAYS_MAX)
    histDays[histDaysN++] = histCur;                         // heute (live)
}

static const DayRec* histFind(uint32_t day) {
  for (int i = histDaysN - 1; i >= 0; i--) {
    if (histDays[i].day == day) return &histDays[i];
    if (histDays[i].day < day) break;
  }
  return nullptr;
}

struct Agg {
  int   n = 0;                       // Tage mit Daten
  float v[HV_N] = { 0, 0, 0, 0, 0, 0, 0 };
  int   c[HV_N] = { 0, 0, 0, 0, 0, 0, 0 };
  float get(int i) const { return c[i] ? v[i] : NAN; }
};
static Agg histSum(uint32_t from, uint32_t to) {
  Agg a;
  for (int i = 0; i < histDaysN; i++) {
    const DayRec& r = histDays[i];
    if (r.day < from) continue;
    if (r.day > to) break;
    a.n++;
    for (int k = 0; k < HV_N; k++)
      if (!isnan(r.v[k])) { a.v[k] += r.v[k]; a.c[k]++; }
  }
  return a;
}

// Minutenwerte eines Tages (fuer die Tageskurve)
static const int32_t NOVAL = INT32_MIN;
static int32_t* curPv = nullptr;
static int32_t* curLoad = nullptr;
static int32_t* curGrid = nullptr;
static int32_t* curBatt = nullptr;
static int8_t*  curSoc = nullptr;
static int      curN = 0;            // Minuten mit Werten

static void histLoadCurve(bool test, uint32_t day) {
  if (!curPv) {
    curPv = (int32_t*)heap_caps_malloc(1440 * 4 * sizeof(int32_t) + 1440, MALLOC_CAP_SPIRAM);
    if (!curPv) return;
    curLoad = curPv + 1440;
    curGrid = curPv + 2 * 1440;
    curBatt = curPv + 3 * 1440;
    curSoc = (int8_t*)(curPv + 4 * 1440);
  }
  for (int i = 0; i < 1440; i++) { curPv[i] = NOVAL; curSoc[i] = -1; }
  curN = 0;
  if (!sdOk) return;
  File f = SD.open(dayFile(test, day));
  if (!f) return;
  char line[96];
  while (readLine(f, line, sizeof(line))) {
    int hh, mm;
    long pv, ld, gr, bt;
    if (sscanf(line, "%d:%d;%ld;%ld;%ld;%ld", &hh, &mm, &pv, &ld, &gr, &bt) != 6) continue;
    int mi = hh * 60 + mm;
    if (mi < 0 || mi >= 1440) continue;
    if (curPv[mi] == NOVAL) curN++;
    curPv[mi] = pv;
    curLoad[mi] = ld;
    curGrid[mi] = gr;
    curBatt[mi] = bt;
    const char* p = line;
    for (int k = 0; k < 5 && p; k++) { p = strchr(p, ';'); if (p) p++; }
    if (p && *p) curSoc[mi] = (int8_t)constrain(atoi(p), 0, 100);
  }
  f.close();
}

// Tagessummen aus den Minutenwerten (wenn der Tag in tage.csv fehlt)
static Agg curveSum() {
  Agg a;
  if (!curN) return a;
  a.n = 1;
  for (int i = 0; i < 1440; i++) {
    if (curPv[i] == NOVAL) continue;
    float h = 1.0f / 60.0f;
    float add[6] = { curPv[i] * h, curLoad[i] * h, fmaxf(0, curGrid[i]) * h, fmaxf(0, -curGrid[i]) * h,
                     fmaxf(0, -curBatt[i]) * h, fmaxf(0, curBatt[i]) * h };
    for (int k = 0; k < 6; k++) { a.v[k] += add[k]; a.c[k]++; }
  }
  return a;
}

// ---------------------------------------------------------------
// Testdaten (Monats- und Jahreswechsel pruefen, ohne echte Daten zu beruehren)
// ---------------------------------------------------------------
static uint32_t testRnd = 1;
static float rnd01() { testRnd = testRnd * 1103515245UL + 12345UL; return ((testRnd >> 8) & 0xFFFF) / 65535.0f; }

static int histMakeTest() {
  if (!sdOk) return -1;
  sdRemoveTree(HIST_TEST_DIR);
  histLastDay[1] = 0;
  testRnd = 4711;
  int days = 0;
  int32_t d0 = dateToDays(20251001), d1 = dateToDays(20260303);
  for (int32_t dd = d0; dd <= d1; dd++) {
    uint32_t day = daysToDate(dd);
    int m = day / 100 % 100;
    float season = (m == 12 || m == 1) ? 0.35f : (m == 11 || m == 2) ? 0.6f : 1.0f;   // Winter wenig Sonne
    DayRec r;
    r.day = day;
    float pv = (4000 + 22000 * rnd01()) * season;
    float load = 9000 + 5000 * rnd01();
    float bIn = fminf(pv * 0.4f, 9000), bOut = bIn * 0.92f;
    float direct = fminf(pv - bIn, load * 0.6f);
    float exp = fmaxf(0, pv - bIn - direct);
    float imp = fmaxf(0, load - direct - bOut);
    r.v[0] = pv; r.v[1] = load; r.v[2] = imp; r.v[3] = exp; r.v[4] = bIn; r.v[5] = bOut;
    r.socMin = (int8_t)(5 + (day % 7) * 3);                  // ohne rnd01: uebrige Testdaten bleiben wie bisher
    r.socMax = (int8_t)fminf(100, r.socMin + bIn / 12800.0f * 100.0f);
    if (day == 20251115) r.startMin = 9 * 60 + 30;           // ein Tag "erst ab 09:30"
    histAppendDay(true, r);
    days++;
    delay(1);
    if (day == 20251231) histAppendDay(true, r);             // doppelt: muss ignoriert werden
    if (day == 20251104 || day == 20251231 || day == 20260101 || day == 20260228 || day == 20260301) {
      // Minutenwerte: Sonne 8–16:30, Grundlast mit Spitzen, Batterie laedt mittags, entlaedt abends
      MinRec buf[60];
      int n = 0;
      float soc = 20 + 10 * rnd01();
      float peak = 1500 + 6500 * rnd01() * season / 0.6f;
      for (int mi = 0; mi < 1440; mi++) {
        if (day == 20260101 && mi >= 600 && mi < 660) continue;        // eine Stunde Luecke (Display aus)
        float t = (mi - 735) / 255.0f;                                 // Mitte 12:15
        float pvW = fabsf(t) < 1 ? peak * (1 - t * t) * (0.75f + 0.25f * rnd01()) : 0;
        float ld = 280 + 120 * rnd01() + ((mi > 1080 && mi < 1320) ? 900 : 0) + ((mi % 97) < 6 ? 1800 : 0);
        float batt = 0;
        if (pvW > ld && soc < 100) batt = -fminf(pvW - ld, 5000);
        else if (pvW < ld && soc > 5) batt = fminf(ld - pvW, 5000);
        soc = constrain(soc - batt / 12800.0f * 100.0f / 60.0f, 0.0f, 100.0f);
        float grid = ld - pvW - batt;
        MinRec& q = buf[n++];
        q.day = day;
        q.min = (uint16_t)mi;
        q.pv = (int32_t)lroundf(pvW);
        q.load = (int32_t)lroundf(ld);
        q.grid = (int32_t)lroundf(grid);
        q.batt = (int32_t)lroundf(batt);
        q.soc = (int8_t)lroundf(soc);
        if (n == 60) { if (histWriteMinutes(true, buf, n) < n) return -1; n = 0; }
      }
      if (n && histWriteMinutes(true, buf, n) < n) return -1;
    }
  }
  return sdOk ? days : -1;
}

// ---------------------------------------------------------------
// Seite "Verlauf"
// ---------------------------------------------------------------
enum HistView { HV_DAY, HV_WEEK, HV_MONTH, HV_YEAR, HV_ALL };
static const char* const HV_NAME[5] = { "Tag", "Woche", "Monat", "Jahr", "Gesamt" };
static int      histView = HV_DAY;
static uint32_t histSel = 0;         // gewaehlter Tag; Woche/Monat/Jahr enthalten ihn
static bool     histNoTime = false;

static Rect histTab(int i) { return { 120 + i * 92, 5, 86, HEAD - 8 }; }
static const Rect R_HPREV  = { M, HEAD + 6, 70, 46 };
static const Rect R_HNEXT  = { 540 - 70, HEAD + 6, 70, 46 };
static const Rect R_HLABEL = { M + 80, HEAD + 6, 540 - M - 160, 46 };
static const Rect R_HCHART = { M, HEAD + 60, 530, 480 - HEAD - 60 - M };
static const Rect R_HSUM   = { 550, HEAD + 6, 240, 480 - HEAD - 6 - M };

static uint32_t histToday() {
  if (histTest) return 20260101;
  if (dayS.day) return dayS.day;
  struct tm tm;
  if (!localTime(tm)) return 0;
  return ymd(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}
static uint32_t histMaxDay() {
  if (histTest) return histDaysN ? histDays[histDaysN - 1].day : 0;
  return histToday();
}

static void histPeriod(uint32_t sel, int view, uint32_t& from, uint32_t& to) {
  int y = sel / 10000, m = sel / 100 % 100;
  switch (view) {
    case HV_DAY:   from = to = sel; break;
    case HV_WEEK: {
      int32_t dd = dateToDays(sel), mo = dd - weekdayMo0(dd);
      from = daysToDate(mo);
      to = daysToDate(mo + 6);
      break;
    }
    case HV_MONTH: from = ymd(y, m, 1); to = ymd(y, m, daysInMonth(y, m)); break;
    case HV_YEAR:  from = ymd(y, 1, 1); to = ymd(y, 12, 31); break;
    default:       from = 0; to = 99991231; break;
  }
}

static uint32_t histShift(uint32_t sel, int view, int dir) {
  int y = sel / 10000, m = sel / 100 % 100, d = sel % 100;
  switch (view) {
    case HV_DAY:  return daysToDate(dateToDays(sel) + dir);
    case HV_WEEK: return daysToDate(dateToDays(sel) + 7 * dir);
    case HV_MONTH:
      m += dir;
      if (m < 1) { m = 12; y--; }
      if (m > 12) { m = 1; y++; }
      return ymd(y, m, min(d, daysInMonth(y, m)));
    case HV_YEAR: y += dir; return ymd(y, m, min(d, daysInMonth(y, m)));
    default: return sel;
  }
}

static bool histCanStep(int dir) {
  if (histView == HV_ALL || histSel == 0) return false;
  uint32_t f, t;
  histPeriod(histShift(histSel, histView, dir), histView, f, t);
  if (dir > 0) return f <= histMaxDay();
  return histDaysN > 0 && t >= histDays[0].day;
}

static void histSelect(uint32_t sel) {
  histSel = sel;
  if (histView == HV_DAY) histLoadCurve(histTest, histSel);
}

// Nach dem Blaettern oder Antippen eines Balkens: einen Tag waehlen, den es gibt. Liegt heute im neuen Zeitraum,
// dann heute, sonst nicht vor dem ersten Datentag und nicht in der Zukunft (31.12. + 1 Jahr waere sonst der naechste 31.12.)
static uint32_t histMinDay() {
  uint32_t hi = histMaxDay();
  return histDaysN ? min(histDays[0].day, hi) : hi;
}
static void histGoto(uint32_t sel) {
  uint32_t f, t, now = histToday();
  histPeriod(sel, histView, f, t);
  if (now >= f && now <= t) sel = now;
  histSelect(min(max(sel, histMinDay()), histMaxDay()));
}

static void openHist() {
  histFlush();                                  // Minuten von eben mit anzeigen
  histLoadDays(histTest);
  histView = HV_DAY;
  histNoTime = histToday() == 0;
  histSelect(histToday());
  screen = SCR_HIST;
  needRedraw = true;
}

// --- Zeichnen ---

static float niceMax(float v, float& step) {
  if (!(v > 0)) v = 1;
  float raw = v / 4.0f;
  float mag = powf(10.0f, floorf(log10f(raw)));
  float n = raw / mag;
  float s = n <= 1 ? 1 : (n <= 2 ? 2 : (n <= 2.5f ? 2.5f : (n <= 5 ? 5 : 10)));
  step = s * mag;
  return ceilf(v / step - 0.001f) * step;
}

static void legendItem(int& x, int y, uint16_t col, const char* name) {
  canvas.fillSmoothRoundRect(x, y - 6, 12, 12, 3, col);
  useFont(fXS);
  text(name, x + 18, y, C_DIM, ML_DATUM);
  x += 18 + canvas.textWidth(name) + 18;
}

static void yAxis(int px0, int px1, int py0, int py1, float vmax, float step, const char* unit) {
  uint16_t gl = mix565(C_TILE, C_DIM, 0.22f);
  useFont(fXS);
  int nd = 0;                            // so viele Stellen, wie der Schritt braucht (0,25 -> zwei)
  for (float f = step; nd < 3 && fabsf(f - roundf(f)) > 0.001f; f *= 10.0f) nd++;
  for (int k = 0; k * step <= vmax + step * 0.01f; k++) {
    float v = k * step;
    int y = py1 - (int)lroundf((py1 - py0) * v / vmax);
    canvas.drawFastHLine(px0, y, px1 - px0, gl);
    text(fmt(v, nd), px0 - 8, y, C_DIM, MR_DATUM);
  }
  text(unit, px0 - 8, py0 - 24, C_DIM, MR_DATUM);
}

static void noData(const Rect& c, const String& s) {
  useFont(fT);
  text(s, c.x + c.w / 2, c.y + c.h / 2, C_DIM, MC_DATUM);
}

// Tageskurve: PV als Flaeche, Verbrauch als Linie, Ladestand rechts (0–100 %)
static void drawHistDay(int& peakW, int& peakMin) {
  const Rect& c = R_HCHART;
  canvas.fillSmoothRoundRect(c.x, c.y, c.w, c.h, 14, C_TILE);
  peakW = -1; peakMin = 0;
  if (!curN) { noData(c, "Keine Minutenwerte"); return; }
  bool soc = false;
  int32_t vmaxW = 0;
  for (int i = 0; i < 1440; i++) {
    if (curPv[i] == NOVAL) continue;
    if (curPv[i] > vmaxW) vmaxW = curPv[i];
    if (curLoad[i] > vmaxW) vmaxW = curLoad[i];
    if (curPv[i] > peakW) { peakW = curPv[i]; peakMin = i; }
    if (curSoc[i] >= 0) soc = true;
  }
  int px0 = c.x + 52, px1 = c.x + c.w - (soc ? 50 : 16), py0 = c.y + 44, py1 = c.y + c.h - 30;
  float step;
  float vmax = niceMax(vmaxW / 1000.0f, step);
  yAxis(px0, px1, py0, py1, vmax, step, "kW");
  if (soc) {
    useFont(fXS);
    for (int p = 0; p <= 100; p += 50) text(String(p), px1 + 8, py1 - (py1 - py0) * p / 100, C_ACC_GRN, ML_DATUM);
    text("%", px1 + 8, py0 - 24, C_ACC_GRN, ML_DATUM);
  }
  useFont(fXS);
  for (int h = 0; h <= 24; h += 3) {
    int x = px0 + (px1 - px0) * h / 24;
    canvas.drawFastVLine(x, py1, 5, C_DIM);
    text(String(h), x, py1 + 16, C_DIM, MC_DATUM);
  }
  int lx = px0;
  legendItem(lx, c.y + 20, C_SUN, "PV");
  legendItem(lx, c.y + 20, C_ACC_BLUE, "Verbrauch");
  if (soc) legendItem(lx, c.y + 20, C_ACC_GRN, "Ladestand");
  uint16_t fill = mix565(C_TILE, C_SUN, 0.40f);
  int W = px1 - px0;
  int prevPv = -1, prevLd = -1, prevSoc = -1;
  for (int x = 0; x < W; x++) {
    int m0 = x * 1440 / W, m1 = max(m0 + 1, (x + 1) * 1440 / W);
    double sp = 0, sl = 0, ss = 0;
    int n = 0, ns = 0;
    for (int m = m0; m < m1 && m < 1440; m++) {
      if (curPv[m] == NOVAL) continue;
      sp += curPv[m]; sl += curLoad[m]; n++;
      if (curSoc[m] >= 0) { ss += curSoc[m]; ns++; }
    }
    if (!n) { prevPv = prevLd = prevSoc = -1; continue; }
    int X = px0 + x;
    int yPv = py1 - (int)lroundf((py1 - py0) * fminf(sp / n / 1000.0f / vmax, 1.0f));
    int yLd = py1 - (int)lroundf((py1 - py0) * fminf(sl / n / 1000.0f / vmax, 1.0f));
    if (yPv < py1) canvas.drawFastVLine(X, yPv, py1 - yPv, fill);
    if (prevPv >= 0) canvas.drawLine(X - 1, prevPv, X, yPv, C_SUN);
    else canvas.fillRect(X, yPv - 1, 2, 3, C_SUN);              // erster Punkt nach Luecke: sichtbar machen
    if (prevLd >= 0) {
      canvas.drawLine(X - 1, prevLd, X, yLd, C_ACC_BLUE);
      canvas.drawLine(X - 1, prevLd - 1, X, yLd - 1, C_ACC_BLUE);
    } else {
      canvas.fillRect(X, yLd - 2, 3, 4, C_ACC_BLUE);
    }
    prevPv = yPv;
    prevLd = yLd;
    if (ns) {
      int yS = py1 - (int)lroundf((py1 - py0) * (ss / ns) / 100.0f);
      if (prevSoc >= 0) canvas.drawLine(X - 1, prevSoc, X, yS, C_ACC_GRN);
      else canvas.fillRect(X, yS - 1, 2, 3, C_ACC_GRN);
      prevSoc = yS;
    } else prevSoc = -1;
  }
}

// Balken je Zeitabschnitt (Tage der Woche/des Monats, Monate, Jahre)
static int histSlots(uint32_t* from, uint32_t* to, String* lbl, int& selSlot) {
  int y = histSel / 10000, m = histSel / 100 % 100;
  int n = 0;
  selSlot = -1;
  if (histView == HV_WEEK) {
    int32_t dd = dateToDays(histSel), mo = dd - weekdayMo0(dd);
    for (int i = 0; i < 7; i++) {
      from[n] = to[n] = daysToDate(mo + i);
      lbl[n] = String(WD_SHORT[i]) + " " + String(from[n] % 100) + ".";
      if (from[n] == histSel) selSlot = n;
      n++;
    }
  } else if (histView == HV_MONTH) {
    int dim = daysInMonth(y, m);
    for (int i = 1; i <= dim; i++) {
      from[n] = to[n] = ymd(y, m, i);
      lbl[n] = (i == 1 || i % 5 == 0) && i < dim - 1 ? String(i) : (i == dim ? String(i) : String());
      if (from[n] == histSel) selSlot = n;
      n++;
    }
  } else if (histView == HV_YEAR) {
    for (int i = 1; i <= 12; i++) {
      from[n] = ymd(y, i, 1);
      to[n] = ymd(y, i, 31);
      lbl[n] = MON_SHORT[i - 1];
      if (i == m) selSlot = n;
      n++;
    }
  } else {                                     // Gesamt: Jahre
    int y0 = histDaysN ? (int)(histDays[0].day / 10000) : y;
    int y1 = max(y, histDaysN ? (int)(histDays[histDaysN - 1].day / 10000) : y);
    if (y1 - y0 > 11) y0 = y1 - 11;
    for (int yy = y0; yy <= y1; yy++) {
      from[n] = ymd(yy, 1, 1);
      to[n] = ymd(yy, 12, 31);
      lbl[n] = String(yy);
      if (yy == y) selSlot = n;
      n++;
    }
  }
  return n;
}

static int histBarGeom(int n, int& px0, int& px1, int& py0, int& py1) {
  const Rect& c = R_HCHART;
  px0 = c.x + 52; px1 = c.x + c.w - 16; py0 = c.y + 44; py1 = c.y + c.h - 30;
  return n ? (px1 - px0) / n : 1;
}

static void drawHistBars() {
  const Rect& c = R_HCHART;
  canvas.fillSmoothRoundRect(c.x, c.y, c.w, c.h, 14, C_TILE);
  uint32_t from[31], to[31];
  String lbl[31];
  int sel;
  int n = histSlots(from, to, lbl, sel);
  float pv[31], ld[31];
  float vmax = 0;
  bool any = false;
  for (int i = 0; i < n; i++) {
    Agg a = histSum(from[i], to[i]);
    pv[i] = a.get(0) / 1000.0f;
    ld[i] = a.get(1) / 1000.0f;
    if (!isnan(pv[i])) { vmax = fmaxf(vmax, pv[i]); any = true; }
    if (!isnan(ld[i])) { vmax = fmaxf(vmax, ld[i]); any = true; }
  }
  int px0, px1, py0, py1;
  int sw = histBarGeom(n, px0, px1, py0, py1);
  float step;
  float top = niceMax(histView == HV_ALL || histView == HV_YEAR ? vmax : fmaxf(vmax, 1.0f), step);
  bool mwh = top >= 10000;
  if (mwh) top = niceMax(vmax / 1000.0f, step);
  yAxis(px0, px1, py0, py1, top, step, mwh ? "MWh" : "kWh");
  int lx = px0;
  legendItem(lx, c.y + 20, C_SUN, "PV-Ertrag");
  legendItem(lx, c.y + 20, C_ACC_BLUE, "Verbrauch");
  if (!any) { noData(c, "Keine Daten"); }
  int bw = constrain((int)(sw * 0.36f), 2, 44);          // wenige Balken (Gesamt): nicht riesig
  for (int i = 0; i < n; i++) {
    int x = px0 + i * sw;
    if (i == sel) canvas.fillRect(x + 1, py0 - 2, sw - 2, py1 - py0 + 2, mix565(C_TILE, C_TEXT, 0.07f));
    float vals[2] = { pv[i], ld[i] };
    uint16_t cols[2] = { C_SUN, C_ACC_BLUE };
    for (int k = 0; k < 2; k++) {
      if (isnan(vals[k])) continue;
      float v = mwh ? vals[k] / 1000.0f : vals[k];
      int h = (int)lroundf((py1 - py0) * fminf(v / top, 1.0f));
      int bx = x + (sw - 2 * bw - 2) / 2 + k * (bw + 2);
      if (h > 0) canvas.fillRect(bx, py1 - h, bw, h, cols[k]);
    }
    if (lbl[i].length()) {
      useFont(fXS);
      text(lbl[i], x + sw / 2, py1 + 16, i == sel ? C_TEXT : C_DIM, MC_DATUM);
    }
  }
}

// Summen rechts
// Zeile der Summen: Wert rechts, Name links – der Name wird kleiner, wenn er sonst an den Wert stoesst
static void histRow(int y, const char* name, const String& n, const String& u, const char* shortName = nullptr) {
  const Rect& r = R_HSUM;
  useFont(fT);
  int w = canvas.textWidth(n);
  useFont(fXS);
  w += canvas.textWidth(u) + 4;
  numUnit(n, u, r.x + r.w - 14, y + 8, 1, fT, fXS, C_TEXT);
  int avail = (r.x + r.w - 14 - w - 14) - (r.x + 26);
  fitFont(name, avail, &fS, &fXS);
  if (shortName && canvas.textWidth(name) > avail) {      // passt auch klein nicht: Kurzform
    fitFont(shortName, avail, &fS, &fXS);
    name = shortName;
  }
  text(name, r.x + 26, y, C_DIM, ML_DATUM);
}
static int histRowStep = 38;           // Zeilenabstand der Summen (enger, wenn die Zeile Ladestand dazukommt)
static void histSumRow(int& y, const char* name, float wh, uint16_t col, const char* shortName = nullptr) {
  const Rect& r = R_HSUM;
  canvas.fillSmoothRoundRect(r.x + 14, y - 9, 5, 18, 2, col);
  String n, u;
  energyParts(wh, n, u);
  histRow(y, name, n, u, shortName);
  y += histRowStep;
}
static void histPctRow(int& y, const char* name, float pct) {
  histRow(y, name, isnan(pct) ? String("--") : String((int)lroundf(pct)), "%");
  y += histRowStep;
}

// socMin/socMax: Ladestand min/max des Tages in % (-1 = unbekannt, dann keine Zeile)
static void drawHistSum(const Agg& a, const String& title, const String& foot, int socMin = -1, int socMax = -1) {
  const Rect& r = R_HSUM;
  bool soc = socMin >= 0 && socMax >= 0;
  histRowStep = soc ? 34 : 38;
  canvas.fillSmoothRoundRect(r.x, r.y, r.w, r.h, 14, C_TILE);
  fitFont(title, r.w - 28, &fT, &fS);
  text(title, r.x + 14, r.y + 24, C_SUN, ML_DATUM);
  int y = r.y + 66;
  histSumRow(y, "PV-Ertrag", a.get(0), C_SUN);
  histSumRow(y, "Verbrauch", a.get(1), C_ACC_BLUE);
  histSumRow(y, "Netzbezug", a.get(2), C_ACC_ORG);
  histSumRow(y, "Einspeisung", a.get(3), C_TEXT, "Einspeis.");
  if (a.c[4] || a.c[5]) {
    histSumRow(y, "Batt. geladen", a.get(4), C_ACC_GRN, "geladen");
    histSumRow(y, "Batt. entladen", a.get(5), C_ACC_GRN, "entladen");
  }
  if (soc) {
    canvas.fillSmoothRoundRect(r.x + 14, y - 9, 5, 18, 2, C_ACC_GRN);
    histRow(y, "Ladestand", String(socMin) + "–" + String(socMax), "%", "Ladest.");
    y += histRowStep;
  }
  y += 4;
  float load = a.get(1), imp = a.get(2), pv = a.get(0), exp = a.get(3);
  if (a.c[6] && !isnan(imp)) imp = fmaxf(0.0f, imp - a.get(6));            // Netzladung herausrechnen
  float aut = (load > 1 && !isnan(imp)) ? constrain((1.0f - imp / load) * 100.0f, 0.0f, 100.0f) : NAN;
  float eig = (pv > 1 && !isnan(exp)) ? constrain((1.0f - exp / pv) * 100.0f, 0.0f, 100.0f) : NAN;
  histPctRow(y, "Autarkie", aut);
  histPctRow(y, "Eigenverbr.", eig);
  if (foot.length()) {
    fitFont(foot, r.w - 28, &fXS);
    text(foot, r.x + 14, r.y + r.h - 18, C_DIM, ML_DATUM);
  }
}

static String histLabel() {
  uint32_t f, t;
  histPeriod(histSel, histView, f, t);
  int y = histSel / 10000, m = histSel / 100 % 100;
  switch (histView) {
    case HV_DAY: {
      String s = String(WD_SHORT[weekdayMo0(dateToDays(histSel))]) + " " + dateText(histSel);
      if (!histTest && histSel == histToday()) s += " – heute";
      return s;
    }
    case HV_WEEK:  return "KW " + String(isoWeek(histSel)) + ": " + dateText(f, false) + " – " + dateText(t);
    case HV_MONTH: return String(MON_LONG[m - 1]) + " " + String(y);
    case HV_YEAR:  return String(y);
    default:
      return histDaysN ? "Gesamt " + String(histDays[0].day / 10000) + " – " + String(histDays[histDaysN - 1].day / 10000)
                       : String("Gesamt");
  }
}

static void drawHist() {
  useFont(fT);
  text("Verlauf", M + 6, HEAD / 2, histTest ? C_ACC_ORG : C_TEXT, ML_DATUM);
  for (int i = 0; i < 5; i++) button(histTab(i), HV_NAME[i], histView == i, C_BTN, C_TEXT, true);
  button(R_BACK, "< Zurück", false, C_BTN, C_TEXT, true);
  if (!sdOk) {
    useFont(fB);
    text("Keine SD-Karte", 400, 220, C_TEXT, MC_DATUM);
    useFont(fS);
    text("microSD bis 32 GB (FAT32) einstecken, dann System > SD-Karte", 400, 270, C_DIM, MC_DATUM);
    return;
  }
  if (histNoTime || histSel == 0) {
    useFont(fB);
    text("Uhrzeit noch unbekannt", 400, 240, C_TEXT, MC_DATUM);
    return;
  }
  bool cp = histCanStep(-1), cn = histCanStep(1);
  if (histView != HV_ALL) {
    button(R_HPREV, "<", false, C_BTN, cp ? C_TEXT : C_OFF);
    button(R_HNEXT, ">", false, C_BTN, cn ? C_TEXT : C_OFF);
  }
  String lab = histLabel();
  fitFont(lab, R_HLABEL.w, &fT, &fS);
  text(lab, R_HLABEL.x + R_HLABEL.w / 2, R_HLABEL.y + R_HLABEL.h / 2, C_TEXT, MC_DATUM);
  if (histTest) {
    useFont(fXS);
    text("TESTDATEN", R_HLABEL.x + R_HLABEL.w / 2, R_HLABEL.y + R_HLABEL.h + 2, C_ACC_ORG, MC_DATUM);
  }

  if (histView == HV_DAY) {
    int peakW, peakMin;
    drawHistDay(peakW, peakMin);
    const DayRec* r = histFind(histSel);
    Agg a;
    String foot;
    if (r) {
      a.n = 1;
      for (int k = 0; k < HV_N; k++) if (!isnan(r->v[k])) { a.v[k] = r->v[k]; a.c[k] = 1; }
      if (r->startMin) foot = "gezählt ab " + hhmm(r->startMin) + " Uhr";
    } else {
      a = curveSum();
      if (a.n) foot = "aus Minutenwerten";
    }
    if (peakW > 0 && !foot.length()) foot = "Spitze PV " + powerText(peakW) + " um " + hhmm(peakMin);
    // Ladestand min/max: aus tage.csv bzw. dem laufenden Tag, sonst aus den Minutenwerten (Mittel je Minute)
    int smin = r ? r->socMin : -1, smax = r ? r->socMax : -1;
    if ((smin < 0 || smax < 0) && curSoc) {
      smin = smax = -1;
      for (int i = 0; i < 1440; i++) {
        if (curSoc[i] < 0) continue;
        if (smin < 0 || curSoc[i] < smin) smin = curSoc[i];
        if (smax < 0 || curSoc[i] > smax) smax = curSoc[i];
      }
    }
    drawHistSum(a, "Tag", foot, smin, smax);
  } else {
    drawHistBars();
    uint32_t f, t;
    histPeriod(histSel, histView, f, t);
    Agg a = histSum(f, t);
    drawHistSum(a, HV_NAME[histView], a.n ? String(a.n) + (a.n == 1 ? " Tag" : " Tage") + " mit Daten" : String());
  }
}

// --- Bedienung ---
static void histTap(int x, int y) {
  needRedraw = true;
  if (hit(R_BACK, x, y)) { screen = SCR_FLOW; return; }
  for (int i = 0; i < 5; i++)
    if (hit(histTab(i), x, y)) {
      histView = i;
      if (i == HV_DAY) histLoadCurve(histTest, histSel);
      return;
    }
  if (!sdOk || histSel == 0) return;
  if (histView != HV_ALL) {
    if (hit(R_HPREV, x, y)) { if (histCanStep(-1)) histGoto(histShift(histSel, histView, -1)); return; }
    if (hit(R_HNEXT, x, y)) { if (histCanStep(1)) histGoto(histShift(histSel, histView, 1)); return; }
  }
  if (hit(R_HLABEL, x, y)) { histSelect(histToday()); return; }      // Tipp auf den Zeitraum: zurueck zu heute
  if (histView != HV_DAY && hit(R_HCHART, x, y)) {
    uint32_t from[31], to[31];
    String lbl[31];
    int sel;
    int n = histSlots(from, to, lbl, sel);
    int px0, px1, py0, py1;
    int sw = histBarGeom(n, px0, px1, py0, py1);
    if (x < px0 || x >= px0 + n * sw) return;
    int i = (x - px0) / sw;
    if (from[i] > histMaxDay() || to[i] < histMinDay()) return;      // Zukunft bzw. vor dem ersten Datentag
    int d = histSel % 100;
    if (histView == HV_WEEK || histView == HV_MONTH) {
      histView = HV_DAY;
      histSelect(from[i]);
    } else if (histView == HV_YEAR) {
      int yy = from[i] / 10000, mm = from[i] / 100 % 100;
      histView = HV_MONTH;
      histGoto(ymd(yy, mm, min(d, daysInMonth(yy, mm))));
    } else {
      int yy = from[i] / 10000, mm = histSel / 100 % 100;
      histView = HV_YEAR;
      histGoto(ymd(yy, mm, min(d, daysInMonth(yy, mm))));
    }
  }
}

// ---------------------------------------------------------------
// Einstellungen > System > SD-Karte
// ---------------------------------------------------------------
static const Rect R_SDMOUNT = { 250, HEAD + 144, 265, 52 };
static const Rect R_SDACT   = { 525, HEAD + 144, 265, 52 };   // Karte formatieren
static const Rect R_SDTMAKE = { 250, HEAD + 220, 265, 52 };
static const Rect R_SDTDEL  = { 525, HEAD + 220, 265, 52 };
static Rect sdShowBtn(int i) { return { 250 + i * 275, HEAD + 296, 265, 52 }; }

static void drawSdPage() {
  useFont(fT);
  text("SD-Karte (Verlauf)", M + 6, HEAD / 2, C_TEXT, ML_DATUM);
  button(R_SAVE, "Fertig", false, C_BTN, C_ACC_GRN, true);
  useFont(fT);
  text("Karte", M + 6, HEAD + 36, C_TEXT, ML_DATUM);
  String st = sdOk ? gbText(SD.totalBytes()) + ", frei " + gbText(SD.totalBytes() - SD.usedBytes())
                   : String(sdEverOk ? "Fehler – bitte neu einbinden" : "keine Karte gefunden");
  fitFont(st, 540, &fT, &fS);
  text(st, 250, HEAD + 36, sdOk ? C_TEXT : C_ACC_ORG, ML_DATUM);
  useFont(fT);
  text("Verlauf", M + 6, HEAD + 90, C_TEXT, ML_DATUM);
  String v;
  if (!sdOk) v = "--";
  else if (histLastDay[0]) v = "letzter Tag " + dateText(histLastDay[0]) + (histCur.day ? ", heute läuft" : "");
  else v = histCur.day ? "erster Tag läuft (ab " + hhmm(histCur.startMin) + " Uhr)" : String("noch leer");
  fitFont(v, 540, &fT, &fS);
  text(v, 250, HEAD + 90, C_TEXT, ML_DATUM);
  if (sdOk && histLastWrite) {
    useFont(fS);
    String w = "Minutenwerte zuletzt geschrieben " + hhmm(histLastWrite - 1) + " Uhr (alle 5 min)";
    if (sdErrCount) w = "Geschrieben " + hhmm(histLastWrite - 1) + " Uhr – Kartenfehler: " + String(sdErrCount) + ", Takt " +
                        String(SD_HZ[sdHz] / 1000000) + " MHz";
    text(w, 250, HEAD + 120, C_DIM, ML_DATUM);
  }
  useFont(fT);
  text("Karte", M + 6, R_SDMOUNT.y + 28, C_TEXT, ML_DATUM);
  button(R_SDMOUNT, sdOk ? "Neu einbinden" : "Karte einbinden", false);
  button(R_SDACT, "Karte formatieren", false, C_BTN_RED);
  text("Testdaten", M + 6, R_SDTMAKE.y + 16, C_TEXT, ML_DATUM);
  useFont(fXS);
  text("01.10.2025 – 03.03.2026", M + 6, R_SDTMAKE.y + 42, C_DIM, ML_DATUM);
  button(R_SDTMAKE, "Testdaten anlegen", false);
  button(R_SDTDEL, "Testdaten löschen", false, C_BTN_RED);
  useFont(fT);
  text("Verlauf zeigt", M + 6, sdShowBtn(0).y + 28, C_TEXT, ML_DATUM);
  button(sdShowBtn(0), "Echte Daten", !histTest);
  button(sdShowBtn(1), "Testdaten", histTest);
  useFont(fXS);
  text("Testdaten liegen getrennt im Ordner verlauf-test – die echten Werte bleiben unberührt.", M + 6, 480 - M - 26,
       C_DIM, BL_DATUM);
  text("Karte nur bei ausgeschaltetem Display entnehmen. Dateien lassen sich am PC mit Excel öffnen.", M + 6,
       480 - M - 4, C_DIM, BL_DATUM);
}

static void sdPageTap(int x, int y) {
  if (hit(R_SAVE, x, y)) { sdPage = false; return; }
  if (hit(R_SDMOUNT, x, y)) {
    showMessage("Binde SD-Karte ein ...");
    if (sdOk) { histFlush(); SD.end(); sdOk = false; }
    toast(sdMount(true) ? "SD-Karte eingebunden" : "Keine SD-Karte gefunden", sdOk ? C_ACC_GRN : C_ACC_ORG, 5000);
    return;
  }
  if (hit(R_SDACT, x, y)) {
    askConfirm(A_SDFORMAT, "SD-Karte formatieren (FAT32)?", "Der Verlauf und ALLE anderen Daten auf der Karte werden gelöscht. Dauert nur wenige Sekunden.");
    return;
  }
  if (hit(R_SDTMAKE, x, y)) {
    if (!sdOk) { toast("Keine SD-Karte", C_ACC_ORG); return; }
    showMessage("Lege Testdaten an ... (dauert etwas)");
    int n = histMakeTest();
    if (n > 0) { histTest = true; toast("Testdaten angelegt (" + String(n) + " Tage) – Verlauf zeigt jetzt Testdaten", C_ACC_GRN, 8000); }
    else toast("Testdaten: Fehler beim Schreiben", C_ACC_ORG, 8000);
    return;
  }
  if (hit(R_SDTDEL, x, y)) {
    if (!sdOk) { toast("Keine SD-Karte", C_ACC_ORG); return; }
    showMessage("Lösche Testdaten ...");
    sdRemoveTree(HIST_TEST_DIR);
    histLastDay[1] = 0;
    histTest = false;
    toast("Testdaten gelöscht", C_ACC_GRN);
    return;
  }
  if (hit(sdShowBtn(0), x, y)) { histTest = false; return; }
  if (hit(sdShowBtn(1), x, y)) {
    if (sdOk && !histLastDay[1]) { toast("Erst Testdaten anlegen", C_ACC_ORG); return; }
    histTest = true;
    return;
  }
}
