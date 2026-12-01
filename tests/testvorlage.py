"""Vorlage ohne echte Probe: 4 ArUco-Marker (DICT_5X5_50, 0..3) und zwei Linien 20 mm auseinander.
Am Bildschirm zeigen oder in 100 % drucken. Prueft sich selbst mit der Erkennung des Webservers."""
import pathlib, sys
import cv2, numpy as np
ORDNER = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ORDNER / "webserver"))
import kamera, linienmessung
PX = 20                                   # Pixel pro mm in der Vorlage (508 dpi)
RAND = 15                                 # weisser Rand rundherum (mm)
G, L = kamera.ARUCO_GROESSE_MM, kamera.ARUCO_LUECKE_MM
A = kamera.AUSSEN_MM
S = (A + 2 * RAND) * PX
img = np.full((S, S), 255, np.uint8)
d = cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_5X5_50)
lagen = {0: (0, 0), 1: (G + L, 0), 2: (0, G + L), 3: (G + L, G + L)}   # wie webserver/kamera.py: 0 1 oben, 2 3 unten
for i, (x, y) in lagen.items():
    m = cv2.aruco.generateImageMarker(d, i, G * PX)
    img[(RAND + y) * PX:(RAND + y + G) * PX, (RAND + x) * PX:(RAND + x + G) * PX] = m
mitte = (RAND + A / 2) * PX
def rechteck(x0, x1, y0, y1, wert):
    img[int(round(y0)):int(round(y1)), int(round(x0)):int(round(x1))] = wert
# Bereich zwischen den Markern grau, darin eine weisse "Probe" 12 mm breit, zwei schwarze Striche 10 x 1.5 mm, 20 mm Abstand
rechteck(mitte - L / 2 * PX, mitte + L / 2 * PX, (RAND + 2) * PX, (RAND + A - 2) * PX, 120)
rechteck(mitte - 6 * PX, mitte + 6 * PX, RAND * PX, (RAND + A) * PX, 235)
for v in (-1, 1):
    y = mitte + v * 10 * PX
    rechteck(mitte - 5 * PX, mitte + 5 * PX, y - 0.75 * PX, y + 0.75 * PX, 25)
cv2.putText(img, "PM3 Testvorlage: Linien 20 mm, Marker 30 mm (Groesse egal)", (RAND * PX, S - 5 * PX),
            cv2.FONT_HERSHEY_SIMPLEX, 1.2, 0, 2)
ziel = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "testvorlage.png")
cv2.imwrite(str(ziel), img, [cv2.IMWRITE_PNG_COMPRESSION, 9])
# Selbsttest: schraeg "fotografiert", verkleinert, mit Rauschen
bgr = cv2.cvtColor(img, cv2.COLOR_GRAY2BGR)
h = S
quelle = np.float32([[0, 0], [h, 0], [h, h], [0, h]])
zielp = np.float32([[120, 80], [1180, 140], [1150, 1020], [90, 980]])
foto = cv2.warpPerspective(bgr, cv2.getPerspectiveTransform(quelle, zielp), (1280, 1100), borderValue=(90, 90, 90))
foto = np.clip(foto + np.random.default_rng(0).normal(0, 4, foto.shape), 0, 255).astype(np.uint8)
_, _, marker = kamera.marker_finden(foto)
print("Marker gefunden:", marker is not None)
ent = kamera.Entzerrung().entzerren(foto, marker, 0, 0)
m = linienmessung.Linienmessung()
cv2.imwrite(str(ziel.with_name("selbsttest_entzerrt.png")), ent)
erst = [m.messen(ent) for _ in range(3)]
ok = m.bestaetigen()
danach = [m.messen(ent) for _ in range(3)]
print("Linien gefunden:", erst, "bestaetigt:", ok, "verfolgt:", danach, m.status)
