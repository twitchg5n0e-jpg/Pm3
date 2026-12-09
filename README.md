# Pm3 – Prüfstand

Zug-Prüfstand mit Raspberry Pi 4. Das Handy ist Bedienoberfläche und Kamera: Es misst optisch,
wie weit sich zwei Linien auf der Probe voneinander entfernen. Der Pi fährt den Motor, misst die Kraft
und speichert jeden Test als CSV.

**Inhalt:** [Starten](#starten) · [Ordnerstruktur](#ordnerstruktur) · [Wo kommt was rein?](#wo-kommt-was-rein) ·
[Zusammenspiel](#zusammenspiel) · [Ablauf eines Tests](#ablauf-eines-tests) · [Prüfung und Messdaten](#prüfung-und-messdaten) ·
[Probe und Markierungen](#probe-und-markierungen) · [Ohne Prüfstand testen](#ohne-prüfstand-testen)

Was noch geschätzt oder nicht umgesetzt ist, steht in [`PLATZHALTER.md`](PLATZHALTER.md). Die Belegung der Pins (Motor, Wägezelle, Endschalter, LEDs, Taster) steht in [`PINMAP.md`](PINMAP.md).

## Starten

Einmalig auf dem Pi einrichten:

```bash
sudo apt install g++ cmake python3-venv openssl   # cmake ist optional, start.sh baut sonst direkt mit g++
sudo usermod -aG gpio $USER                        # Zugriff auf /dev/gpiomem, danach neu anmelden
chmod +x start.sh                                  # falls ./start.sh "Permission denied" meldet
```

Danach im Projektordner:

```bash
./start.sh          # am Prüfstand (Raspberry Pi 4)
SIM=1 ./start.sh    # ohne Prüfstand: Motor, Wägezelle und Endschalter simuliert, auf jedem Linux-Rechner
```

Dann am Handy `https://<IP des Pi>:8443` öffnen und die Zertifikatswarnung bestätigen.

- **Beenden:** `Ctrl+C` (oder `kill` auf `start.sh`). Ein laufender Test wird noch gespeichert.
- **Befehle im Terminal:** gehen auch ohne Handy. Die Liste steht oben in `steuerung/src/eingabe/befehle.hpp`.
- **Zweiter Start:** bricht mit «Port 7000 belegt» ab, damit nie zwei Programme dieselben Pins bedienen.

## Ordnerstruktur

```
Pm3/
├── start.sh                 baut alles, legt beim ersten Start venv/ und Zertifikat an, startet Webserver und Steuerung
├── README.md                diese Datei
├── PLATZHALTER.md           geschätzte Werte und offene TODOs
│
├── steuerung/               C++-HAUPTPROGRAMM: Motor, Kraft, Ablauf des Tests, CSV
│   ├── CMakeLists.txt       Bauanleitung: jede neue .cpp-Datei hier unter QUELLEN eintragen
│   ├── src/
│   │   ├── main.cpp             nur die Zustandsmaschine: WANN der Zustand wechselt
│   │   ├── einstellungen.hpp    Werte zum Ändern (Geschwindigkeit, Grenzen, Zeiten)
│   │   ├── daten.hpp / .cpp     Zustand, Probe, Einstellungen des Tests, Messwerte, laufender Test
│   │   ├── eingabe/befehle      Befehle aus Terminal und Netz holen, "set ..." speichern
│   │   ├── ausgabe/meldungen    Meldungen ins Terminal und als JSON ans Handy
│   │   ├── messung/auswertung   alle Rechnungen: Spannung, Dehnung, Messlänge, Höchstkraft, Bruch
│   │   ├── messung/csv          CSV-Datei des Tests schreiben
│   │   ├── pruefung/ablauf      was in jedem Zustand geprüft, gemessen und gefahren wird
│   │   ├── hardware/
│   │   │   ├── pins.hpp         alle Pins und Hardware-Werte an einem Ort
│   │   │   ├── bedienung/       LEDs, Taster Start / Up / Down, Not-Aus, Schlüsselschalter
│   │   │   ├── gpio/            Pins des Raspberry Pi 4 schalten und lesen
│   │   │   ├── motor/           Schrittmotor mit Treiber DRV8434S
│   │   │   └── sensoren/        Wägezelle (HX711) und Endschalter
│   │   └── netzwerk/            TCP-Verbindung zum Webserver (127.0.0.1:7000)
│   └── simulation/          simulierte Hardware, ersetzt hardware/gpio/ bei SIM=1
│
├── webserver/               PYTHON-WEBSERVER: verbindet Handy, Kamera-Auswertung und C++
│   ├── server.py            liefert die Handy-Seite, nimmt Kamerabilder und Knöpfe an, Downloads
│   ├── kamera.py            4 ArUco-Marker finden, Bild entzerren (fester Massstab 10 px/mm)
│   ├── linienmessung.py     Linienabstand im entzerrten Bild messen (benutzt LineDetection/)
│   ├── cpp_verbindung.py    Verbindung zu C++, verbindet sich nach Abbruch selbst neu
│   └── diagramme.py         Diagramme und E-Modul als PDF aus der CSV
│
├── web/
│   └── index.html           HANDY-SEITE: Eingabe, Kamera, Live-Messung, Ergebnis
│
├── LineDetection/           LINIENERKENNUNG (auch allein nutzbar: python main.py --image ...)
│   ├── main.py              Erkennung und Verfolgung des Linienpaars
│   ├── config.py            alle Zahlen der Erkennung
│   ├── test_messung.py      Test mit den Testfotos
│   ├── test_images/         Testfotos
│   ├── results/             Ergebnisbilder der Tests
│   └── main_alt/, config_alt/, alte Testbilder codes/    alte Stände, werden nicht benutzt
│
├── datenverarbeitung/       einzelnes Skript: E-Modul und Diagramm aus einer CSV, mit Beispiel Test.csv
├── tests/                   automatische Tests ohne Prüfstand (siehe unten)
└── werkzeuge/motor_tasten/  einzelnes Testprogramm für Motor und Wägezelle (make run), eigenes README
```

Beim Betrieb entstehen dazu (nicht im Repository): `venv/`, `cert.pem`, `key.pem`, `steuerung/build/` und
`daten/` mit den Messungen in `daten/messungen/`.

## Wo kommt was rein?

Die Regel für die Steuerung: **`main.cpp` entscheidet nur, wann der Zustand wechselt.** Dort steht keine Rechnung
und keine Zahl. Was in einem Zustand passiert, steht in der Datei dahinter.

| Ich will … | Das gehört in … |
| --- | --- |
| einen Wert ändern (Geschwindigkeit, Grenze, Wartezeit) | `steuerung/src/einstellungen.hpp` |
| einen Pin oder Hardware-Wert ändern (Motorstrom, Kraftfaktor) | `steuerung/src/hardware/pins.hpp` |
| etwas ausrechnen (z. B. E-Modul, neue Kenngrösse) | `steuerung/src/messung/auswertung` |
| etwas anderes in die CSV schreiben | `steuerung/src/messung/csv`, dazu `webserver/diagramme.py` und `tests/pruefablauf.py` anpassen |
| einen neuen Befehl oder ein neues `set …` | `steuerung/src/eingabe/befehle` (Liste oben in `befehle.hpp` ergänzen) |
| eine neue Meldung ans Handy | `steuerung/src/ausgabe/meldungen`, anzeigen in `web/index.html` |
| etwas, das in einem Zustand passiert (prüfen, messen, Motor fahren) | `steuerung/src/pruefung/ablauf` |
| einen neuen Zustand oder Wechsel | `steuerung/src/main.cpp`, Name des Zustands in `daten.hpp` und `daten.cpp`, Ansicht in `web/index.html` |
| Daten, die mehrere Dateien brauchen | `steuerung/src/daten.hpp` |
| einen neuen Sensor oder Treiber | eigener Ordner unter `steuerung/src/hardware/`, dazu in `steuerung/simulation/` nachbilden |
| Marker oder Entzerrung ändern | `webserver/kamera.py` |
| die Linienerkennung einstellen | `LineDetection/config.py` (Anbindung an den Live-Betrieb: `webserver/linienmessung.py`) |
| Diagramme oder die E-Modul-Rechnung im PDF ändern | `webserver/diagramme.py` |
| die Handy-Oberfläche ändern | `web/index.html` |
| einen neuen automatischen Test | `tests/` |

Zwei Dinge dabei:

- **Neue `.cpp`-Datei in der Steuerung:** in `steuerung/CMakeLists.txt` unter `QUELLEN` eintragen. Ohne cmake findet
  `start.sh` sie von selbst.
- **Der Webserver gibt Befehle und Meldungen unverändert weiter.** Ein neuer Befehl braucht darum nur C++ und die
  Handy-Seite, nicht `webserver/`.

## Zusammenspiel

```
Handy (web/index.html)
 │
 ├─ /ws ─────────  Kamerabild ─────>  webserver: Marker finden, entzerren, Linienabstand messen
 │                 <── Rahmen + Abstand (mm)          │
 │                 <── Vorschaubild mit den Linien     │  "marker 0|1", "linien 0|1", "optik <mm>"
 │                                                    v
 ├─ /steuerung ──  Knöpfe ─────────>  webserver ── TCP 7000 ──>  steuerung (C++)
 │                 <── {"zustand", "kraft", "weg"} / {"hinweis"} / {"ergebnis"} ──┘
 │
 └─ /csv, /diagramme, /zip ──  Messdatei und Diagramme aus daten/messungen/
```

- **Handy → C++**: Textbefehle, wie im Terminal (`set probe 50 10 2`, `start`, …).
- **C++ → Handy**: eine JSON-Zeile pro Nachricht (Beschreibung in `steuerung/src/ausgabe/meldungen.hpp`). Die Handy-Seite
  zeigt immer die Ansicht zum Zustand, den C++ meldet.
- **Weg** = Änderung des Linienabstands seit dem Nullen. Fällt die Kamera kurz aus, bleibt der letzte Wert stehen und
  das Handy zeigt einen Hinweis.
- **Kamerabild während des Tests**: bleibt klein neben «Stopp» sichtbar. Einem ausgeblendeten Video liefert der Browser
  keine neuen Bilder mehr. Kommt trotzdem immer genau dasselbe Bild (Video steht), misst der Pi es nicht noch einmal:
  das zählt als Ausfall der Kamera, und der Test lässt sich so auch nicht starten.

## Ablauf eines Tests

```
BEREIT ─weiter─> EINSPANNEN ─eingespannt─> KAMERA ─start─> NULLEN ──> PRUEFUNG ──> AUSWERTEN ──> ENDE
   ^                                                                                              │
   └──────────────────────────────────── quittieren ──────────────────────────────────────────────┘
Fehler (Überlast, Not-Halt, Motortreiber, Wägezelle weg) -> FEHLER -> quittieren -> BEREIT
```

| Handy | Befehl an C++ | Zustand |
| --- | --- | --- |
| Daten eingeben, Probe **oben** einspannen, «Oben eingespannt – Kraft nullen» | `set …`, `weiter`, `oben` | BEREIT → EINSPANNEN |
| (Kraft wird genullt: Mittel über 1 s, das Gewicht der hängenden Probe fällt weg. Erst jetzt fahren die Taster Up / Down) | – | EINSPANNEN |
| Mit Up / Down an die Probe fahren, **unten** einspannen ohne zu ziehen, «Unten eingespannt – Kamera-Ansicht» | `eingespannt` (nur wenn die Kraft höchstens 0.5 N ist) | EINSPANNEN → KAMERA |
| Warten, bis das Linienpaar gefunden ist, im Vorschaubild prüfen | – | KAMERA |
| «Probe gut sichtbar» (erst aktiv, wenn ein Paar gefunden ist) | Python übernimmt das Paar, dann `bestaetigen` | KAMERA |
| «Test starten» | `start` (nur mit allen 4 Markern und verfolgtem Linienpaar) | NULLEN → PRUEFUNG |
| (Vorlauf: Motor fährt, bis die Vorkraft erreicht ist; dann Dehnung = 0 und Messlänge L0 = Linienabstand) | – | PRUEFUNG |
| «Stopp» oder Bruch / Grenze / Fahrweg / Kamera > 3 s weg (Endschalter nur als Schutz) | `stopp` | AUSWERTEN → ENDE |
| «Neuer Test» | `quittieren` | BEREIT |

## Prüfung und Messdaten

Ablauf angelehnt an ISO 527.

- **Nullen der Kraft**: nachdem die Probe oben eingespannt ist und unten noch lose hängt (Befehl `oben`). So fällt ihr
  Gewicht weg, und eine Kraft aus dem Einspannen unten bleibt sichtbar: Ist sie grösser als 0.5 N, geht es nicht weiter,
  bis mit Up / Down entlastet ist. Beim Start wird die Kraft nicht noch einmal genullt.
- **Vorkraft** (`set vorkraft`, Handy: 1 N): Die Dehnung zählt erst ab der Vorkraft. Spiel in den Klemmen zählt so
  nicht als Dehnung.
- **Messlänge L0** = Abstand der zwei Linien bei Vorkraft, gemessen von der Kamera (wie ein Video-Extensometer).
  Die eingegebene Probenlänge wird nur ohne Kamerawert benutzt.
- **Geschwindigkeit**: bis 0.25 % Dehnung mit der E-Modul-Geschwindigkeit (`set egeschwindigkeit`), danach mit der
  Prüfgeschwindigkeit (`set geschwindigkeit`). Umgerechnet über `WEG_PRO_SCHRITT_MM` in `pins.hpp`: gemessen 0.901 mm
  pro Motorumdrehung (Riemen nominell 2.2 : 1, Spindel 2 mm), 200 Schritte × 1/16 Mikroschritt → 0.000282 mm pro Schritt,
  höchstens 84 mm/min. Nachmessen mit `werkzeuge/weg_kalibrieren`.
- **Ende**: Bruch (Kraft fällt unter 50 % der Höchstkraft, ab 10 N), max. Dehnung, max. Kraft, max. Fahrweg, Stopp,
  oder Kamera länger als 3 s ohne Linienabstand. Der **Fahrweg** (`set fahrweg`, Handy: 440 mm − 5 mm − Probenlänge)
  zählt die Motorschritte seit dem Start und hält vor dem Endschalter an, auch wenn die Kamera weniger Dehnung sieht.
  Der **Endschalter** ist nur der mechanische Schutz und soll bei keinem Test erreicht werden.
  Im Vorlauf: Abbruch, wenn die Vorkraft nach 5 mm Motorweg nicht erreicht ist, Fehler bei negativer Kraft
  (Wägezelle verpolt?).
- **Kamera-Lücken**: Ist der letzte Linienabstand älter als 0.5 s, wird kein Messpunkt gespeichert (Kraftgrenze und
  Bruch werden weiter geprüft).
- **Einstellungen**: Eine abgelehnte Einstellung (z. B. zu hohe Geschwindigkeit) blockiert «weiter», bis sie gültig
  ist. «Neuer Test» setzt alle Einstellungen zurück.

### CSV

Liegt in `daten/messungen/<Name>.csv`, getrennt mit `;`, Dezimalpunkt. Eine Messung wird nie überschrieben: bei gleichem
Namen entsteht `name_2.csv`.

```
L;B;T;Name
20.0135;4;2;PLA_01          Messlänge L0 [mm]; Breite [mm]; Dicke [mm]; Name des Tests
;;;
;;;
1;1.14;0;28.52              Nr; Zeit [ms]; Weg [mm]; Kraft [N]   (ein Messpunkt pro Zeile)
2;101.08;0.0135;44.22
```

Spannung und Dehnung stehen nicht in der Datei, sie folgen daraus: Spannung = Kraft / (B · T),
Dehnung = Weg / L · 100 %.

### Kennwerte und Diagramme

- **Am Handy und im Terminal** (rechnet C++): Höchstkraft Fmax, Zugfestigkeit Rm, Dehnung bei Fmax, und bei einem
  Bruch Bruchspannung und Bruchdehnung.
- **E-Modul** (rechnet Python, `webserver/diagramme.py`): Gerade durch die Messpunkte zwischen 0.5 % und 5 % Dehnung,
  mit R². Steht nur im Diagramm-PDF, nicht am Handy.
- **Diagramme** (Handy: «Diagramme ansehen», und im ZIP): Seite 1 Spannung–Dehnung mit E-Modul-Gerade und den Werten
  der Probe, Seite 2 Kraft–Weg, Kraft–Zeit, Dehnung–Zeit, Spannung–Zeit. Wird jedes Mal frisch aus der CSV gezeichnet.
- **Download** (Handy: «CSV + Diagramme (ZIP)»): CSV und PDF zusammen.

## Probe und Markierungen

- Erlaubt sind **helle Proben mit dunklen Strichen** und **dunkle Proben mit hellen Strichen**. Am Handy wird die
  **Farbe der Probe** gewählt (Schwarz = helle Striche, Weiss = dunkle Striche); der Webserver gibt sie an die
  Linienerkennung weiter, und die sucht nur diese Art. Das braucht halb so viel Rechenzeit und findet weniger falsche
  Paare. Ist die Farbe falsch gewählt, wird meist gar kein Paar gefunden: das Handy meldet dann «Farbe der Probe, Licht
  und Kamera prüfen». Ohne Angabe (z. B. `LineDetection/` allein mit Testbildern) findet die Erkennung es selbst heraus
  (`MODE = "AUTO"` in `LineDetection/config.py`).
- Die Striche müssen sich deutlich von der Probe abheben (mindestens etwa 30 % dunkler bzw. heller), gerade und gleich
  dick sein. Farbige Striche zählen nur, wenn sie in allen Farbkanälen dunkel (bzw. hell) sind: Schwarz/Weiss ist am
  sichersten.
- Das entzerrte Bild ist ein Streifen zwischen den Markern (30 × 150 mm, `HOEHE_MM` in `webserver/kamera.py`), darin
  liegen keine Marker. Lägen Marker im Bild, würde dort nicht nach Linien gesucht. Die Erkennung rechnet ihre Filter
  immer wie im ganzen Marker-Quadrat (900 Pixel, `REFERENCE_SIZE`), denn die Striche bleiben gleich gross, egal wie
  schmal der Ausschnitt ist.

## Ohne Prüfstand testen

**Ganzer Ablauf ohne Hardware:** `SIM=1 ./start.sh`. Motor, Wägezelle und Endschalter sind dann simuliert
(`steuerung/simulation/gpio_simulation.cpp`), alles andere ist das echte Programm.

- Die simulierte Probe ist ein Zugstab Typ 5A (4 × 2 mm, 0.3 mm Spiel). Am Handy darum Breite 4 und Dicke 2 eingeben.
  Das Material bestimmt, wie sie sich verhält:
  - **TPU** (Material enthält «TPU»): weich, E = 40 MPa. Sie reisst nie, der Test endet an der max. Dehnung oder am
    Fahrweg (der Endschalter liegt wie am Prüfstand nach 365 mm Weg). Auch am Prüfstand reicht der Platz nie bis zum
    Bruch.
  - **alles andere:** wie PLA, E = 3000 MPa, Bruch bei 3 % Dehnung und ca. 380 N.
- Das Handy muss zwei ruhende Linien zwischen den Markern sehen (z. B. auf Papier, Vorlage: `tests/testvorlage.py`).
  Die Simulation rechnet die Dehnung der simulierten Probe zum gemessenen Linienabstand dazu (`SIM_DEHNUNG=1`, setzt
  `start.sh` bei `SIM=1` selbst).
- Mit echter, gedehnter Probe oder von Hand auseinandergezogenen Linien: `SIM=1 SIM_DEHNUNG=0 ./start.sh`.

**Automatische Tests** (alle ohne Pi und ohne Handy):

| Aufruf | Prüft |
| --- | --- |
| `python3 tests/pruefablauf.py` | die Steuerung: 11 Abläufe (Eingaben, Bruch, Grenzen, Stopp, Kamera-Ausfall, Not-Halt, Einspannen in zwei Schritten, TPU bis zur max. Dehnung und bis zum Fahrweg, Stopp über Motorschritte wie am Handy …), CSV-Format, Fmax, Rm und Bruchdehnung gegen die simulierte Probe, dazu den E-Modul aus `datenverarbeitung.py`. Vorher bauen: `cmake -S steuerung -B steuerung/build && cmake --build steuerung/build` |
| `python3 tests/optik_aufloesung.py` | wie fein die Linienmessung auflöst (künstliche Bilder, Rauschen und Fehler in µm) |
| `python3 tests/optik_genauigkeit.py` | dasselbe unter schwierigen Bedingungen und für beide Proben-Arten (schräg, unscharf, verrauscht, ungleichmässig beleuchtet, JPEG) |
| `python3 tests/fotos_marker.py` | 16 echte Handyfotos auf dem Markerblatt 180 × 267 mm. Das grosse Blatt gehört nur zu diesen Fotos; am Prüfstand gilt das 90-mm-Quadrat aus `webserver/kamera.py` |
| `cd LineDetection && python3 test_messung.py` | Linienerkennung mit den Testfotos, je als Original und als Negativ |
| `venv/bin/python tests/stresstest.py` | das ganze System unter Last, während `SIM=1 ./start.sh` läuft. |

**Linienerkennung trainieren:** `python3 tests/linien_training.py` stellt die Zahlen in `LineDetection/config.py` an
800 künstlichen Bildern mit bekanntem Abstand ein. Dauert mit 8 Kernen 1–2 Stunden; `--bewerten` bewertet nur die
aktuelle `config.py` (1 min), `--probelauf` prüft in 2 min, ob alles läuft, `--verfolgung` trainiert die Werte der
Verfolgung (`TRACK_*`, etwa 30 min). Die gefundenen Werte von Hand in `config.py` eintragen; die mit «Trainiert»
markierten Werte dort stammen daraus.

**Einzelne Teile:**

- Handy-Seite allein: `web/index.html?demo` über einen Webserver öffnen, simuliert einen Zugversuch.
- Webserver am Laptop ohne Zertifikat: `venv/bin/python webserver/server.py --http` (die Kamera geht dann nicht,
  Safari verlangt HTTPS).
- Diagramme aus einer vorhandenen CSV: `venv/bin/python webserver/diagramme.py daten/messungen/<Name>.csv`.
