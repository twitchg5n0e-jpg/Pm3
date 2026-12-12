"""Abstand der zwei Linien auf der Probe messen. Die eigentliche Erkennung steckt in LineDetection/
(main.py, Einstellungen in config.py). Diese Datei passt sie nur an den Live-Betrieb an.

Gemessen wird im entzerrten Bild aus kamera.py. Dort ist der Massstab fest, darum stimmt mm ohne
eigene Kalibrierung. Nur dass die Probe näher an der Kamera liegt als die Marker, gleicht kamera.TIEFEN_FAKTOR aus.

Ablauf pro Probe:
  1. Suchen:     in jedem Bild wird im ganzen Bild nach einem Linienpaar gesucht ("suche"). Ist eins
                 gefunden, wird es gehalten und nur noch dieses verfolgt, bis es bestaetigt ist ("gefunden").
                 Es wird nicht weiter nach anderen Paaren gesucht (erst wieder nach neu())
  2. bestaetigen(): der Benutzer sagt, das gefundene Paar ist richtig ("Probe gut sichtbar")
  3. Verfolgen:  ab jetzt wird nur noch dieses Paar von Bild zu Bild verfolgt ("verfolgt" / "verloren").
                 Ein anderes Paar wird nie übernommen, damit der Weg nicht plötzlich springt.
  4. neu():      Paar vergessen, für die nächste Probe
"""
import pathlib
import sys

import cv2

import kamera

VORSCHAU_BREITE = 360        # Breite des Vorschaubildes fürs Handy (Pixel), klein = wenig Daten
VORSCHAU_QUALITAET = 70      # JPEG-Qualität der Vorschau (0-100)

# LineDetection/ liegt neben webserver/. Ihre Dateien heissen main.py und config.py,
# darum hier unter anderem Namen importieren, damit man sie nicht verwechselt.
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent / "LineDetection"))
import config as _config        # noqa: E402
import main as _linien          # noqa: E402

_config.PRINT_DETAILS = False                       # sonst Dutzende Zeilen pro Bild im Terminal
_config.SHOW_INTERMEDIATE_IMAGES = False            # keine eigenen Fenster (die macht server.py)
_config.MM_PER_PIXEL = kamera.TIEFEN_FAKTOR / kamera.PIXEL_PRO_MM   # Massstab auf der Probe (siehe kamera.py)
_config.MODE = "AUTO"                               # beide Arten suchen, bis das Handy die Farbe meldet
# Filter und Grenzen der Erkennung wie im ganzen Marker-Quadrat (900 Pixel), auch wenn kamera.py nur einen
# schmalen Ausschnitt liefert: der Massstab ist derselbe (siehe REFERENCE_SIZE in LineDetection/config.py)
_config.REFERENCE_SIZE = kamera.ZIEL_GROESSE


def _marker_bereiche():
    """Wo im entzerrten Bild ArUco-Marker liegen, als Anteile wie config.IGNORE_REGIONS. Ihr schwarz-weisses
    Muster enthält längliche Felder, die wie ein Linienpaar aussehen können: dort keine Linien suchen.
    Der Ausschnitt aus kamera.py liegt nur zwischen den Markern, die Liste ist dann leer."""
    g, a = kamera.ARUCO_GROESSE_MM, kamera.AUSSEN_MM
    bereiche = []
    for x, y in ((0, 0), (a - g, 0), (0, a - g), (a - g, a - g)):      # linke obere Ecke jedes Markers (mm)
        links = max(0.0, (x - kamera.AUSSCHNITT_X0_MM) / kamera.AUSSCHNITT_B_MM)
        rechts = min(1.0, (x + g - kamera.AUSSCHNITT_X0_MM) / kamera.AUSSCHNITT_B_MM)
        oben = max(0.0, (y - kamera.AUSSCHNITT_Y0_MM) / kamera.HOEHE_MM)
        unten = min(1.0, (y + g - kamera.AUSSCHNITT_Y0_MM) / kamera.HOEHE_MM)
        if links < rechts and oben < unten:
            bereiche.append((links, oben, rechts, unten))
    return bereiche


_config.IGNORE_REGIONS = _marker_bereiche()

# Farbe der Probe (Handy: "Farbe der Probe", Befehl "set farbe"). Auf einer schwarzen Probe sind die Striche
# hell, auf einer weissen dunkel. Ist die Farbe bekannt, wird nur diese Art gesucht: halb so viel Rechenzeit
# und nur ein Drittel der falschen Paare (gemessen mit tests/linien_training.py).
KONTRASTART = {"schwarz": "WHITE_ON_BLACK", "weiss": "BLACK_ON_WHITE"}


def probenfarbe(farbe):
    """Farbe der Probe vom Handy übernehmen: 'schwarz' oder 'weiss', sonst werden beide Arten gesucht.
    Gilt für alle Handys, wie die Einstellungen in C++ (es gibt nur einen Prüfstand)."""
    _config.MODE = KONTRASTART.get(farbe, "AUTO")


class Linienmessung:
    """Eine pro Handy-Verbindung, weil sie sich das Linienpaar von Bild zu Bild merkt."""

    def __init__(self):
        self.tracker = _linien.create_tracker()   # Zustand der Verfolgung (siehe LineDetection/main.py)
        self.paar = None                          # zuletzt gefundenes Linienpaar, nur zum Einzeichnen
        self.abstand_px = None

    @property
    def status(self):
        """'suche', 'gefunden', 'verfolgt' oder 'verloren'"""
        return self.tracker["status"]

    @property
    def bestaetigt(self):
        """True, sobald der Benutzer ein Paar bestätigt hat (bis neu())."""
        return self.tracker["confirmed"]

    @property
    def art(self):
        """Was für eine Probe erkannt wurde: 'schwarz auf weiss', 'weiss auf schwarz' oder None."""
        if not self.paar:
            return None
        return "weiss auf schwarz" if self.paar[0].get("mode") == "WHITE_ON_BLACK" else "schwarz auf weiss"

    @property
    def bereit(self):
        """Darf der Test starten? Nur wenn das bestätigte Paar im letzten Bild wiedergefunden wurde."""
        return self.bestaetigt and self.status == "verfolgt"

    def messen(self, entzerrt):
        """Abstand der Linien in mm, None = in diesem Bild kein Paar.

        Braucht je nach Bild einige zehn Millisekunden, darum ruft server.py das in einem eigenen
        Thread auf. Ein Fehler in einem einzelnen Bild darf die Live-Messung nicht beenden.
        """
        try:
            self.paar, self.abstand_px = _linien.process_frame(entzerrt, self.tracker)
            # Gefundenes Paar wird bis zur Bestaetigung gehalten: auch in einem Bild ohne Paar einzeichnen,
            # damit der Benutzer weiter sieht, was er bestaetigt
            if self.paar is None and self.status == "gefunden":
                self.paar = self.tracker["pair"]
        except Exception as fehler:
            print("Fehler in der Linienerkennung:", fehler)
            self.paar, self.abstand_px = None, None
        return None if self.abstand_px is None else float(self.abstand_px) * _config.MM_PER_PIXEL

    def bestaetigen(self):
        """Gefundenes Paar bestätigen. False, wenn gerade keins gefunden ist."""
        return _linien.confirm_tracker(self.tracker)

    def neu(self):
        """Paar vergessen und wieder im ganzen Bild suchen (neue Probe)."""
        _linien.reset_tracker(self.tracker)

    def zeichnen(self, entzerrt):
        """Entzerrtes Bild mit eingezeichneten Linien und Abstand, für das Fenster am Pi."""
        return _linien.draw_results(entzerrt, self.paar, self.abstand_px)

    def vorschau(self, entzerrt):
        """Kleines JPEG mit eingezeichneten Linien fürs Handy: damit der Benutzer sieht, welches
        Paar er bestätigt."""
        bild = self.zeichnen(entzerrt)
        hoehe = round(bild.shape[0] * VORSCHAU_BREITE / bild.shape[1])
        bild = cv2.resize(bild, (VORSCHAU_BREITE, hoehe), interpolation=cv2.INTER_AREA)
        return cv2.imencode(".jpg", bild, [cv2.IMWRITE_JPEG_QUALITY, VORSCHAU_QUALITAET])[1].tobytes()
