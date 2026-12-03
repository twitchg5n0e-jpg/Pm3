"""Linienerkennung und Backtracking trainieren (ohne Handy, ohne Pi).

Die Linienerkennung (LineDetection/main.py) ist kein neuronales Netz, sondern eine Kette fester Regeln:
Schwelle, Flaechen, Paarwahl, Nachmessung und das Backtracking ueber die Schwellen (search_pair: streng
anfangen, ein gefundenes Paar mit einer Nachbarschwelle bestaetigen, sonst die naechste Schwelle). Jede Regel
hat Zahlen in LineDetection/config.py. Trainieren heisst hier: diese Zahlen so waehlen, dass auf moeglichst
vielen Bildern das richtige Paar gefunden wird, fast nie ein falsches, und das Backtracking moeglichst wenige
Schwellen durchrechnen muss (Rechenzeit auf dem Pi).

Trainingsbilder: entzerrte Bilder wie aus webserver/kamera.py (900 x 900, 10 px/mm, Marker in den Ecken),
jedes zufaellig zusammengesetzt: Probe 4 mm (Typ 5A), 10 mm (Typ 1A/1B) oder anders breit, hell mit dunklen
oder dunkel mit hellen Strichen, Strich 0.5 bis 2 mm dick, Abstand 10 bis 60 mm, bunte Probe und bunter
Hintergrund, Schlagschatten, Klemmen, Schichtlinien des Drucks, glaenzende Stellen, Massstab-Striche neben der
Probe, Licht-Verlauf, Unschaerfe, Rauschen und JPEG. Jedes 7. Bild hat kein gueltiges Paar (nur ein oder kein
Strich). Die Striche werden als Formel gerechnet, darum ist der wahre Abstand exakt bekannt. Wie im Betrieb ist
die Farbe der Probe bekannt (am Handy gewaehlt), gesucht wird also nur in dieser Kontrastart.

Ablauf:
  1. Training: Fuer jeden Parameter in SUCHRAUM werden alle Kandidaten auf den Trainingsbildern bewertet. Der
     beste wird uebernommen, wenn er den Verlust senkt UND die echten Fotos weiterhin stimmen: Sollwerte aus
     LineDetection/test_messung.py, Handyfotos aus tests/fotos_marker.py und die Testvorlage
     (tests/testvorlage.png) wie vom Handy, die mit der richtigen Farbe das Paar zeigen muss und mit der
     falschen gar keins. Das wird wiederholt, bis sich in einer Runde nichts mehr verbessert.
  2. Gegenprobe: Jede Aenderung wird einzeln wieder zurueckgenommen und auf einem zweiten Satz Bilder
     bewertet, den das Training nie gesehen hat. Hilft sie dort nicht, bleibt der alte Wert. (Sonst passen
     die Werte nur zu den eigenen Trainingsbildern; beim ersten Training traf das z. B. die Gewichte der
     Paarbewertung.)
  3. Ergebnis: vorher / nachher auf dem zweiten Satz und die neuen Werte fuer config.py.

Verlust pro Bild: verpasstes Paar 1, falsches Paar 2, Paar in einem Bild ohne Paar (Fehlalarm) 1. Dazu kommen
0.003 pro durchgerechneter Schwelle und 0.003 pro um mittlerem Messfehler.

--verfolgung: Dasselbe fuer die TRACK_*-Werte (Verfolgung von Bild zu Bild waehrend des Tests). Statt Einzelbildern
nachgestellte Zugversuche: je Satz 160 Folgen aus 30 Bildern, in denen die Probe bis 5 % gedehnt wird, mit
Kamera-Zittern (Bruchteile eines Pixels), Flackern, neuem Rauschen und JPEG in jedem Bild. Wie am Handy: im ersten
Bild suchen und bestaetigen, dann verfolgen. Verlust: Anteil verlorener Bilder; ein Bild mehr als 0.1 mm daneben
zaehlt wie 20 verlorene. Schranke: die Verfolgung der Testbilder in LineDetection/test_messung.py.

Aufruf:  python tests/linien_training.py              (Training, mit 8 Kernen etwa 1 bis 2 Stunden)
         python tests/linien_training.py --verfolgung (Verfolgung trainieren, etwa 30 min)
         python tests/linien_training.py --bewerten   (nur LineDetection/config.py bewerten, ca. 1 min)
         python tests/linien_training.py --probelauf  (wenige Bilder, 3 Parameter: prueft in 2 min, ob alles laeuft)
         python tests/linien_training.py --bilder     (speichert Beispiele der Trainingsbilder)
--bewerten und --probelauf gehen auch zusammen mit --verfolgung.
Die gefundenen Werte stehen am Ende in der Ausgabe und werden von Hand in LineDetection/config.py eingetragen.
Danach LineDetection/test_messung.py, tests/fotos_marker.py und tests/optik_genauigkeit.py laufen lassen.
"""
import colorsys
import contextlib
import io
import json
import math
import multiprocessing
import os
import pathlib
import sys
import tempfile
import time

import cv2
import numpy as np

ORDNER = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ORDNER / "LineDetection"))
sys.path.insert(0, str(ORDNER / "webserver"))
sys.path.insert(0, str(ORDNER / "tests"))
import config            # noqa: E402
import main as linien    # noqa: E402  (LineDetection/main.py)
import kamera            # noqa: E402

PX = kamera.PIXEL_PRO_MM
GROESSE = kamera.ZIEL_GROESSE

ANZAHL_BILDER = 400            # je Satz (Training und Validierung)
STARTWERT_TRAINING = 1000      # Zufallszahlen: Bild i des Trainingssatzes kommt aus Startwert 1000 + i
STARTWERT_VALIDIERUNG = 50000
NEGATIV_JEDES = 7              # jedes 7. Bild ohne gueltiges Paar
TOLERANZ_PX = 1.0              # weiter weg = falsches Paar (0.1 mm)
MINDEST_GEWINN = 0.003         # so viel muss der Verlust sinken (etwa ein Bild), sonst bleibt der alte Wert
PROZESSE = os.cpu_count() or 4

FOLGEN = 160                   # --verfolgung: nachgestellte Zugversuche je Satz
FOLGE_BILDER = 30              # Bilder je Zugversuch
FOLGE_DEHNUNG = 0.05           # Dehnung im letzten Bild (PLA bricht bei etwa 3 %)

# Kandidaten je Parameter, links und rechts der trainierten Werte in config.py. Listen sind die Schwellen des
# Backtrackings (in dieser Reihenfolge probiert).
SUCHRAUM = [
    # Backtracking
    ("THRESHOLD_FACTORS", [[0.2, 0.3, 0.4, 0.5], [0.2, 0.3, 0.4], [0.25, 0.4], [0.2, 0.35, 0.5], [0.15, 0.3],
                           [0.2, 0.4, 0.6], [0.2]]),
    ("LOCAL_THRESHOLD_FACTORS", [[0.5, 0.65, 0.8], [0.6, 0.75, 0.85], [0.6, 0.75, 0.9, 0.95], [0.65, 0.8, 0.9],
                                 [0.5, 0.65, 0.8, 0.9], [0.6, 0.8], [0.7, 0.85]]),
    ("CONFIRM_STEP", [0.0, 0.03, 0.075, 0.1]),
    ("CONFIRM_SMALL_STEP", [0.025, 0.05]),
    ("CONFIRM_TOLERANCE", [0.002, 0.005, 0.01]),
    ("MIN_CORE_RATIO", [0.0, 0.02, 0.1, 0.2]),
    ("LOCAL_KERNEL_RATIO", [0.02, 0.0225, 0.0275, 0.03, 0.05]),
    ("LOCAL_MIN_BACKGROUND", [0, 15, 50]),
    # Flaechen und Linien
    ("MIN_ELONGATION", [1.25, 1.75, 2.0, 2.5]),
    ("MIN_STRAIGHTNESS", [0.25, 0.3, 0.5]),
    ("MIN_SIDE_CONTRAST", [0.0, 0.3, 0.7]),
    ("MIN_LINE_LENGTH_RATIO", [0.01, 0.02]),
    ("MIN_COMPONENT_AREA_RATIO", [0.00001, 0.00004]),
    ("MAX_COMPONENT_AREA_RATIO", [0.02, 0.1]),
    ("MAX_COMPONENT_BOX_RATIO", [0.25, 0.75]),
    ("MAX_THIN_PART_RATIO", [0.01, 0.03]),
    ("MIN_RELATIVE_AREA", [0.0, 0.02, 0.1, 0.2]),
    # Paarwahl
    # MAX_ANGLE_DIFFERENCE fehlt mit Absicht: Es gilt auch beim Verfolgen, und groessere Werte liessen dort
    # Bilder danebenliegen (siehe config.py). Das sieht dieses Training nicht.
    ("SHORT_LINE_ELONGATION", [0.0, 3.0, 5.0]),
    ("MAX_LENGTH_DIFFERENCE", [0.4, 0.6]),
    ("MAX_THICKNESS_DIFFERENCE", [0.4, 0.5, 0.7]),
    ("MIN_OVERLAP_RATIO", [0.2, 0.4, 0.5]),
    ("ANGLE_WEIGHT", [0.3, 0.5]),
    ("LENGTH_WEIGHT", [0.0, 0.2]),
    ("THICKNESS_WEIGHT", [0.1, 0.3]),
    ("OVERLAP_WEIGHT", [0.2, 0.4]),
    ("THIN_PAIR_WEIGHT", [0.5, 1.0, 3.0]),
    ("MAX_PAIR_SCORE", [0.6, 0.8]),
    # Nachmessung
    ("REFINE_MIN_GOOD_RATIO", [0.4, 0.6]),
    ("REFINE_EDGE_TOLERANCE", [0.03, 0.08]),
    ("REFINE_SMOOTH_RATIO", [0.2, 0.5]),
    ("REFINE_MAX_BAND_LEVEL", [0.6, 0.8]),
    ("REFINE_PASSES", [1, 3]),
    ("REFINE_SURROUND_RATIO", [0.5, 1.0]),
    ("REFINE_END_MARGIN", [0.05, 0.15]),
]

# --verfolgung: Kandidaten fuer die Werte der Verfolgung von Bild zu Bild
SUCHRAUM_VERFOLGUNG = [
    ("TRACK_MAX_CHANGE", [0.35, 0.65, 0.8]),
    ("TRACK_CLOSE_RATIO", [0.25, 0.5]),
    ("TRACK_SEARCH_RATIOS", [[0.5, 1.0, 2.0], [0.15, 0.5, 2.0], [0.25, 1.0], [0.25, 0.5, 1.0]]),
    ("TRACK_THRESHOLD_LEVEL", [0.0, 0.1, 0.25]),
    ("TRACK_MAX_DISTANCE_CHANGE", [0.03, 0.08]),
    ("TRACK_MAX_LOST_FRAMES", [0, 2, 5]),
    ("TRACK_RELOCK_DISTANCE_CHANGE", [0.02, 0.1]),
]

# Die Gewichte der Paarbewertung ergeben zusammen 1 (siehe config.py)
GEWICHTE = ["ANGLE_WEIGHT", "LENGTH_WEIGHT", "THICKNESS_WEIGHT", "OVERLAP_WEIGHT"]

# Werte aus config.py, wie sie beim Start sind (das Training aendert nur Kopien davon)
STANDARD = {name: getattr(config, name) for name in dir(config) if name.isupper()}

# Wie im Webserver (webserver/linienmessung.py), nur zeigen die Trainingsbilder das ganze Marker-Quadrat: darum
# die Marker-Ecken gesperrt (im Ausschnitt des Webservers liegt kein Marker). Die Kontrastart kommt pro Bild aus
# der Farbe der Probe (_bild_bewerten).
_ECKE = kamera.ARUCO_GROESSE_MM / kamera.AUSSEN_MM
LIVE = {
    "PRINT_DETAILS": False,
    "MM_PER_PIXEL": 1 / PX,
    "REFERENCE_SIZE": GROESSE,
    "IGNORE_REGIONS": [(0, 0, _ECKE, _ECKE), (1 - _ECKE, 0, 1, _ECKE),
                       (0, 1 - _ECKE, _ECKE, 1), (1 - _ECKE, 1 - _ECKE, 1, 1)],
}


# ===================== Trainingsbilder =====================

# Fehlerfunktion als Tabelle (wie in optik_genauigkeit.py: Pixel fuer Pixel mit math.erf waere zu langsam)
_TABELLE_X = np.linspace(-6.0, 6.0, 24001)
_TABELLE_Y = np.array([math.erf(wert) for wert in _TABELLE_X])
_ZEILE, _SPALTE = np.mgrid[0:GROESSE, 0:GROESSE].astype(np.float64)


def _anteil(lage, halbe_breite, sigma=0.29):
    """Wie stark ein Streifen der Breite 2 * halbe_breite jedes Pixel bedeckt (0..1). sigma = 0.29 Pixel
    entspricht der Flaeche eines Pixels; die Unschaerfe der Kamera kommt danach fuer das ganze Bild dazu."""
    wurzel = math.sqrt(2.0) * sigma
    return 0.5 * (np.interp((lage + halbe_breite) / wurzel, _TABELLE_X, _TABELLE_Y)
                  - np.interp((lage - halbe_breite) / wurzel, _TABELLE_X, _TABELLE_Y))


def _marker_bild():
    """Die vier ArUco-Marker in den Bildecken (wie im entzerrten Bild), sonst -1."""
    bild = np.full((GROESSE, GROESSE), -1.0)
    seite = kamera.ARUCO_GROESSE_MM * PX
    woerterbuch = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_5X5_50)
    for nummer, (x, y) in enumerate(((0, 0), (1, 0), (0, 1), (1, 1))):
        marker = cv2.aruco.generateImageMarker(woerterbuch, nummer, seite).astype(np.float64)
        x0, y0 = x * (GROESSE - seite), y * (GROESSE - seite)
        bild[y0:y0 + seite, x0:x0 + seite] = marker
    return bild


_MARKER = _marker_bild()


def _farbe(zufall, hell, bunt=0.4):
    """BGR-Farbe, deren hellster Kanal hell ist; mit der Wahrscheinlichkeit bunt eine bunte."""
    if zufall.random() >= bunt:
        return np.full(3, hell)
    rot, gruen, blau = colorsys.hsv_to_rgb(zufall.random(), zufall.uniform(0.2, 0.7), 1.0)
    return hell * np.array([blau, gruen, rot])


def _malen(bild, bedeckt, farbe):
    """Farbe (3 Werte oder ein ganzes Bild) mit der Bedeckung 0..1 ins Bild mischen."""
    bedeckt = bedeckt[..., None]
    return bild * (1 - bedeckt) + np.asarray(farbe) * bedeckt


def _glatte_kurve(zufall, amplitude, laenge):
    """Langsam veraenderliche Zufallsfunktion entlang eines Strichs (wellige Kante von Hand)."""
    stellen = np.linspace(-laenge / 2 - 1, laenge / 2 + 1, 6)
    werte = zufall.normal(0, amplitude, len(stellen))
    return lambda t: np.interp(t, stellen, werte)


def szene(zufall, ohne_paar=False, dehnung=0.0):
    """Ein Trainingsbild (900 x 900, BGR) und seine Beschriftung.

    dehnung: die Striche liegen um diesen Anteil weiter auseinander (gedehnte Probe, sonst gleiches Bild).
    Rueckgabe: (bild, info) mit info["abstand_px"] = wahrer Abstand der Mittelachsen wie in
    calculate_distance (None, wenn das Bild kein gueltiges Paar hat), info["art"] = Kontrastart.
    """
    art = "BLACK_ON_WHITE" if zufall.random() < 0.5 else "WHITE_ON_BLACK"

    auswahl = zufall.random()
    probe_mm = 4.0 if auswahl < 0.35 else 10.0 if auswahl < 0.6 else zufall.uniform(5.0, 15.0)
    probe_mm *= zufall.uniform(0.97, 1.03)
    strich_mm = min(zufall.uniform(0.5, 2.0), 0.4 * probe_mm)
    l0_mm = zufall.uniform(10.0, 60.0)
    info = {"art": art, "probe_mm": probe_mm, "strich_mm": strich_mm, "l0_mm": l0_mm}

    # Probe durch die Bildmitte: meist senkrecht (Striche waagrecht), manchmal waagrecht, leicht gedreht
    probe_winkel = (0.0 if zufall.random() < 0.75 else 90.0) + zufall.uniform(-5.0, 5.0)
    mitte = GROESSE / 2 + zufall.uniform(-3, 3, 2) * PX
    w = math.radians(probe_winkel)
    quer = np.array([math.cos(w), math.sin(w)])      # Richtung der Striche (quer zur Probe)
    laengs = np.array([-math.sin(w), math.cos(w)])   # Zugrichtung
    dx, dy = _SPALTE - mitte[0], _ZEILE - mitte[1]
    q_probe = dx * quer[0] + dy * quer[1]            # Abstand von der Probenachse
    l_probe = dx * laengs[0] + dy * laengs[1]

    if art == "BLACK_ON_WHITE":
        probe_hell, strich_hell = zufall.uniform(140, 240), zufall.uniform(10, 70)
    else:
        probe_hell, strich_hell = zufall.uniform(15, 90), zufall.uniform(180, 250)
    kontrast = zufall.uniform(0.40, 1.0)
    strich_hell = probe_hell + (strich_hell - probe_hell) * kontrast
    hintergrund = zufall.uniform(10, 245)
    info.update(kontrast=kontrast, hintergrund=hintergrund)

    bild = np.empty((GROESSE, GROESSE, 3))
    bild[:] = _farbe(zufall, hintergrund)

    if zufall.random() < 0.5:                        # unruhiger Hintergrund
        for _ in range(zufall.integers(3, 12)):
            x0, y0 = zufall.uniform(0, GROESSE, 2)
            breite, hoehe = zufall.uniform(10, 250, 2)
            cv2.rectangle(bild, (int(x0), int(y0)), (int(x0 + breite), int(y0 + hoehe)),
                          _farbe(zufall, zufall.uniform(0, 255)).tolist(), -1)
        info["unruhig"] = True

    if zufall.random() < 0.3:                        # Massstab neben der Probe: duenne parallele Striche
        dicke = zufall.uniform(0.15, 0.4) * strich_mm * PX
        anzahl = zufall.integers(2, 8)
        start = zufall.uniform(-40, 40) * PX
        teilung = zufall.uniform(1.0, 8.0) * PX
        seite = 1 if zufall.random() < 0.5 else -1
        laenge = zufall.uniform(2, 12) * PX
        versatz = seite * (probe_mm / 2 * PX + zufall.uniform(2, 15) * PX + laenge / 2)
        farbe = _farbe(zufall, zufall.uniform(0, 255))
        for i in range(anzahl):
            dw = math.radians(zufall.uniform(-1, 1))
            q, l = q_probe - versatz, l_probe - (start + i * teilung)
            bedeckt = (_anteil(q * math.cos(dw) + l * math.sin(dw), laenge / 2)
                       * _anteil(-q * math.sin(dw) + l * math.cos(dw), dicke / 2))
            bild = _malen(bild, bedeckt, farbe)
        info["massstab"] = True

    if zufall.random() < 0.5:                        # Schlagschatten der Probe (hartes Seitenlicht)
        breite = zufall.uniform(0.5, 3.0) * PX
        seite = 1 if zufall.random() < 0.5 else -1
        faktor = zufall.uniform(0.3, 0.8)
        schatten = _anteil(q_probe - seite * (probe_mm / 2 * PX + breite / 2), breite / 2)
        bild = bild * (1 - schatten * (1 - faktor))[..., None]
        info["schatten"] = True

    if zufall.random() < 0.4:                        # Klemmen an beiden Enden, jenseits der Striche
        farbe = _farbe(zufall, zufall.uniform(20, 220), 0.2)
        breite = probe_mm * PX + zufall.uniform(10, 40) * PX
        for vorzeichen in (-1, 1):
            beginn = l0_mm / 2 * PX + zufall.uniform(5, 15) * PX
            bild = _malen(bild, _anteil(q_probe, breite / 2) * (vorzeichen * l_probe > beginn), farbe)
        info["klemmen"] = True

    auf_probe = _anteil(q_probe, probe_mm / 2 * PX)
    probe = np.empty_like(bild)
    probe[:] = _farbe(zufall, probe_hell, 0.5)
    if zufall.random() < 0.6:                        # Schichtlinien der gedruckten Probe
        periode = zufall.uniform(3, 8)
        tw = math.radians(zufall.choice([0, 45, 90, -45]) + probe_winkel + zufall.uniform(-3, 3))
        welle = zufall.uniform(1, 8) * np.sin(2 * np.pi * (dx * math.cos(tw) + dy * math.sin(tw)) / periode)
        probe = probe + welle[..., None]
    bild = _malen(bild, auf_probe, probe)

    # Die Striche: schwarz bzw. weiss (README), nur auf der Probe, Kanten leicht wellig
    anzahl = int(zufall.integers(0, 2)) if ohne_paar else 2
    zentren, richtungen = [], []
    for nummer in range(anzahl):
        vorzeichen = (-1 if nummer == 0 else 1) if anzahl == 2 else zufall.choice([-1, 1])
        winkel = math.radians(probe_winkel + zufall.uniform(-0.75, 0.75))
        richtung = np.array([math.cos(winkel), math.sin(winkel)])
        normale = np.array([-math.sin(winkel), math.cos(winkel)])
        laenge = probe_mm * PX * (1.0 if zufall.random() < 0.4 else zufall.uniform(0.55, 0.95))
        verschiebung = (probe_mm * PX - laenge) / 2 * zufall.uniform(-1, 1)
        zentrum = mitte + quer * verschiebung + laengs * vorzeichen * l0_mm / 2 * PX * (1 + dehnung)
        sx, sy = _SPALTE - zentrum[0], _ZEILE - zentrum[1]
        t = sx * richtung[0] + sy * richtung[1]
        q = sx * normale[0] + sy * normale[1]
        halb = strich_mm / 2 * PX
        wellig = _glatte_kurve(zufall, zufall.uniform(0, 0.04) * 2 * halb, laenge)
        dicker = _glatte_kurve(zufall, zufall.uniform(0, 0.06) * halb, laenge)
        bedeckt = _anteil(t, laenge / 2) * _anteil(q - wellig(t), halb + dicker(t)) * auf_probe
        farbe = np.empty_like(bild)
        farbe[:] = strich_hell
        if zufall.random() < 0.3:                    # glaenzende Stellen auf dem Strich
            glanz = np.zeros_like(bedeckt)
            for _ in range(zufall.integers(1, 6)):
                gt = zufall.uniform(-laenge / 2, laenge / 2)
                gq = zufall.uniform(-halb, halb) * 0.5
                groesse = zufall.uniform(0.3, 1.2) * halb
                glanz += zufall.uniform(0.2, 0.6) * np.exp(-((t - gt) ** 2 + (q - gq) ** 2) / (2 * groesse ** 2))
            farbe = farbe + (probe - farbe) * np.minimum(glanz, 0.9)[..., None]
            info["glanz"] = True
        bild = _malen(bild, bedeckt, farbe)

        # Wahre Mittelachse: Gerade durch die Mitte des gezeichneten (welligen) Bands
        stellen = np.linspace(-laenge / 2, laenge / 2, 200)
        steigung, achse = np.polyfit(stellen, wellig(stellen), 1)
        zentren.append(zentrum + normale * achse)
        richtung = richtung + normale * steigung
        richtungen.append(richtung / np.linalg.norm(richtung))

    marker = _MARKER * zufall.uniform(0.8, 1.0) + zufall.uniform(0, 30)
    bild = np.where((_MARKER >= 0)[..., None], marker[..., None], bild)

    # Licht: Verlauf und Vignette, dann Kamera: Unschaerfe, Rauschen, JPEG
    verlauf, vw = zufall.uniform(0, 0.5), zufall.uniform(0, 2 * np.pi)
    licht = 1 + verlauf * (dx * math.cos(vw) + dy * math.sin(vw)) / GROESSE
    licht *= 1 - zufall.uniform(0, 0.3) * (dx ** 2 + dy ** 2) / (GROESSE / 2) ** 2 / 2
    bild = cv2.GaussianBlur(bild * licht[..., None], (0, 0), zufall.uniform(0.4, 2.0))
    bild = np.clip(bild + zufall.normal(0, zufall.uniform(1.0, 10.0), bild.shape), 0, 255).astype(np.uint8)
    if zufall.random() < 0.7:
        qualitaet = int(zufall.integers(60, 96))
        bild = cv2.imdecode(cv2.imencode(".jpg", bild, [cv2.IMWRITE_JPEG_QUALITY, qualitaet])[1],
                            cv2.IMREAD_COLOR)

    info["abstand_px"] = None
    if len(zentren) == 2:
        # wie calculate_distance: senkrecht zur mittleren Richtung beider Striche
        richtung = richtungen[0] + np.sign(np.dot(*richtungen)) * richtungen[1]
        normale = np.array([-richtung[1], richtung[0]]) / np.linalg.norm(richtung)
        info["abstand_px"] = abs(float(np.dot(zentren[1] - zentren[0], normale)))
    return bild, info


def _szene_nummer(startwert, nummer):
    return szene(np.random.default_rng(startwert + nummer), ohne_paar=nummer % NEGATIV_JEDES == NEGATIV_JEDES - 1)


# ===================== Bewertung (laeuft in mehreren Prozessen) =====================

_SAETZE = {}                                     # je Prozess: Datei -> (Bilder, Beschriftungen)
_ZAEHLER = {"schwellen": 0}


def _vorbereiten():
    """Im Prozess einmal: OpenCV auf einen Kern (die Prozesse laufen parallel), Schwellen zaehlen."""
    cv2.setNumThreads(1)
    find_pair = linien.find_pair

    def gezaehlt(image, threshold_factor, cache):
        if threshold_factor not in cache["pairs"]:
            _ZAEHLER["schwellen"] += 1
        return find_pair(image, threshold_factor, cache)

    linien.find_pair = gezaehlt


def _setzen(einstellung, extra=LIVE):
    """config.py auf die Standardwerte, dann die Einstellung und extra darueber."""
    for name, wert in {**STANDARD, **einstellung, **extra}.items():
        setattr(config, name, wert)


def _erzeugen(aufgabe):
    datei, startwert, nummer = aufgabe
    bild, info = _szene_nummer(startwert, nummer)
    bilder = np.load(datei, mmap_mode="r+")
    bilder[nummer] = bild
    bilder.flush()
    return info


def _bild_bewerten(aufgabe):
    einstellung, datei, nummer = aufgabe
    if datei not in _SAETZE:
        _SAETZE[datei] = (np.load(datei, mmap_mode="r"), np.load(datei + ".info.npy", allow_pickle=True))
    bilder, infos = _SAETZE[datei]
    _setzen(einstellung)
    config.MODE = infos[nummer]["art"]          # Farbe der Probe, am Handy gewaehlt
    _ZAEHLER["schwellen"] = 0
    start = time.perf_counter()
    with contextlib.redirect_stdout(io.StringIO()):
        paar, abstand = linien.process_image(np.array(bilder[nummer]))
    ergebnis = {"zeit": time.perf_counter() - start, "schwellen": _ZAEHLER["schwellen"],
                "wahr": infos[nummer]["abstand_px"], "gefunden": paar is not None}
    if paar is not None:
        ergebnis["fehler"] = None if ergebnis["wahr"] is None else float(abstand) - ergebnis["wahr"]
    return ergebnis


def zusammenfassen(ergebnisse):
    mit_paar = [e for e in ergebnisse if e["wahr"] is not None]
    richtig = [e for e in mit_paar if e["gefunden"] and abs(e["fehler"]) <= TOLERANZ_PX]
    fehler_um = np.abs([e["fehler"] for e in richtig]) * 1000 / PX if richtig else np.array([np.nan])
    return {
        "bilder": len(ergebnisse),
        "mit_paar": len(mit_paar),
        "richtig": len(richtig),
        "falsch": sum(1 for e in mit_paar if e["gefunden"] and abs(e["fehler"]) > TOLERANZ_PX),
        "verpasst": sum(1 for e in mit_paar if not e["gefunden"]),
        "fehlalarm": sum(1 for e in ergebnisse if e["wahr"] is None and e["gefunden"]),
        "fehler_um": float(np.median(fehler_um)),
        "fehler_p90_um": float(np.percentile(fehler_um, 90)),
        "schwellen": float(np.mean([e["schwellen"] for e in ergebnisse])),
        "zeit_ms": float(np.mean([e["zeit"] for e in ergebnisse]) * 1000),
    }


def verlust(z):
    """Kleiner = besser (siehe oben)."""
    fehler = z["verpasst"] + 2 * z["falsch"] + z["fehlalarm"]
    return fehler / z["bilder"] + 0.003 * z["schwellen"] + 0.003 * z["fehler_um"]


def zeile(name, z):
    return (f"{name:34s} richtig {z['richtig']:3d}/{z['mit_paar']:<3d}  falsch {z['falsch']:3d}  "
            f"verpasst {z['verpasst']:3d}  Fehlalarm {z['fehlalarm']:2d}/{z['bilder'] - z['mit_paar']:<3d} "
            f"Fehler {z['fehler_um']:4.1f}/{z['fehler_p90_um']:5.1f} um  Schwellen {z['schwellen']:5.2f}  "
            f"Verlust {verlust(z):.4f}")


class Bildsatz:
    """Ein Satz Trainings- oder Validierungsbilder, einmal erzeugt und als Datei abgelegt (die Prozesse
    lesen sie, statt jedes Bild bei jeder Bewertung neu zu rechnen)."""

    verlust = staticmethod(verlust)
    zeile = staticmethod(zeile)
    mindest_gewinn = MINDEST_GEWINN

    def __init__(self, pool, ordner, startwert, anzahl=ANZAHL_BILDER):
        self.pool, self.anzahl = pool, anzahl
        self.datei = str(pathlib.Path(ordner) / f"bilder_{startwert}.npy")
        np.lib.format.open_memmap(self.datei, mode="w+", dtype=np.uint8, shape=(anzahl, GROESSE, GROESSE, 3))
        infos = pool.map(_erzeugen, [(self.datei, startwert, i) for i in range(anzahl)])
        np.save(self.datei + ".info.npy", np.array(infos, dtype=object), allow_pickle=True)

    def bewerten(self, einstellung):
        ergebnisse = self.pool.map(_bild_bewerten, [(einstellung, self.datei, i) for i in range(self.anzahl)],
                                   chunksize=4)
        return zusammenfassen(ergebnisse)


# ===================== Nachgestellte Zugversuche (fuer --verfolgung) =====================

_FOLGEN = {}                                     # je Prozess: Datei -> Folgen


def _folge_erzeugen(aufgabe):
    """Eine Folge: dieselbe Szene, die Probe wird von Bild zu Bild gedehnt. Dazu wie bei einer echten Kamera in
    jedem Bild: Zittern um Bruchteile eines Pixels, Flackern des Lichts, neues Rauschen, JPEG."""
    startwert, nummer = aufgabe
    zufall = np.random.default_rng(777 + startwert + nummer)
    bilder = []
    for k in range(FOLGE_BILDER):
        bild, info = szene(np.random.default_rng(startwert + nummer), dehnung=FOLGE_DEHNUNG * k / (FOLGE_BILDER - 1))
        zittern = np.float32([[1, 0, zufall.normal(0, 0.3)], [0, 1, zufall.normal(0, 0.3)]])
        bild = cv2.warpAffine(bild, zittern, (GROESSE, GROESSE), borderMode=cv2.BORDER_REPLICATE)
        bild = bild.astype(np.float32) * (1 + zufall.normal(0, 0.03)) + zufall.normal(0, 2, bild.shape)
        bild = np.clip(bild, 0, 255).astype(np.uint8)
        bilder.append((cv2.imencode(".jpg", bild, [cv2.IMWRITE_JPEG_QUALITY, 85])[1].tobytes(), info["abstand_px"]))
    return {"art": info["art"], "bilder": bilder}


def _folge_bewerten(aufgabe):
    """Wie am Handy: im ersten Bild suchen und bestaetigen, dann verfolgen."""
    einstellung, datei, nummer = aufgabe
    if datei not in _FOLGEN:
        _FOLGEN[datei] = np.load(datei, allow_pickle=True)
    folge = _FOLGEN[datei][nummer]
    _setzen(einstellung)
    config.MODE = folge["art"]
    tracker = linien.create_tracker()
    ergebnis = {"gestartet": False, "bilder": 0, "verloren": 0, "daneben": 0, "fehler": []}
    for k, (jpeg, wahr) in enumerate(folge["bilder"]):
        with contextlib.redirect_stdout(io.StringIO()):
            paar, abstand = linien.process_frame(cv2.imdecode(np.frombuffer(jpeg, np.uint8), cv2.IMREAD_COLOR),
                                                 tracker)
        if k == 0:
            if paar is None or abs(abstand - wahr) > TOLERANZ_PX or not linien.confirm_tracker(tracker):
                return ergebnis
            ergebnis["gestartet"] = True
            continue
        ergebnis["bilder"] += 1
        if paar is None:
            ergebnis["verloren"] += 1
        elif abs(abstand - wahr) > TOLERANZ_PX:
            ergebnis["daneben"] += 1
        else:
            ergebnis["fehler"].append(abs(abstand - wahr))
    return ergebnis


def folgen_zusammenfassen(ergebnisse):
    gestartet = [e for e in ergebnisse if e["gestartet"]]
    fehler_um = np.concatenate([e["fehler"] for e in gestartet] + [[np.nan]]) * 1000 / PX
    return {
        "folgen": len(ergebnisse),
        "gestartet": len(gestartet),
        "bilder": sum(e["bilder"] for e in gestartet),
        "verloren": sum(e["verloren"] for e in gestartet),
        "daneben": sum(e["daneben"] for e in gestartet),
        "fehler_um": float(np.nanmedian(fehler_um)),
        "fehler_max_um": float(np.nanmax(fehler_um)),
    }


def folgen_verlust(z):
    """Anteil verlorener Bilder; ein Bild mehr als 0.1 mm daneben zaehlt wie 20 verlorene (es verfaelscht die
    Messung, statt sie nur kurz auszusetzen)."""
    return (z["verloren"] + 20 * z["daneben"]) / max(z["bilder"], 1)


def folgen_zeile(name, z):
    return (f"{name:34s} gestartet {z['gestartet']:3d}/{z['folgen']:<3d}  verloren {z['verloren']:4d}/{z['bilder']:<5d} "
            f"daneben {z['daneben']:2d}  Fehler {z['fehler_um']:4.1f}/{z['fehler_max_um']:5.1f} um  "
            f"Verlust {folgen_verlust(z):.4f}")


class Folgensatz:
    """Ein Satz nachgestellter Zugversuche (Folgen aus FOLGE_BILDER Bildern), einmal erzeugt und abgelegt."""

    verlust = staticmethod(folgen_verlust)
    zeile = staticmethod(folgen_zeile)
    mindest_gewinn = 0.002                       # etwa 8 Bilder

    def __init__(self, pool, ordner, startwert, anzahl=FOLGEN):
        self.pool = pool
        self.datei = str(pathlib.Path(ordner) / f"folgen_{startwert}.npy")
        nummern = [i for i in range(2 * anzahl) if i % NEGATIV_JEDES != NEGATIV_JEDES - 1][:anzahl]
        folgen = pool.map(_folge_erzeugen, [(startwert, i) for i in nummern], chunksize=2)
        np.save(self.datei, np.array(folgen, dtype=object), allow_pickle=True)
        self.anzahl = len(folgen)

    def bewerten(self, einstellung):
        ergebnisse = self.pool.map(_folge_bewerten, [(einstellung, self.datei, i) for i in range(self.anzahl)],
                                   chunksize=2)
        return folgen_zusammenfassen(ergebnisse)


# ===================== Pruefung an den echten Fotos =====================

_VORLAGE = []                                    # je Prozess: entzerrte Bilder der Testvorlage


def _vorlage_bilder():
    """Die Testvorlage (weisse Probe, schwarze Striche 20 mm auseinander) wie vom Handy: schraeg fotografiert,
    verrauscht, JPEG, dann wie im Webserver entzerrt (wie in tests/stresstest.py). 6 Bilder."""
    if not _VORLAGE:
        vorlage = cv2.imread(str(ORDNER / "tests" / "testvorlage.png"))
        hoehe, breite = vorlage.shape[:2]
        quelle = np.float32([[0, 0], [breite, 0], [breite, hoehe], [0, hoehe]])
        ziel = np.float32([[300, 200], [1500, 260], [1460, 1000], [260, 960]])
        foto = cv2.warpPerspective(vorlage, cv2.getPerspectiveTransform(quelle, ziel), (1920, 1080),
                                   borderValue=(80, 80, 80))
        zufall = np.random.default_rng(1)
        entzerrung = kamera.Entzerrung()
        for _ in range(6):
            verrauscht = np.clip(foto + zufall.normal(0, 3, foto.shape), 0, 255).astype(np.uint8)
            bild = cv2.imdecode(cv2.imencode(".jpg", verrauscht, [cv2.IMWRITE_JPEG_QUALITY, 90])[1],
                                cv2.IMREAD_COLOR)
            _, _, marker = kamera.marker_finden(bild)
            _VORLAGE.append(entzerrung.entzerren(bild, marker, 0, 0))
    return _VORLAGE


def _foto_pruefen(aufgabe):
    """Ein echtes Foto wie in test_messung.py bzw. fotos_marker.py. Rueckgabe: (Name, Grund oder '', mm)"""
    einstellung, art, name = aufgabe
    import fotos_marker
    import linienmessung
    import test_messung
    if art == "vorlage":
        # name = am Handy gewaehlte Farbe der Probe. Die Vorlage ist weiss: "weiss" muss in jedem Bild das
        # Paar finden, "schwarz" (helle Striche gesucht) in keinem.
        _setzen(einstellung, dict(LIVE, MODE=linienmessung.KONTRASTART[name]))
        for bild in _vorlage_bilder():
            with contextlib.redirect_stdout(io.StringIO()):
                paar, abstand = linien.process_image(bild)
            if name == "schwarz" and paar is not None:
                return f"Testvorlage, Farbe {name}", f"Schein-Paar {abstand / PX:.2f} mm", None
            if name == "weiss" and (paar is None or abs(abstand / PX - 20.0) > 0.05):
                return f"Testvorlage, Farbe {name}", "Paar nicht (richtig) gefunden", None
        return f"Testvorlage, Farbe {name}", "", None

    extra = {"MODE": "AUTO", "PRINT_DETAILS": False, "IGNORE_REGIONS": []}
    _setzen(einstellung, extra)
    if art == "marker":
        bild = cv2.imread(str(fotos_marker.FOTOS / name))
        with contextlib.redirect_stdout(io.StringIO()):
            paar, _ = linien.process_image(bild)
        grund = fotos_marker.pruefe_paar(paar)
        entzerrt = None if grund else fotos_marker.entzerren(bild)
        if entzerrt is None:
            return name, grund, None
        ecke_x = fotos_marker.MARKER_MM / fotos_marker.BLATT_BREITE_MM
        ecke_y = fotos_marker.MARKER_MM / fotos_marker.BLATT_HOEHE_MM
        config.IGNORE_REGIONS = [(0, 0, ecke_x, ecke_y), (1 - ecke_x, 0, 1, ecke_y),
                                 (0, 1 - ecke_y, ecke_x, 1), (1 - ecke_x, 1 - ecke_y, 1, 1)]
        with contextlib.redirect_stdout(io.StringIO()):
            paar, abstand = linien.process_image(entzerrt)
        grund = fotos_marker.pruefe_paar(paar)
        return name, ("entzerrt: " + grund) if grund else "", None if grund else abstand / fotos_marker.PIXEL_PRO_MM

    if name == "Demo":
        bild = linien.create_demo_image()
    else:
        bild = cv2.imread(str(ORDNER / "LineDetection" / "test_images" / name), cv2.IMREAD_COLOR)
    erwartet = "BLACK_ON_WHITE"
    if art == "negativ":
        bild, erwartet, name = 255 - bild, "WHITE_ON_BLACK", name + " (Negativ)"
    soll, toleranz = test_messung.EXPECTED_DISTANCES[name.split(" ")[0]]
    with contextlib.redirect_stdout(io.StringIO()):
        paar, abstand = linien.process_image(bild)
    if paar is None:
        return name, "kein Linienpaar", None
    if paar[0]["mode"] != erwartet:
        return name, "falsche Kontrastart", None
    if abs(abstand - soll) > toleranz:
        return name, f"Abstand {abstand - soll:+.2f} px", None
    return name, "", None


def echte_fotos(pool, einstellung):
    """Liste der Probleme mit den echten Fotos (leer = alles in Ordnung)."""
    import fotos_marker
    import test_messung
    aufgaben = [(einstellung, art, name) for name in test_messung.EXPECTED_DISTANCES
                for art in ("original", "negativ")]
    aufgaben += [(einstellung, "marker", datei.name) for datei in sorted(fotos_marker.FOTOS.glob("*.jpg"))]
    aufgaben += [(einstellung, "vorlage", farbe) for farbe in ("weiss", "schwarz")]
    ergebnisse = pool.map(_foto_pruefen, aufgaben, chunksize=1)
    probleme = [f"{name}: {grund}" for name, grund, _ in ergebnisse if grund]
    # Entzerrt muss der Abstand in allen Handyfotos fast gleich sein (wie in fotos_marker.py)
    mm = {name: wert for name, _, wert in ergebnisse if wert is not None}
    if mm:
        mitte = float(np.median(list(mm.values())))
        probleme += [f"{name}: entzerrt {wert - mitte:+.3f} mm" for name, wert in mm.items()
                     if abs(wert - mitte) > fotos_marker.MAX_UNTERSCHIED_MM]
    return probleme


def _verfolgung_pruefen(einstellung):
    import test_messung
    _setzen(einstellung, {"MODE": "AUTO", "PRINT_DETAILS": False, "IGNORE_REGIONS": []})
    ausgabe = io.StringIO()
    with contextlib.redirect_stdout(ausgabe):
        ok = test_messung.run_tracking_tests()
    return [] if ok else [z for z in ausgabe.getvalue().splitlines() if "FEHLER" in z]


def echte_verfolgung(pool, einstellung):
    """Schranke fuer --verfolgung: die Verfolgung der Testbilder aus LineDetection/test_messung.py."""
    return pool.apply(_verfolgung_pruefen, (einstellung,))


# ===================== Training =====================

def _mit(einstellung, name, wert):
    """Kopie der Einstellung mit einem neuen Wert (Gewichte wieder auf die Summe 1)."""
    neu = dict(einstellung, **{name: wert})
    if name in GEWICHTE:
        summe = sum(neu.get(g, STANDARD[g]) for g in GEWICHTE)
        neu.update({g: round(neu.get(g, STANDARD[g]) / summe, 3) for g in GEWICHTE})
    return neu


def trainieren(pool, training, suchraum, pruefen):
    """Schritt 1: koordinatenweise Suche auf dem Trainingssatz. pruefen(pool, einstellung) liefert die Probleme
    mit den echten Bildern (Schranke). Rueckgabe: die geaenderten Werte."""
    einstellung = {}
    z = training.bewerten(einstellung)
    bester = training.verlust(z)
    print(training.zeile("Start (config.py)", z), flush=True)

    runde = 0
    while True:
        runde += 1
        print(f"\nRunde {runde}", flush=True)
        geaendert = False
        for name, kandidaten in suchraum:
            sieger = None
            for kandidat in kandidaten:
                if kandidat == einstellung.get(name, STANDARD[name]):
                    continue
                z = training.bewerten(_mit(einstellung, name, kandidat))
                v = training.verlust(z)
                print("  " + training.zeile(f"{name} = {kandidat}"[:32], z), flush=True)
                if v < bester - training.mindest_gewinn and (sieger is None or v < sieger[1]):
                    sieger = (kandidat, v)
            if sieger is None:
                continue
            probleme = pruefen(pool, _mit(einstellung, name, sieger[0]))
            if probleme:
                print(f"  -> {name} = {sieger[0]} NICHT uebernommen, echte Bilder: {probleme[:3]}", flush=True)
                continue
            einstellung, bester, geaendert = _mit(einstellung, name, sieger[0]), sieger[1], True
            print(f"  -> uebernommen: {name} = {sieger[0]}   (Verlust {bester:.4f})", flush=True)
        if not geaendert:
            return {name: wert for name, wert in einstellung.items() if wert != STANDARD[name]}


def gegenprobe(validierung, einstellung):
    """Schritt 2: Jede Aenderung einzeln zuruecknehmen. Wird es auf den Validierungsbildern dadurch nicht
    schlechter, hilft die Aenderung nur auf den Trainingsbildern: dann bleibt der alte Wert."""
    print("\nGegenprobe auf dem Validierungssatz", flush=True)
    z = validierung.bewerten(einstellung)
    bester = validierung.verlust(z)
    print("  " + validierung.zeile("alle Aenderungen", z), flush=True)
    for name in list(einstellung):
        if name not in einstellung:                 # schon mit den anderen Gewichten zurueckgenommen
            continue
        gruppe = GEWICHTE if name in GEWICHTE else [name]
        ohne = {n: wert for n, wert in einstellung.items() if n not in gruppe}
        z = validierung.bewerten(ohne)
        hilft = validierung.verlust(z) > bester
        print("  " + validierung.zeile(f"ohne {name}"[:32], z) + ("" if hilft else "  -> alter Wert bleibt"),
              flush=True)
        if not hilft:
            einstellung, bester = ohne, validierung.verlust(z)
    return einstellung


def ausfuehren():
    nur_bewerten = "--bewerten" in sys.argv
    probelauf = "--probelauf" in sys.argv
    if "--verfolgung" in sys.argv:
        Satz, suchraum, pruefen, anzahl = Folgensatz, SUCHRAUM_VERFOLGUNG, echte_verfolgung, FOLGEN
    else:
        Satz, suchraum, pruefen, anzahl = Bildsatz, SUCHRAUM, echte_fotos, ANZAHL_BILDER
    if probelauf:
        anzahl, suchraum = anzahl // 8, suchraum[:3]

    if "--bilder" in sys.argv:
        ziel = ORDNER / "tests" / "training_bilder"
        ziel.mkdir(exist_ok=True)
        for nummer in range(24):
            bild, info = _szene_nummer(STARTWERT_TRAINING, nummer)
            abstand = "kein Paar" if info["abstand_px"] is None else f"{info['abstand_px'] / PX:.3f}mm"
            cv2.imwrite(str(ziel / f"bild_{nummer:02d}_{info['art']}_{abstand}.png"), bild)
        print("Beispielbilder gespeichert in", ziel)
        return 0

    with tempfile.TemporaryDirectory() as ordner, \
            multiprocessing.get_context("spawn").Pool(PROZESSE, initializer=_vorbereiten) as pool:
        start = time.time()
        validierung = Satz(pool, ordner, STARTWERT_VALIDIERUNG, anzahl)
        if nur_bewerten:
            print(validierung.zeile("config.py (Validierungssatz)", validierung.bewerten({})))
            probleme = pruefen(pool, {})
            print("Echte Bilder:", "; ".join(probleme) if probleme else "alle in Ordnung")
            return 1 if probleme else 0

        training = Satz(pool, ordner, STARTWERT_TRAINING, anzahl)
        print(f"Trainings- und Validierungssatz erzeugt ({time.time() - start:.0f} s), {PROZESSE} Prozesse\n",
              flush=True)
        einstellung = gegenprobe(validierung, trainieren(pool, training, suchraum, pruefen))
        probleme = pruefen(pool, einstellung)

        print(f"\nErgebnis auf dem Validierungssatz (Training {(time.time() - start) / 60:.0f} min):")
        print(validierung.zeile("vorher (config.py)", validierung.bewerten({})))
        print(validierung.zeile("nachher (trainiert)", validierung.bewerten(einstellung)))

    if probleme:
        print("\nFEHLER, echte Bilder stimmen nicht mehr:", "; ".join(probleme))
        return 1
    if not einstellung:
        print("\nconfig.py ist schon gut: kein Wert hilft auch auf dem Validierungssatz.")
        return 0
    print("\nTrainierte Werte fuer LineDetection/config.py:")
    for name, wert in einstellung.items():
        print(f"{name} = {json.dumps(wert)}    # vorher {json.dumps(STANDARD[name])}")
    return 0


if __name__ == "__main__":
    sys.exit(ausfuehren())
