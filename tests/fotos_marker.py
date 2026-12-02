"""Linienerkennung mit echten Handyfotos pruefen (ohne Handy, ohne Pi).

In LineDetection/test_images/marker/ liegen 16 Fotos derselben Probe (helle Probe, zwei schwarze
Striche) auf dem gedruckten Markerblatt "Pruefstand - ArUco-Marker 0 bis 3" (Marker 30 mm, aussen
180 x 267 mm), aus verschiedenen Abstaenden und Winkeln, mit hartem Seitenlicht und Schlagschatten.

Geprueft wird:
  1. In JEDEM Foto wird das Strichpaar gefunden (als dunkle Striche auf heller Probe) und beide
     Striche lassen sich nachmessen.
  2. Fotos mit allen vier Markern werden entzerrt (10 Pixel pro mm). Der Abstand der Striche in mm
     muss dann in allen Fotos fast gleich sein, egal von wo fotografiert wurde.

ACHTUNG: Die Masse des Blatts stehen hier unten (BLATT_...). webserver/kamera.py rechnet (noch) mit
einem Quadrat von 90 mm; mit diesem Blatt stimmt der Abstand in mm im Live-Betrieb erst, wenn dort
dieselben Masse eingetragen sind.

Aufruf:  python tests/fotos_marker.py            (Rueckgabewert 1 bei einem Fehler)
         python tests/fotos_marker.py --bilder   (speichert die entzerrten Bilder mit den Linien)
"""
import pathlib
import sys

import cv2
import numpy as np

ORDNER = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ORDNER / "LineDetection"))
import config   # noqa: E402
import main     # noqa: E402

FOTOS = ORDNER / "LineDetection" / "test_images" / "marker"

# Masse des gedruckten Blatts (stehen auch auf dem Blatt selbst)
MARKER_MM = 30
BLATT_BREITE_MM = 180        # Aussenkante bis Aussenkante der Marker, waagrecht
BLATT_HOEHE_MM = 267         # senkrecht
PIXEL_PRO_MM = 10

# Die Striche liegen ein paar mm UEBER dem Papier (Dicke der Probe), die Marker auf dem Papier.
# Je nach Blickwinkel verschiebt das den gemessenen Abstand um einige Zehntel mm (Parallaxe).
# Das ist kein Fehler der Linienerkennung, darum ist die Grenze hier so grob.
MAX_UNTERSCHIED_MM = 0.5

config.PRINT_DETAILS = False
config.MODE = "AUTO"

_parameter = cv2.aruco.DetectorParameters()
_parameter.cornerRefinementMethod = cv2.aruco.CORNER_REFINE_SUBPIX
_detektor = cv2.aruco.ArucoDetector(cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_5X5_50), _parameter)


def entzerren(bild):
    """Foto -> Blick genau von vorne aufs Blatt (PIXEL_PRO_MM Pixel pro mm). None, wenn nicht genau
    die Marker 0 bis 3 im Bild sind."""
    ecken, ids, _ = _detektor.detectMarkers(bild)
    if ids is None or sorted(int(i) for i in ids.flatten()) != [0, 1, 2, 3]:
        return None
    marker = {int(nummer): e[0] for nummer, e in zip(ids.flatten(), ecken)}
    breite, hoehe = BLATT_BREITE_MM * PIXEL_PRO_MM, BLATT_HOEHE_MM * PIXEL_PRO_MM
    # von jedem Marker die aeusserste Ecke (wie webserver/kamera.py)
    quelle = np.array([marker[0][0], marker[1][1], marker[3][2], marker[2][3]], dtype=np.float32)
    ziel = np.array([[0, 0], [breite, 0], [breite, hoehe], [0, hoehe]], dtype=np.float32)
    return cv2.warpPerspective(bild, cv2.getPerspectiveTransform(quelle, ziel), (breite, hoehe))


def pruefe_paar(paar):
    """'' wenn das Paar in Ordnung ist, sonst der Grund."""
    if paar is None:
        return "kein Linienpaar gefunden"
    if paar[0]["mode"] != "BLACK_ON_WHITE":
        return "falsche Kontrastart erkannt"
    if not all("contrast" in linie for linie in paar):
        return "Nachmessung der Kanten nicht gelungen"
    return ""


def run():
    speichern = "--bilder" in sys.argv
    ziel = ORDNER / "tests" / "fotos_marker_bilder"
    if speichern:
        ziel.mkdir(exist_ok=True)

    dateien = sorted(FOTOS.glob("*.jpg"))
    if not dateien:
        print("FEHLER: keine Fotos in", FOTOS)
        return 1

    fehler = 0
    abstaende = {}

    # Im entzerrten Bild nicht in den vier Marker-Feldern suchen (wie webserver/linienmessung.py)
    ecke_x, ecke_y = MARKER_MM / BLATT_BREITE_MM, MARKER_MM / BLATT_HOEHE_MM
    gesperrt = [(0, 0, ecke_x, ecke_y), (1 - ecke_x, 0, 1, ecke_y),
                (0, 1 - ecke_y, ecke_x, 1), (1 - ecke_x, 1 - ecke_y, 1, 1)]

    for datei in dateien:
        bild = cv2.imread(str(datei))

        # 1. Foto, wie es ist
        config.IGNORE_REGIONS = []
        paar, abstand = main.process_image(bild)
        grund = pruefe_paar(paar)
        text = f"{datei.name}: Foto " + (f"FEHLER ({grund})" if grund else f"OK {abstand:7.1f} px")
        fehler += bool(grund)

        # 2. Entzerrt, in mm
        entzerrt = entzerren(bild)
        if entzerrt is None:
            text += "  | nicht alle 4 Marker im Bild"
        else:
            config.IGNORE_REGIONS = gesperrt
            paar, abstand = main.process_image(entzerrt)
            grund = pruefe_paar(paar)
            if grund:
                text += f"  | entzerrt FEHLER ({grund})"
                fehler += 1
            else:
                abstaende[datei.name] = abstand / PIXEL_PRO_MM
                text += f"  | entzerrt {abstand / PIXEL_PRO_MM:8.3f} mm"
            if speichern:
                cv2.imwrite(str(ziel / datei.name), main.draw_results(entzerrt, paar, abstand))
        print(text)

    config.IGNORE_REGIONS = []

    if len(abstaende) < 2:
        print("FEHLER: zu wenige Fotos mit allen 4 Markern")
        return 1

    werte = np.array(list(abstaende.values()))
    mitte = float(np.median(werte))
    print(f"\nEntzerrt ({len(werte)} Fotos): Median {mitte:.3f} mm, "
          f"kleinster {werte.min():.3f} mm, groesster {werte.max():.3f} mm, "
          f"Streuung {werte.std() * 1000:.0f} um")

    for name, wert in abstaende.items():
        if abs(wert - mitte) > MAX_UNTERSCHIED_MM:
            print(f"FEHLER: {name} weicht {wert - mitte:+.3f} mm vom Median ab")
            fehler += 1

    print("\nAlles in Ordnung" if not fehler else f"\n{fehler} Fehler")
    return 1 if fehler else 0


if __name__ == "__main__":
    sys.exit(run())
