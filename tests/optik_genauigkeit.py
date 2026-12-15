"""Wie genau misst die Linienerkennung unter schwierigen Bedingungen? (ohne Handy, ohne Pi)

Ergaenzt tests/optik_aufloesung.py: dort ist das Bild ideal (gerade, scharf, gleichmaessig hell).
Hier werden entzerrte Bilder wie aus webserver/kamera.py gerechnet (10 Pixel pro mm, 900 x 900, mit
den vier ArUco-Markern in den Ecken), und zwar fuer BEIDE Arten von Proben:

  schwarz_auf_weiss   helle Probe, dunkle Striche
  weiss_auf_schwarz   dunkle Probe, helle Striche

jeweils gerade und schraeg, unscharf, verrauscht, ungleichmaessig beleuchtet, mit schwachem Kontrast,
vor hellem und dunklem Hintergrund und als JPEG (wie vom Handy). Die Lage der Striche ist exakt
bekannt (die Kanten werden als Formel gerechnet, nicht gezeichnet), darum ist der Fehler in um echt.

Ablauf pro Fall wie im Live-Betrieb: suchen, bestaetigen, verfolgen. Die Probe wird dabei in
Bruchteilen eines Pixels gedehnt.

Aufruf:  python tests/optik_genauigkeit.py          (Tabelle, Rueckgabewert 1 bei einem Fehler)
         python tests/optik_genauigkeit.py --bilder  (speichert zusaetzlich je ein Beispielbild)
"""
import math
import pathlib
import sys

import cv2
import numpy as np

ORDNER = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ORDNER / "webserver"))
import linienmessung   # noqa: E402  (laedt LineDetection wie der Webserver)
import kamera          # noqa: E402

PX = kamera.PIXEL_PRO_MM
GROESSE = kamera.ZIEL_GROESSE
L0_MM = 20.0                   # Abstand der Markierungen am Anfang
STRICH_MM = 1.5                # Breite der Markierung
STRICH_LAENGE_MM = 10.0
PROBE_BREITE_MM = 12.0

# Grenzen, ab denen ein Fall als FEHLER gilt (um). Das E-Modul-Fenster (0.5 ... 5 %) ist bei L0 = 20 mm 900 um gross.
# MAX_FEHLER_UM gilt fuer das schlechteste EINZELNE Bild (also inklusive Rauschen); bei sehr stark
# verrauschten Bildern liegt das um 5.5 um.
MAX_FEHLER_UM = 6.0
MAX_RAUSCHEN_UM = 3.0

# Die Faelle: Name -> Einstellungen fuer szene()
FAELLE = {
    "ideal":              {},
    "schraeg 2 Grad":     {"winkel": 2.0},
    "schraeg -4 Grad":    {"winkel": -4.0},
    "unscharf":           {"unschaerfe": 2.0},
    "starkes Rauschen":   {"rauschen": 10.0},
    "Helligkeitsverlauf": {"verlauf": 0.5},
    "schwacher Kontrast": {"kontrast": 0.45},
    "Hintergrund dunkel": {"hintergrund": 50.0},
    "Hintergrund hell":   {"hintergrund": 205.0},
    "JPEG 70":            {"jpeg": 70},
    "alles zusammen":     {"winkel": 3.0, "unschaerfe": 1.5, "rauschen": 6.0, "verlauf": 0.3, "jpeg": 80},
}

# Fehlerfunktion (weiche Kante) als Tabelle: numpy hat keine eigene, und Pixel fuer Pixel mit
# math.erf zu rechnen dauert pro Bild Sekunden. Zwischen den Stuetzstellen wird interpoliert
# (Fehler < 1e-7, das sind weit weniger als 1 nm).
_TABELLE_X = np.linspace(-6.0, 6.0, 24001)
_TABELLE_Y = np.array([math.erf(wert) for wert in _TABELLE_X])


def _FEHLERFUNKTION(werte):
    return np.interp(werte, _TABELLE_X, _TABELLE_Y)


def _marker_bild():
    """Die vier ArUco-Marker in den Bildecken (weiss mit schwarzem Muster), sonst -1."""
    bild = np.full((GROESSE, GROESSE), -1.0)
    seite = kamera.ARUCO_GROESSE_MM * PX
    woerterbuch = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_5X5_50)
    for nummer, (x, y) in enumerate(((0, 0), (1, 0), (0, 1), (1, 1))):
        marker = cv2.aruco.generateImageMarker(woerterbuch, nummer, seite).astype(np.float64)
        x0, y0 = x * (GROESSE - seite), y * (GROESSE - seite)
        bild[y0:y0 + seite, x0:x0 + seite] = marker
    return bild


_MARKER = _marker_bild()


def _anteil(lage, halbe_breite, sigma):
    """Wie stark ein Streifen der Breite 2 * halbe_breite jedes Pixel bedeckt (0..1), mit weicher
    Kante wie bei einer unscharfen Kamera (sigma in Pixel)."""
    wurzel = math.sqrt(2.0) * sigma
    return 0.5 * (_FEHLERFUNKTION((lage + halbe_breite) / wurzel)
                  - _FEHLERFUNKTION((lage - halbe_breite) / wurzel))


def szene(abstand_mm, zufall, art, winkel=0.0, unschaerfe=1.0, rauschen=4.0, hintergrund=120.0,
          verlauf=0.0, kontrast=1.0, jpeg=None):
    """Entzerrtes Bild mit Probe und zwei Markierungen im Abstand abstand_mm.

    art: "schwarz_auf_weiss" oder "weiss_auf_schwarz"
    winkel: Probe um so viele Grad gedreht.  verlauf: Helligkeit aendert sich von oben nach unten um
    diesen Anteil.  kontrast: 1 = Strich fast schwarz/weiss, kleiner = nur grau.  jpeg: Qualitaet.
    """
    hell, dunkel = 235.0, 25.0
    probe, strich = (hell, dunkel) if art == "schwarz_auf_weiss" else (dunkel + 10, hell - 10)
    strich = probe + (strich - probe) * kontrast

    # Unschaerfe der Kamera und die Flaeche eines Pixels zusammen
    sigma = math.sqrt(unschaerfe ** 2 + 1.0 / 12.0)

    mitte = GROESSE / 2
    y, x = np.mgrid[0:GROESSE, 0:GROESSE] + 0.5 - mitte
    w = math.radians(winkel)
    entlang = x * math.cos(w) + y * math.sin(w)       # entlang der Striche
    quer = -x * math.sin(w) + y * math.cos(w)         # entlang der Probe

    bild = np.full((GROESSE, GROESSE), float(hintergrund))
    marker = cv2.GaussianBlur(_MARKER, (0, 0), sigma)
    bild = np.where(_MARKER >= 0, marker, bild)

    auf_probe = _anteil(entlang, PROBE_BREITE_MM / 2 * PX, sigma)
    bild = bild * (1 - auf_probe) + probe * auf_probe

    for vorzeichen in (-1, 1):
        auf_strich = (_anteil(entlang, STRICH_LAENGE_MM / 2 * PX, sigma)
                      * _anteil(quer - vorzeichen * abstand_mm / 2 * PX, STRICH_MM / 2 * PX, sigma))
        bild = bild * (1 - auf_strich) + strich * auf_strich

    bild *= 1.0 + verlauf * (y / GROESSE)
    bild = np.clip(bild + zufall.normal(0, rauschen, bild.shape), 0, 255).astype(np.uint8)
    bild = cv2.cvtColor(bild, cv2.COLOR_GRAY2BGR)

    if jpeg is not None:
        bild = cv2.imdecode(cv2.imencode(".jpg", bild, [cv2.IMWRITE_JPEG_QUALITY, jpeg])[1],
                            cv2.IMREAD_COLOR)
    return bild


def fall_messen(art, einstellungen, startwert=1):
    """Ein Fall: suchen, bestaetigen, stehende Probe, dann in kleinen Schritten dehnen.

    Rueckgabe: dict mit gefunden, rauschen_um, fehler_um (groesster), mittel_um, verloren
    """
    zufall = np.random.default_rng(startwert)
    messung = linienmessung.Linienmessung()

    erstes = messung.messen(szene(L0_MM, zufall, art, **einstellungen))
    if erstes is None or abs(erstes - L0_MM) > 0.5 or not messung.bestaetigen():
        return {"gefunden": False, "erstes": erstes}

    verloren = 0

    stehend = []
    for _ in range(20):
        wert = messung.messen(szene(L0_MM, zufall, art, **einstellungen))
        if wert is None:
            verloren += 1
        else:
            stehend.append(wert)

    # Dehnen in Schritten von 13 um (0.13 Pixel): trifft alle Lagen der Kante zwischen zwei Pixeln
    fehler = []
    for schritt in range(24):
        wahr = L0_MM + schritt * 0.013
        for _ in range(3):
            wert = messung.messen(szene(wahr, zufall, art, **einstellungen))
            if wert is None:
                verloren += 1
            else:
                fehler.append(wert - wahr)

    if not stehend or not fehler:
        return {"gefunden": False, "erstes": erstes}

    fehler = np.array(fehler) * 1000
    return {
        "gefunden": True,
        "rauschen_um": float(np.std(stehend) * 1000),
        "fehler_um": float(np.abs(fehler).max()),
        "mittel_um": float(fehler.mean()),
        "verloren": verloren,
    }


def main():
    if "--bilder" in sys.argv:
        ziel = ORDNER / "tests" / "optik_bilder"
        ziel.mkdir(exist_ok=True)
        for art in ("schwarz_auf_weiss", "weiss_auf_schwarz"):
            for name, einstellungen in FAELLE.items():
                datei = f"{art}_{name.replace(' ', '_')}.png"
                cv2.imwrite(str(ziel / datei), szene(L0_MM, np.random.default_rng(1), art, **einstellungen))
        print("Beispielbilder gespeichert in", ziel)

    schlecht = 0
    alle_fehler, alle_rauschen = [], []

    for art in ("schwarz_auf_weiss", "weiss_auf_schwarz"):
        print(f"\n{art}")
        print(f"  {'Fall':20s} {'Rauschen':>9s} {'Mittel':>8s} {'groesster':>10s} {'verloren':>9s}")
        print(f"  {'':20s} {'[um]':>9s} {'[um]':>8s} {'Fehler[um]':>10s} {'[Bilder]':>9s}")

        for name, einstellungen in FAELLE.items():
            r = fall_messen(art, einstellungen)

            if not r["gefunden"]:
                print(f"  {name:20s} FEHLER: Linienpaar nicht (richtig) gefunden, erster Wert {r['erstes']}")
                schlecht += 1
                continue

            ok = (r["fehler_um"] <= MAX_FEHLER_UM and r["rauschen_um"] <= MAX_RAUSCHEN_UM
                  and r["verloren"] == 0)
            schlecht += not ok
            alle_fehler.append(r["fehler_um"])
            alle_rauschen.append(r["rauschen_um"])

            print(f"  {name:20s} {r['rauschen_um']:9.2f} {r['mittel_um']:8.2f} {r['fehler_um']:10.2f} "
                  f"{r['verloren']:9d}   {'OK' if ok else 'FEHLER'}")

    faelle = 2 * len(FAELLE)
    print(f"\n{faelle - schlecht} von {faelle} Faellen in Ordnung")
    if alle_fehler:
        print(f"Rauschen im Mittel {np.mean(alle_rauschen):.2f} um, "
              f"groesster Fehler im Mittel {np.mean(alle_fehler):.2f} um, schlechtester {np.max(alle_fehler):.2f} um")
    return 1 if schlecht else 0


if __name__ == "__main__":
    sys.exit(main())
