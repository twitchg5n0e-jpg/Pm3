"""Kamerabild auswerten: die 4 ArUco-Marker finden, das Bild entzerren und den Ausschnitt
für das nächste Bild berechnen.

Die Marker kleben in einem Quadrat um die Probe (Blick von vorne):

    0 ── 1        ID 0 oben links,  ID 1 oben rechts
    │    │        ID 2 unten links, ID 3 unten rechts
    2 ── 3

Weil Grösse und Abstand der Marker bekannt sind, kann man das schräg aufgenommene Bild so umrechnen,
als wäre es genau von vorne fotografiert. Im entzerrten Bild entspricht dann immer PIXEL_PRO_MM Pixel
einem Millimeter, egal wo das Handy steht. Darum braucht die Linienmessung keine eigene Kalibrierung.
"""
import cv2
import numpy as np

# ===================== Einstellungen =====================

# Masse der gedruckten Marker-Vorlage. Stimmen sie nicht, stimmt auch der Linienabstand in mm nicht!
ARUCO_GROESSE_MM = 30        # Kantenlänge eines Markers
ARUCO_LUECKE_MM = 30         # Lücke zwischen zwei Markern
AUSSEN_MM = ARUCO_LUECKE_MM + 2 * ARUCO_GROESSE_MM   # Aussenkante bis Aussenkante = 90 mm

# Die Probe liegt etwas näher an der Kamera als die Marker. Das Handy sieht sie darum etwas grösser, und der
# Linienabstand wäre zu gross. Jeder Abstand wird mit diesem Faktor multipliziert (1.0 = Probe in der Ebene der Marker).
# Ausrechnen: (KAMERA_ABSTAND - VORSTAND) / KAMERA_ABSTAND
#   KAMERA_ABSTAND = Linse des Handys bis zur Ebene der Marker, VORSTAND = Oberfläche der Probe vor dieser Ebene
#   Beispiel: 250 mm und 5 mm -> 245 / 250 = 0.98
# Oder ausmessen: bekannten Abstand (z. B. Linien mit Schieblehre) durch den angezeigten teilen.
# Die Dehnung in % ändert sich dadurch nicht (Weg und Messlänge werden gleich skaliert), nur die Werte in mm.
# Gemessen am Pruefstand (12.12.2026): Linien mit Schieblehre 69 mm auseinander, im entzerrten Bild 871 Pixel
# (= 87.1 mm ohne Faktor) -> 69 / 87.1 = 0.792.
TIEFEN_FAKTOR = 69.0 / 87.1

PIXEL_PRO_MM = 10            # Auflösung des entzerrten Bildes (mehr = genauer, aber langsamer)
ZIEL_GROESSE = AUSSEN_MM * PIXEL_PRO_MM             # Seitenlänge des entzerrten Bildes = 900 Pixel

RAND = 100                   # so viele Pixel Rand um die Marker, wenn das Handy nur noch einen Ausschnitt schickt
GLAETTUNG = 0.9              # Anteil der bisherigen Ecken beim Glätten (0 = nicht glätten, näher an 1 = ruhiger, aber träger)
SPRUNG_PX = 2.0              # springt eine Ecke weiter als so viele Pixel, wurde das Handy bewegt: neu beginnen

HOEHE_MM = 150                # Höhe des zugeschnittenen Bildes in mm (mittig zwischen den Markern)

# Ausschnitt im Marker-Quadrat, in mm (0 = Aussenkante oben links)
AUSSCHNITT_X0_MM = ARUCO_GROESSE_MM                  # Innenkante der linken Marker
AUSSCHNITT_B_MM  = ARUCO_LUECKE_MM                   # bis zur Innenkante der rechten Marker
AUSSCHNITT_Y0_MM = (AUSSEN_MM - HOEHE_MM) / 2        # mittig

BREITE_PX = round(AUSSCHNITT_B_MM * PIXEL_PRO_MM)    # Grösse des neuen Bildes in Pixel
HOEHE_PX  = round(HOEHE_MM * PIXEL_PRO_MM)

# Der Detektor wird nur einmal erstellt und für jedes Bild wiederverwendet.
# DICT_5X5_50 muss zur gedruckten Vorlage passen.
_parameter = cv2.aruco.DetectorParameters()
_parameter.cornerRefinementMethod = cv2.aruco.CORNER_REFINE_SUBPIX   # Ecken auf Bruchteile eines Pixels genau
_detektor = cv2.aruco.ArucoDetector(cv2.aruco.getPredefinedDictionary(cv2.aruco.DICT_5X5_50), _parameter)


def bild_lesen(jpeg):
    """JPEG-Bytes vom Handy -> Bild (numpy-Array, Farben BGR). None, wenn das Bild kaputt ist."""
    if not jpeg:   # leere Nachricht: OpenCV wuerde mit einer Ausnahme abbrechen
        return None
    try:
        return cv2.imdecode(np.frombuffer(jpeg, dtype=np.uint8), cv2.IMREAD_COLOR)
    except cv2.error:
        return None


def marker_finden(bild):
    """Sucht die Marker im Bild.

    Rückgabe: (ecken, ids, marker)
      marker = {ID: 4 Ecken als (x, y)}, aber nur wenn genau die Marker 0, 1, 2 und 3 je einmal
               gefunden wurden. Sonst None (z. B. ein Marker verdeckt oder ein fremder Marker im Bild).
      ecken, ids: alles Gefundene, so wie OpenCV es liefert. Braucht man nur zum Einzeichnen.
    """
    ecken, ids, _ = _detektor.detectMarkers(bild)
    if ids is None or sorted(int(i) for i in ids.flatten()) != [0, 1, 2, 3]:
        return ecken, ids, None
    marker = {int(nummer): e[0] for nummer, e in zip(ids.flatten(), ecken)}
    return ecken, ids, marker


def rahmen(marker, crop_x, crop_y):
    """Rahmen um alle Marker plus RAND, in Koordinaten des ganzen Videos.

    Das Handy schickt ab dem nächsten Bild nur noch diesen Ausschnitt statt des ganzen 4K-Bildes:
    weniger Daten, darum mehr Bilder pro Sekunde. crop_x/crop_y = wo der aktuelle Ausschnitt im
    Video liegt, damit der Rahmen wieder in Video-Koordinaten umgerechnet werden kann.
    """
    punkte = np.concatenate(list(marker.values()))   # alle 16 Ecken (4 Marker x 4 Ecken)
    x_min, y_min = punkte.min(axis=0)
    x_max, y_max = punkte.max(axis=0)
    return {
        "x": int(x_min - RAND + crop_x),
        "y": int(y_min - RAND + crop_y),
        "b": int(x_max - x_min + 2 * RAND),
        "h": int(y_max - y_min + 2 * RAND),
    }


class Entzerrung:
    """Perspektiv-Korrektur. Eine pro Handy-Verbindung, weil sie sich die geglätteten Ecken merkt.

    Ohne Glätten zittern die erkannten Ecken von Bild zu Bild um Bruchteile eines Pixels. Das würde
    das entzerrte Bild und damit den gemessenen Linienabstand leicht wackeln lassen.
    """

    # Wohin die vier äussersten Marker-Ecken im entzerrten Bild kommen: in die vier Bildecken
    _VERSCHIEBUNG = np.array([AUSSCHNITT_X0_MM, AUSSCHNITT_Y0_MM]) * PIXEL_PRO_MM
    _ZIEL = (np.array([[0, 0], [ZIEL_GROESSE, 0], [ZIEL_GROESSE, ZIEL_GROESSE], [0, ZIEL_GROESSE]])
            - _VERSCHIEBUNG).astype(np.float32)

    def __init__(self):
        self.glatt = None    # geglättete äussere Ecken in Video-Koordinaten, None = noch kein Bild

    def entzerren(self, bild, marker, crop_x, crop_y):
        """Gibt das entzerrte Bild zurück (ZIEL_GROESSE x ZIEL_GROESSE Pixel, PIXEL_PRO_MM Pixel pro mm)."""
        # Von jedem Marker die äusserste Ecke nehmen. OpenCV liefert die Ecken eines Markers
        # immer in dieser Reihenfolge: 0 oben links, 1 oben rechts, 2 unten rechts, 3 unten links.
        quelle = np.array([marker[0][0], marker[1][1], marker[3][2], marker[2][3]], dtype=np.float32)

        # Glätten in Video-Koordinaten: der Ausschnitt kann sich von Bild zu Bild verschieben,
        # die Marker im Video bleiben aber (fast) stehen
        quelle_video = quelle + [crop_x, crop_y]
        # Erstes Bild, oder das Handy wurde bewegt (angestossen): sofort die neuen Ecken nehmen. Sonst zöge die
        # Glättung die alten Ecken noch viele Bilder lang mit, und der Abstand wäre so lange falsch.
        if self.glatt is None or np.abs(quelle_video - self.glatt).max() > SPRUNG_PX:
            self.glatt = quelle_video
        else:
            self.glatt = self.glatt * GLAETTUNG + quelle_video * (1 - GLAETTUNG)   # gleitender Mittelwert
        quelle_glatt = (self.glatt - [crop_x, crop_y]).astype(np.float32)        # zurück in den Ausschnitt

        matrix = cv2.getPerspectiveTransform(quelle_glatt, self._ZIEL)
        return cv2.warpPerspective(bild, matrix, (BREITE_PX, HOEHE_PX))
