# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright (c) 2026 AlPi-BRV – https://github.com/AlPi-BRV/fronius-display
#
# Gehaeuse "Display fuer Fronius" - Version 2 (ohne Schrauben) - CrowPanel 5" (DIS07050H)
# Koordinaten: X Breite, Y Hoehe, Z Tiefe; Z=0 = Sichtseite (liegt beim Druck auf dem Bett).
# Ansicht von hinten (+Z) wie Rueckseitenfoto: USB rechts (+X), SD-Karte unten rechts (-Y).
from build123d import *
import sys

# --- Messwerte ---
PCB_W, PCB_T = 137.44, 1.6
POCKET_W = PCB_W + 1.0        # Tasche Breite (V1 passte)
POCKET_H = 80.5               # Tasche Hoehe (Nutzer 02.01.: 83,2 -> 80,5; Platine ca. 80, 82,24 war mit SD-Karte)
GL_W, GL_H = 120.92, 76.30    # Glas, mittig
T_G = 6.7                     # Glasfront -> Platinenvorderseite
HOLE_DX, HOLE_DY = 130.0, 73.0
USB_Y = 0.0                   # USB-Ausschnitt mittig (Nutzer 02.01.: je 33 mm Abstand zur Platinenkante)
USB_LEN = 80.0 - 2*33.0       # = 14 mm Ausschnitt entlang der kurzen Seite
SD_X_FROM_RIGHT = (16.0, 32.0)      # Ausschnitt 20 mm breit (mit je 2 mm Zugabe)
WIN_L, WIN_R, WIN_SD, WIN_OTHER = 5.5, 5.5, 7.4, 2.3   # Fensterraender im Glas (V1 bestaetigt)

# --- Konstruktion ---
FRONT = 1.2                   # Front duenner (V1: 2,0) -> Knoepfe am Rand besser erreichbar
BEVEL = 2.0                   # Fase am Fenster: so viel groesser an der Sichtseite
WALL = 2.4
INNER = 16.0
R_OUT = 5.0
OW, OH = POCKET_W + 2*WALL, POCKET_H + 2*WALL
SHELL_H = FRONT + INNER
Z_PCB_F = FRONT + T_G
Z_PCB_B = Z_PCB_F + PCB_T
holes = [(sx*HOLE_DX/2, sy*HOLE_DY/2) for sx in (-1, 1) for sy in (-1, 1)]

# Konischer Zapfen: unten (Domoberkante) 2,8 mm, oben 2,0 mm, steht 5 mm hinter der Platine heraus
PIN_R0, PIN_R1 = 1.4, 1.0
PIN_Z0 = Z_PCB_F - 0.15
PIN_Z1 = Z_PCB_B + 5.0
def pin_r(z):
    return PIN_R0 + (PIN_R1 - PIN_R0) * (z - PIN_Z0) / (PIN_Z1 - PIN_Z0)
INTF = 0.10                   # Uebermass Huelse/Zapfen (Durchmesser). Mit 0,1 gedruckt und getestet: Huelsen mit 2-mm-Bohrer von Hand nacharbeiten

def rbox(w, h, d, r):
    return extrude(RectangleRounded(w, h, r), d)

def cone(z0, r0, z1, r1, x=0, y=0):
    return Pos(x, y, z0) * Cone(r0, r1, z1 - z0, align=(Align.CENTER, Align.CENTER, Align.MIN))

def shell():
    s = rbox(OW, OH, SHELL_H, R_OUT)
    s -= Pos(0, 0, FRONT) * rbox(POCKET_W, POCKET_H, SHELL_H, 1.5)
    # Sichtfenster, SD-Seite (breiter Glasrand) bei -Y
    wx0, wx1 = -GL_W/2 + WIN_L, GL_W/2 - WIN_R
    wy0, wy1 = -GL_H/2 + WIN_SD, GL_H/2 - WIN_OTHER
    ww, wh = wx1 - wx0, wy1 - wy0
    cx, cy = (wx0 + wx1)/2, (wy0 + wy1)/2
    win = Pos(cx, cy, 0) * loft([Rectangle(ww + 2*BEVEL, wh + 2*BEVEL),
                                  Pos(0, 0, FRONT) * Rectangle(ww, wh)])
    s -= Pos(0, 0, -0.01) * win
    s -= Pos(cx, cy, FRONT - 0.3) * extrude(Rectangle(ww, wh), 1)
    # Dome + konische Zapfen
    for x, y in holes:
        s += Pos(x, y, FRONT) * Cylinder(3.0, PIN_Z0 - FRONT, align=(Align.CENTER, Align.CENTER, Align.MIN))
        s += cone(PIN_Z0 - 0.01, PIN_R0, PIN_Z1, PIN_R1, x, y)
    # USB rechts
    usb_z = Z_PCB_B + 1.6
    s -= Pos(OW/2 - WALL/2, USB_Y, usb_z) * Box(WALL*3, USB_LEN, 7.5)
    # SD unten rechts: Ausschnitt + Griffmulde aussen
    sx0 = PCB_W/2 - SD_X_FROM_RIGHT[1] - 2.0
    sx1 = PCB_W/2 - SD_X_FROM_RIGHT[0] + 2.0
    sd_z0, sd_z1 = Z_PCB_B - 0.5, Z_PCB_B + 5.0
    s -= Pos((sx0+sx1)/2, -(OH/2 - WALL/2), (sd_z0+sd_z1)/2) * Box(sx1-sx0, WALL*3, sd_z1-sd_z0)
    s -= Pos((sx0+sx1)/2, -OH/2 - 4.0, (sd_z0+sd_z1)/2) * Cylinder(8.0, sd_z1-sd_z0+3,
                                                                  rotation=(0, 0, 0))
    # Lueftung oben/unten, ohne den SD-Bereich
    for sy in (-1, 1):
        for i in range(-4, 5):
            x = i*12
            if sy < 0 and sx0 - 5 < x < sx1 + 5:
                continue
            s -= Pos(x, sy*(OH/2 - WALL/2), SHELL_H - 5) * Box(7, WALL*3, 1.6)
    return s

# Schwalbenschwanz: Feder schmal am Traeger (DT_B), aussen breit (DT_T)
DT_B, DT_T, DT_H = 18.0, 25.0, 4.0
C = 0.3
CH_N, CH_W, CH_D = DT_B + 2*C, DT_T + 2*C, DT_H + 0.4
LID = CH_D + 2.1              # Deckel mit Nut

def lid():
    # Z=0 Aussenseite (Druckbett), Z=LID Innenseite
    d = rbox(OW, OH, LID, R_OUT)
    # Nut ueber die ganze Hoehe, offen an beiden Enden (Geraet drehbar)
    prof = Polyline((-CH_N/2, -0.01), (CH_N/2, -0.01), (CH_W/2, CH_D), (-CH_W/2, CH_D), close=True)
    d -= extrude(Plane.XZ * make_face(prof), OH, both=True)
    # Zentrierlippe
    lip = rbox(POCKET_W - 0.4, POCKET_H - 0.4, 1.5, 1.3) - rbox(POCKET_W - 3.6, POCKET_H - 3.6, 1.5, 1.0)
    d += Pos(0, 0, LID) * lip
    # Abstandshalter mit konischer Huelse
    so_len = SHELL_H - Z_PCB_B          # Deckelinnenseite -> Platinenrueckseite
    for x, y in holes:
        d += Pos(x, y, LID) * Cylinder(3.2, so_len, align=(Align.CENTER, Align.CENTER, Align.MIN))
        # Huelse: Schale-Z -> Deckel-Z: zl = LID + (SHELL_H - zs)
        zs0, zs1 = Z_PCB_B, PIN_Z1 + 0.6
        r0 = pin_r(zs0) - INTF/2
        r1 = pin_r(zs1) - INTF/2
        zl0 = LID + (SHELL_H - zs1)
        zl1 = LID + so_len + 0.01
        d -= cone(zl0, r1, zl1, r0, x, y)
        # Einfuehrfase
        d -= cone(zl1 - 0.6, r0, zl1 + 0.01, r0 + 0.5, x, y)
    # Lueftungsschlitze, neben der Nut
    for sy in (-1, 1):
        for i in (-3, -2, 2, 3):
            d -= Pos(i*13, sy*(OH/2 - 14), -1) * Box(3, 18, 30)
    return d

# --- Traeger mit Feder (Wandplatte / Staender) ---
SL_W, SL_L, SL_T = 40.0, 60.0, 5.0
STOP_H, STOP_D = 6.0, 12.0     # Auflage unten: Hoehe, Tiefe nach vorn

def carrier(screws=True, ext=0.0):
    # lokal: X Breite, Y laengs (0 unten .. SL_L), Z: Vorderseite 0, Rueckseite -SL_T
    b = Pos(0, (SL_L - ext)/2, -SL_T/2) * Box(SL_W, SL_L + ext, SL_T)
    b = fillet(b.edges().filter_by(Axis.Y), 2)
    # Auflage unten
    blk = Pos(0, (STOP_H - ext)/2, STOP_D/2 - 0.01) * Box(SL_W, STOP_H + ext, STOP_D)
    b += blk
    # Feder
    prof = Polyline((-DT_B/2, -0.01), (DT_B/2, -0.01), (DT_T/2, DT_H), (-DT_T/2, DT_H), close=True)
    rail = extrude(Plane.XZ * make_face(prof), -(SL_L - STOP_H))
    rail = Pos(0, STOP_H, 0) * rail
    # Fase oben zum Einfaedeln
    rail -= Pos(0, SL_L, DT_H) * Rot(45, 0, 0) * Box(DT_T + 4, 3, 3)
    b += rail
    if screws:
        for y in (STOP_H + 12, SL_L - 10):
            b -= Pos(0, y, -SL_T - 1) * Cylinder(2.2, 30, align=(Align.CENTER, Align.CENTER, Align.MIN))
            b -= Pos(0, y, DT_H + 0.01) * Cone(2.2, 4.4, 2.2, align=(Align.CENTER, Align.CENTER, Align.MAX))
    return b

def wallplate():
    return Pos(0, 0, SL_T) * carrier(True)

TILT = 15
def stand():
    s = carrier(False, ext=12)
    s = Rot(90, 0, 0) * s
    s = Rot(-TILT, 0, 0) * s
    s = Pos(0, 0, 2.5) * s
    base = Pos(0, -4, 2) * Box(70, 62, 4)
    base = fillet(base.edges().filter_by(Axis.Z), 6)
    prof = Polyline((1, 3), (5 + 46*0.268, 50), (26, 3), close=True)
    g = extrude(Plane.YZ * make_face(prof), 3, both=True)
    st = s + base
    for x in (-13, 13):
        st += Pos(x, 0, 0) * g
    st = st & Pos(0, 0, 60) * Box(200, 200, 120)
    return st

# --- Passtest Zapfen/Huelse ---
def pin_test():
    parts = []
    for k, intf in enumerate((0.0, 0.1, 0.2)):
        x = (k - 1) * 14
        # Unterteil: Dom + Zapfen (Hoehen wie im Gehaeuse, ab Domfuss)
        base = Pos(x, 0, 0) * Cylinder(4.5, 2.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        base += Pos(x, 0, 2.0) * Cylinder(3.0, PIN_Z0 - FRONT, align=(Align.CENTER, Align.CENTER, Align.MIN))
        zoff = 2.0 - FRONT
        base += cone(PIN_Z0 + zoff - 0.01, PIN_R0, PIN_Z1 + zoff, PIN_R1, x, 0)
        # Markierung: k+1 Kerben am Sockel
        for m in range(k + 1):
            base -= Pos(x - 2 + m*2, -4.5, 1.0) * Box(0.8, 2.0, 3)
        parts.append(base)
        # Oberteil: Stueck Abstandshalter mit Huelse (liegt daneben, Huelse nach oben)
        so_len = SHELL_H - Z_PCB_B
        cap = Pos(x, 16, 0) * Cylinder(3.2, so_len + 2.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        cap += Pos(x, 16, 0) * Cylinder(4.5, 2.0, align=(Align.CENTER, Align.CENTER, Align.MIN))
        r0 = pin_r(Z_PCB_B) - intf/2
        r1 = pin_r(PIN_Z1 + 0.6) - intf/2
        top = so_len + 2.0
        depth = PIN_Z1 + 0.6 - Z_PCB_B
        cap -= cone(top - depth, r1, top + 0.01, r0, x, 16)
        cap -= cone(top - 0.6, r0, top + 0.01, r0 + 0.5, x, 16)
        for m in range(k + 1):
            cap -= Pos(x - 2 + m*2, 16 + 4.5, 1.0) * Box(0.8, 2.0, 3)
        parts.append(cap)
    # Platinen-Ersatz zum Pruefen der Auflage: Plaettchen 1,6 mm mit 3,0-mm-Loch
    plate = Pos(0, -14, 0) * Box(40, 8, PCB_T, align=(Align.CENTER, Align.CENTER, Align.MIN))
    for k in range(3):
        plate -= Pos((k - 1) * 14, -14, -1) * Cylinder(1.5, 5, align=(Align.CENTER, Align.CENTER, Align.MIN))
    parts.append(plate)
    out = parts[0]
    for p in parts[1:]:
        out += p
    return out

if __name__ == "__main__":
    # Aufruf: python3 gehaeuse-5zoll.py <Zielordner>   (braucht: pip install build123d)
    out = sys.argv[1] if len(sys.argv) > 1 else "."
    export_stl(shell(), f"{out}/5zoll-schale.stl")
    export_stl(lid(), f"{out}/5zoll-deckel.stl")
    export_stl(wallplate(), f"{out}/wandplatte.stl")
    export_stl(stand(), f"{out}/staender.stl")
    export_stl(pin_test(), f"{out}/passtest-zapfen.stl")
    print("Aussen", round(OW, 2), "x", round(OH, 2), "x", round(SHELL_H + LID, 2))
    print("Platine vorn/hinten z", Z_PCB_F, Z_PCB_B, "Zapfen bis", PIN_Z1, "Deckel innen", SHELL_H,
          "Zapfen an Platine Ø", round(2*pin_r(Z_PCB_F), 2), "-", round(2*pin_r(Z_PCB_B), 2))
