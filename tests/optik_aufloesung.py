"""Wie fein misst die Linienerkennung den Abstand? (ohne Handy, ohne Pi)

Erzeugt entzerrte Bilder wie aus webserver/kamera.py (10 Pixel pro mm, 900 x 900) mit einer weissen
Probe und zwei schwarzen Markierungen. Die Markierungen werden in Schritten von Bruchteilen eines
Pixels auseinandergeschoben, mit Unschaerfe und Bildrauschen wie bei einer Handykamera.
Dann misst LineDetection (wie im Live-Betrieb: suchen, bestaetigen, verfolgen) den Abstand.

Ausgabe: Rauschen (Standardabweichung) und Abweichung vom wahren Abstand.
Aufruf:  python tests/optik_aufloesung.py
"""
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
BILDRAUSCHEN = 4.0             # Grauwert-Rauschen (Standardabweichung, 0..255)
STRICH_MM = 1.5                # Breite der Markierung
L0_MM = 20.0                   # Abstand der Markierungen am Anfang


def abdeckung(von, bis):
    """Anteil jeder Pixelzeile (0..GROESSE), der im Bereich [von, bis) liegt (Kanten zwischen Pixeln)."""
    zeilen = np.arange(GROESSE)
    return np.clip(np.minimum(zeilen + 1, bis) - np.maximum(zeilen, von), 0, 1)


def bild(abstand_mm, zufall):
    """Exakt gerechnetes Bild: die Markierungskanten liegen beliebig fein zwischen den Pixeln."""
    mitte = GROESSE / 2
    klein = np.full((GROESSE, GROESSE), 120.0)                      # grauer Hintergrund
    klein[:, int(mitte - 6 * PX):int(mitte + 6 * PX)] = 235.0        # weisse Probe, 12 mm breit
    strich = np.zeros(GROESSE)
    for vorzeichen in (-1, 1):
        y = mitte + vorzeichen * abstand_mm / 2 * PX
        strich += abdeckung(y - STRICH_MM / 2 * PX, y + STRICH_MM / 2 * PX)
    spalten = slice(int(mitte - 5 * PX), int(mitte + 5 * PX))       # Markierung 10 mm breit
    klein[:, spalten] = klein[:, spalten] * (1 - strich[:, None]) + 25.0 * strich[:, None]
    klein = cv2.GaussianBlur(klein, (0, 0), 1.0)                     # leichte Unschaerfe der Kamera
    klein = np.clip(klein + zufall.normal(0, BILDRAUSCHEN, klein.shape), 0, 255).astype(np.uint8)
    return cv2.cvtColor(klein, cv2.COLOR_GRAY2BGR)


def main():
    zufall = np.random.default_rng(1)
    messung = linienmessung.Linienmessung()
    erstes = messung.messen(bild(L0_MM, zufall))
    if erstes is None or not messung.bestaetigen():
        print("FEHLER: kein Linienpaar gefunden")
        return 1

    # 1. Rauschen bei stehender Probe
    werte = [messung.messen(bild(L0_MM, zufall)) for _ in range(30)]
    werte = np.array([w for w in werte if w is not None])
    print(f"Stehende Probe ({len(werte)} Bilder): Mittel {werte.mean():.4f} mm, "
          f"Rauschen {werte.std() * 1000:.1f} um, Abweichung {abs(werte.mean() - L0_MM) * 1000:.1f} um")
    rauschen = werte.std()

    # 2. Kleine Schritte (Bruchteile eines Pixels = 0.1 mm)
    print("Schritt  wahr [mm]  gemessen [mm]  Fehler [um]")
    fehler = []
    for i, schritt in enumerate(np.arange(0, 0.301, 0.02)):
        wahr = L0_MM + schritt
        w = [messung.messen(bild(wahr, zufall)) for _ in range(5)]
        w = np.mean([x for x in w if x is not None])
        fehler.append(w - wahr)
        print(f"{i:5d}  {wahr:9.3f}  {w:13.4f}  {(w - wahr) * 1000:10.1f}")
    fehler = np.array(fehler)
    print(f"Groesster Fehler {np.abs(fehler).max() * 1000:.1f} um, Status: {messung.status}")

    # 3. Was heisst das fuer den E-Modul (Fenster 0.05 % ... 0.25 % Dehnung)?
    fenster_mm = L0_MM * 0.002
    print(f"\nE-Modul-Fenster bei L0 = {L0_MM:.0f} mm Markenabstand: {fenster_mm * 1000:.0f} um Weg")
    print(f"Rauschen pro Bild {rauschen * 1000:.1f} um = {rauschen / fenster_mm * 100:.0f} % des Fensters")
    return 0


if __name__ == "__main__":
    sys.exit(main())
