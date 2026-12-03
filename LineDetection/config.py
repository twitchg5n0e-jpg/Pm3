# ==========================================
# Version 0.6 - Connected Components
# ==========================================
# Alle Grössenangaben sind relativ zur Bildgrösse,
# damit die Werte für kleine und grosse Bilder passen.
#
# Werte mit "Trainiert" im Kommentar wurden mit tests/linien_training.py
# bestimmt: an 800 künstlichen Bildern mit bekanntem Abstand und (wie im
# Betrieb) bekannter Farbe der Probe. Alle echten Testfotos
# (test_messung.py, tests/fotos_marker.py) und die Testvorlage mussten
# dabei weiter stimmen.

# Kontrastart der Probe:
# "BLACK_ON_WHITE"  helle Probe mit dunklen Strichen
# "WHITE_ON_BLACK"  dunkle Probe mit hellen Strichen
# "AUTO"            beides wird gesucht, das Paar mit den saubereren
#                   Kanten und dem stärkeren Kontrast gilt. Kostet beim
#                   Suchen etwa die doppelte Rechenzeit, beim Verfolgen
#                   nichts (die Kontrastart des Paars ist dann bekannt).
# Der Webserver stellt die Art nach der am Handy gewählten Farbe der
# Probe ein (webserver/linienmessung.py, probenfarbe); "AUTO" gilt
# dort nur, solange noch keine Farbe gewählt ist.
MODE = "AUTO"

# Schwelle relativ zur mittleren Bildhelligkeit (Median):
# Ein Pixel gilt als "schwarz", wenn sein hellster Farbkanal
# dunkler ist als Faktor * Median.
# Es wird zuerst der erste (strengste) Faktor probiert. Wird damit
# kein Linienpaar gefunden (z.B. glänzende, nur dunkelgraue
# Markierungen), kommt der nächste an die Reihe.
# (0.20 zuerst: Bei hartem Seitenlicht hängt der Schlagschatten der
# Probe mit 0.30 schon am Strich und verfälscht dessen Richtung.)
# Trainiert: [0.20, 0.40] statt [0.20, 0.30, 0.40, 0.50]. Gleich viele
# richtige Paare, aber beim Suchen rund 30 % weniger Schwellen
# durchzurechnen: Schwache Striche findet das zweite Verfahren
# (LOCAL_THRESHOLD_FACTORS) ohnehin besser.
THRESHOLD_FACTORS = [0.20, 0.40]

# Ein Paar gilt erst, wenn dasselbe Paar auch mit einem um
# CONFIRM_STEP lockereren oder strengeren Faktor gefunden wird
# und sich der Abstand höchstens um CONFIRM_TOLERANCE (Anteil) ändert.
# Das verhindert falsche Paare, kostet aber etwa die doppelte Rechenzeit.
# CONFIRM_STEP = 0 schaltet die Kontrolle aus (im Training gab es dann
# fünfmal so viele falsche Paare).
# Trainiert: 0.05 statt 0.10 und 0.003 statt 0.01. Der kleinere Schritt
# spart Rechenzeit, die strengere Toleranz verwirft mehr falsche Paare.
CONFIRM_STEP = 0.05
CONFIRM_TOLERANCE = 0.003

# Gelingt die Kontrolle mit CONFIRM_STEP nicht, wird sie mit diesem
# kleineren Schritt wiederholt (hilft bei glänzenden Markierungen).
# Kostet nur Zeit, wenn die erste Kontrolle scheitert. 0 = aus.
# Trainiert: aus (vorher 0.05). Mit CONFIRM_STEP = 0.05 bringt ein
# zweiter Schritt nichts mehr; 0.025 liess mehr falsche Paare durch.
CONFIRM_SMALL_STEP = 0.0

# Zweites Verfahren, falls mit THRESHOLD_FACTORS nichts gefunden wird
# (schwacher Kontrast, Hintergrund so dunkel wie die Striche,
# ungleichmässiges Licht): Jedes Pixel wird mit der Helligkeit seiner
# direkten Umgebung verglichen statt mit dem ganzen Bild. Ein Pixel
# gilt als Strich, wenn es dunkler ist als Faktor * Umgebung.
# Leere Liste [] = aus.
# Trainiert: [0.60, 0.75, 0.90] statt [0.50, 0.65, 0.80]. Damit werden
# auch Striche gefunden, die nur wenig dunkler sind als die Probe;
# Zufallstreffer sortiert die Kontrolle (CONFIRM_STEP) aus.
LOCAL_THRESHOLD_FACTORS = [0.60, 0.75, 0.90]

# Bildgrösse in Pixel, auf die sich alle *_RATIO-Werte unten beziehen
# (Anteil der Bildbreite, -fläche, -diagonale). None = das Bild selbst.
# Der Webserver setzt 900: Die Werte stammen aus entzerrten Bildern mit
# 900 x 900 Pixeln (10 Pixel pro mm). Schneidet kamera.py nur einen
# schmalen Streifen zwischen den Markern aus (300 Pixel breit), bleiben
# die Striche gleich gross. Ohne diese Angabe würden Filter und Grenzen
# mit dem Streifen um zwei Drittel kleiner, und die Erkennung fand in
# den Trainingsbildern nur noch 106 statt 238 von 258 Paaren.
REFERENCE_SIZE = None

# Grösse der "direkten Umgebung" (Anteil der Bildbreite). Muss deutlich
# grösser sein als die Strichdicke, aber kleiner als die Probenbreite:
# Sonst zählt eine dunklere Probe vor hellem Hintergrund selbst als
# "Strich" und die Markierungen gehen darin unter.
# Trainiert: 0.025 statt 0.05. Im entzerrten Bild (900 Pixel, 10 Pixel
# pro mm) sind das 23 Pixel: genug für Striche bis 2 mm, und schmaler
# als eine 4 mm breite Probe (Typ 5A, 40 Pixel). 0.05 war breiter.
LOCAL_KERNEL_RATIO = 0.025

# Das zweite Verfahren sucht nicht, wo die Umgebung selbst fast schwarz
# ist (dunkler als dieser Grauwert, 0..255): Dort ist kein Strich zu
# sehen, aber schon Bildrauschen wäre "dunkler als Faktor * Umgebung".
# Beispiel: helle Striche gesucht (am Handy Farbe "schwarz"), aber im
# Bild überbelichtetes weisses Papier. Ohne diese Grenze fand die
# Erkennung dort in drei von vier Bildern ein Schein-Paar. 0 = aus.
LOCAL_MIN_BACKGROUND = 30

# Bei einer gelockerten Schwelle muss eine Fläche mindestens diesen
# Anteil wirklich schwarzer Pixel (strengste Schwelle) enthalten
MIN_CORE_RATIO = 0.05

# Grösse des Filters gegen kleine Störungen (Anteil der Bildbreite)
MORPH_KERNEL_RATIO = 0.0015

# Flächenerkennung: Mindestfläche (Anteil der Bildfläche)
MIN_COMPONENT_AREA_RATIO = 0.00002

# Grössere Flächen werden ignoriert (Anteil der Bildfläche)
MAX_COMPONENT_AREA_RATIO = 0.05

# Flächen ignorieren, deren umschliessendes Rechteck grösser ist
# (Anteil der Bildfläche), z.B. ein dünner Rahmen um das ganze Bild
MAX_COMPONENT_BOX_RATIO = 0.50

# Linien ignorieren, die den Bildrand berühren
# (abgeschnittene Linien, Spannbacken, dunkler Bildrand)
IGNORE_BORDER_COMPONENTS = True

# Gesperrte Bereiche: Linien, deren Mittelpunkt hier liegt, werden
# ignoriert. Rechtecke als Anteile der Bildgrösse
# (links, oben, rechts, unten), z.B. (0, 0, 0.33, 0.33) = Ecke oben
# links. Der Webserver sperrt so die ArUco-Marker, soweit sie im
# entzerrten Bild liegen.
IGNORE_REGIONS = []

# Grösster Filter beim Abtrennen dünner Anhängsel an einer Linie
# (Anteil der Bildbreite)
MAX_THIN_PART_RATIO = 0.02

# Mindestlänge einer Linie (Anteil der Bilddiagonale)
MIN_LINE_LENGTH_RATIO = 0.015

# Mindest-Streckung Länge / Breite
# Trainiert: 1.5 statt 3.0. Auf einer 4 mm breiten Probe (Typ 5A) ist
# ein 1.5 mm dicker Strich nur 2.7-mal so lang wie dick, und im
# unscharfen Bild misst die Fläche oft unter 2. Im Training war das der
# häufigste Grund, dass kein Paar gefunden wurde. Noch kleiner (1.25)
# findet nicht mehr, aber mehr Flecken.
MIN_ELONGATION = 1.5

# Mindestgeradheit zwischen 0 und 1
# (1 = gerader, gleichmässig dicker Balken)
# Trainiert: 0.40 statt 0.25. Hängt ein Schatten oder ein anderer Strich
# an der Markierung, wird die Fläche so öfter in gerade Stücke zerlegt
# (remove_thin_parts in main.py), statt schief vermessen zu werden.
MIN_STRAIGHTNESS = 0.40

# Ein Strich ist auf beiden Seiten heller als in der Mitte (bei hellen
# Strichen dunkler). Die schwächere Seite muss mindestens diesen Anteil
# des Kontrasts der stärkeren haben (siehe is_two_sided in main.py).
# Sonst ist es nur der Rand einer grossen dunklen Fläche: Zwei solche
# Ränder (z.B. eines Rechtecks im Hintergrund) ergaben im Training
# falsche Paare. Echte Striche in allen Testfotos: 0.94 bis 1.00.
# 0 = aus.
MIN_SIDE_CONTRAST = 0.5


# Kalibrierung
MM_PER_PIXEL = 0.25

# Linienauswahl

# Mindestfläche einer Linie im Verhältnis zur grössten gefundenen Linie
# Trainiert: aus (0, vorher 0.20). Mit 0.20 fielen dünne, kurze Striche
# weg, sobald irgendwo eine grosse längliche Fläche lag (Klemme,
# Schatten). Kleine Flecken halten die anderen Grenzen fern.
MIN_RELATIVE_AREA = 0.0

# (gilt auch beim Verfolgen von Bild zu Bild: 6.0 fand im Training ein
# Paar mehr, liess aber in nachgestellten Zugversuchen zwei Bilder mehr
# als 0.1 mm danebenliegen; darum bleibt es bei 5.0)
MAX_ANGLE_DIFFERENCE = 5.0

# Nur bei der Paarwahl: Ist ein Strich weniger als so viel mal länger als
# dick, wächst die erlaubte Winkeldifferenz (MAX_ANGLE_DIFFERENCE * Wert
# / Streckung, bei Streckung 2 also 10 Grad). Die Richtung einer kurzen,
# dicken Fläche ist ungenau; die Nachmessung bestimmt sie danach genau.
# Im Training: 4 Paare mehr gefunden, keins mehr falsch. 0 = aus.
SHORT_LINE_ELONGATION = 4.0
# Trainiert: 0.60 statt 0.40 (ein Strich, der nicht über die ganze
# Probe geht oder an einer Glanzstelle abbricht, ist kürzer als der
# andere)
MAX_LENGTH_DIFFERENCE = 0.60
MAX_THICKNESS_DIFFERENCE = 0.60
# (0.30 statt 0.60: schief geklebte Markierungen verschieben sich
# bei grosser Dehnung gegeneinander)
MIN_OVERLAP_RATIO = 0.30

# Gewichtung (Summe = 1)
ANGLE_WEIGHT = 0.40
LENGTH_WEIGHT = 0.10
THICKNESS_WEIGHT = 0.20
OVERLAP_WEIGHT = 0.30

# Zuschlag für Paare, die dünner sind als das dickste gültige Paar
# (0 = Dicke spielt keine Rolle)
THIN_PAIR_WEIGHT = 2.0

# Schlechtere Paare werden verworfen (0 = perfekt passend, 1.0 = aus).
# Ein strenger Wert wie 0.45 verhindert falsche Paare, wenn eine
# Markierung fehlt, lehnt aber auch eine leicht gekippte Kamera ab.
MAX_PAIR_SCORE = 1.0

# Nachmessung der beiden gefundenen Markierungen im Originalbild

# Zugabe an beiden Bandenden für den Ausschnitt (Anteil der Länge)
REFINE_END_MARGIN = 0.10

# Helle Umgebung über und unter dem Band im Ausschnitt
# (Anteil der Banddicke)
REFINE_SURROUND_RATIO = 0.75

# Grösste halbe Höhe des Messfensters an einer Bandkante (Anteil der
# Banddicke). Muss unter 0.5 bleiben, sonst reicht das Fenster bis zur
# anderen Kante.
REFINE_MAX_REACH_RATIO = 0.45

# So oft wird die Nachmessung wiederholt (2 = im zweiten Durchgang
# liegt der Ausschnitt schon genau auf dem Band)
REFINE_PASSES = 2

# Glättung entlang des Bands (Anteil der Banddicke)
REFINE_SMOOTH_RATIO = 0.33

# Das Band muss deutlich dunkler sein als seine Umgebung
# (Helligkeit Band / Helligkeit Umgebung höchstens so gross)
REFINE_MAX_BAND_LEVEL = 0.70

# Erlaubte Abweichung eines Kantenpunkts von der Kantengeraden
# (Anteil der Banddicke, mindestens 1 Pixel)
REFINE_EDGE_TOLERANCE = 0.05

# Mindestanteil der Bandlänge mit sauberen, geraden Kanten.
# Darunter bleibt es beim Ergebnis der Flächenerkennung.
REFINE_MIN_GOOD_RATIO = 0.50

# Grösste erlaubte Verschiebung der Mittelachse quer zum Band
# (Anteil der Banddicke). Darüber bleibt es beim alten Ergebnis.
REFINE_MAX_SHIFT_RATIO = 0.50

# Die nachgemessene Banddicke darf höchstens so viel mal grösser sein
# als die Dicke der Fläche aus dem Binärbild. Darüber bleibt es beim
# alten Ergebnis.
REFINE_MAX_THICKNESS_GROWTH = 3.0

# Verfolgung von Bild zu Bild (process_frame, für Live-Bilder)

# Die Werte mit "Trainiert" hier unten stammen aus nachgestellten
# Zugversuchen (tests/linien_training.py --verfolgung): 30 Bilder bis
# 5 % Dehnung mit Kamera-Zittern, Flackern, Rauschen und JPEG. In 320
# solchen Zugversuchen gingen damit 1.5 % statt 5.4 % der Bilder
# verloren, und kein Bild lag mehr als 0.1 mm daneben (vorher 2).

# Suchfenster um die letzte Position der Linie: Zugabe auf allen
# Seiten (Anteil der Linienlänge). Zuerst wird im kleinsten Fenster
# gesucht; ist die Linie dort nicht, im nächstgrösseren.
# Trainiert: zuerst 0.25 (vorher [0.50, 1.00, 2.00]). Im kleinen Fenster
# liegen weniger fremde Flächen, die Linie bewegt sich pro Bild kaum.
TRACK_SEARCH_RATIOS = [0.25, 0.50, 1.00, 2.00]

# Schwelle beim Verfolgen: Sie muss mindestens so weit über der
# gemessenen Helligkeit des Bands liegen (0 = Band, 1 = Umgebung),
# sonst wird sie für diese Linie angehoben. Hilft bei ungleichmässigem
# Licht und glänzenden Markierungen. 0 = aus (dann gilt immer die
# Schwelle, mit der das Paar gefunden wurde).
TRACK_THRESHOLD_LEVEL = 0.15

# Lücken entlang des Bands bis zu dieser Grösse werden beim
# Verfolgen geschlossen (Anteil der Banddicke, 0 = aus)
# Trainiert: aus (vorher 0.50). Das Schliessen verband das Band öfter
# mit Schatten oder Flecken daneben, als dass es Lücken flickte.
TRACK_CLOSE_RATIO = 0.0

# Grösste erlaubte Änderung von Länge und Dicke von Bild zu Bild
# Trainiert: 0.50 statt 0.35. Teilt eine Glanzstelle den Strich, ist
# die Fläche in diesem Bild deutlich kürzer; die Linie war dann jedes
# Mal "verloren". Der gemessene Abstand kommt ohnehin aus der
# Nachmessung der Kanten, nicht aus dieser Länge.
TRACK_MAX_CHANGE = 0.50

# Grösste erlaubte Änderung des Abstands von Bild zu Bild (Anteil).
# Grössere Sprünge gelten als "verloren" (z.B. Sprung auf ein anderes
# dunkles Objekt). Im echten Zugversuch ändert sich der Abstand pro
# Bild viel weniger; ein kleinerer Wert (z.B. 0.02) ist dann sicherer.
TRACK_MAX_DISTANCE_CHANGE = 0.05

# Nach so vielen verlorenen Bildern wird zusätzlich im ganzen Bild
# nach den bestätigten Markierungen gesucht
# Trainiert: 1 statt 5. Kürzere Aussetzer; ein anderes Paar wird dabei
# trotzdem nie übernommen (TRACK_RELOCK_DISTANCE_CHANGE).
TRACK_MAX_LOST_FRAMES = 1

# Nach längerem Verlust wird zusätzlich im ganzen Bild gesucht. Das
# gefundene Paar gilt nur als die bestätigten Markierungen, wenn die
# Banddicke passt und der Abstand höchstens um diesen Anteil anders ist.
TRACK_RELOCK_DISTANCE_CHANGE = 0.05

# False: Die Verfolgung beginnt erst nach confirm_tracker().
# True: Das erste gefundene Paar wird ohne Bestätigung verfolgt.
TRACK_AUTO_CONFIRM = False

# Anzeige
SHOW_INTERMEDIATE_IMAGES = True

# Detail-Ausgaben im Terminal (jede Komponente, jedes Paar).
# Für den Live-Betrieb auf False setzen.
PRINT_DETAILS = True

# Ausgabe
OUTPUT_FOLDER = "results"
