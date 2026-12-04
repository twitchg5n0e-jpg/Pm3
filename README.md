# Pm3 – Prüfstand

Zug-Prüfstand mit Raspberry Pi 4. Das Handy ist Bedienoberfläche und Kamera: Es misst optisch,
wie weit sich zwei Linien auf der Probe voneinander entfernen.

## Einmalig einrichten (auf dem Pi)

```bash
sudo apt install g++ cmake python3-venv openssl   # cmake ist optional, start.sh baut sonst direkt mit g++
sudo usermod -aG gpio $USER                        # Zugriff auf /dev/gpiomem, danach neu anmelden
chmod +x start.sh                                  # falls ./start.sh "Permission denied" meldet
```

## Starten

Auf dem Pi, im Projektordner:

```bash
./start.sh
```

Dann am Handy `https://<IP des Pi>:8443` öffnen und die Zertifikatswarnung bestätigen.
Beenden mit `Ctrl+C` (oder `kill` auf `start.sh`): Ein laufender Test wird noch gespeichert. Befehle können auch
direkt im Terminal eingetippt werden (Liste oben in `steuerung/src/eingabe/befehle.hpp`). Läuft die Steuerung schon, bricht ein
zweiter Start mit «Port 7000 belegt» ab, damit nie zwei Programme dieselben Pins bedienen.

## Ordner

| Ordner | Inhalt |
| --- | --- |
| `steuerung/` | **C++-Hauptprogramm**: Zustandsmaschine, Motor, Endschalter, Wägezelle, CSV in `daten/messungen/` |
| `steuerung/src/main.cpp` | nur die Zustandsmaschine: wann der Zustand wechselt. Alles andere liegt in `einstellungen.hpp` (Werte zum Ändern), `daten.hpp`, `eingabe/` (Befehle), `ausgabe/` (Meldungen), `messung/` (Rechnungen, CSV), `pruefung/` (Ablauf) |
| `steuerung/src/hardware/pins.hpp` | alle Pins und Hardware-Werte an einem Ort |
| `steuerung/simulation/` | simulierte Hardware (Motor, Wägezelle, Endschalter) zum Testen ohne Prüfstand: `SIM=1 ./start.sh` |
| `webserver/server.py` | **Python-Webserver**: liefert die Handy-Seite, verbindet Handy, Kamera-Auswertung und C++ |
| `webserver/kamera.py` | 4 ArUco-Marker finden, Bild entzerren (fester Massstab 10 px/mm) |
| `webserver/linienmessung.py` | Linienabstand im entzerrten Bild messen (benutzt `LineDetection/`). Sucht helle oder dunkle Striche, je nach der am Handy gewählten Farbe der Probe |
| `webserver/cpp_verbindung.py` | Verbindung zu C++ (TCP 7000), verbindet sich nach Abbruch selbst neu |
| `web/index.html` | **Handy-Seite**: Eingabe, Kamera, Live-Messung, Ergebnis |
| `LineDetection/` | Linienerkennung (auch allein mit Testbildern nutzbar: `python main.py --image ...`) |
| `werkzeuge/motor_tasten/` | einzelnes Testprogramm für Motor und Wägezelle (`make run`) |
| `start.sh` | baut alles, legt beim ersten Start `venv/` und Zertifikat an, startet Webserver und Steuerung |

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
 └─ /csv ────────  Messdatei aus daten/messungen/
```

- **Handy → C++**: Textbefehle, wie im Terminal (`set probe 50 10 2`, `start`, …).
- **C++ → Handy**: eine JSON-Zeile pro Nachricht. Die Handy-Seite zeigt immer die Ansicht zum Zustand, den C++ meldet.
- **Weg** = Änderung des Linienabstands seit dem Nullen. Fällt die Kamera kurz aus, bleibt der letzte Wert stehen und das Handy zeigt einen Hinweis.
- **Kamerabild während des Tests**: bleibt klein neben «Stopp» sichtbar. Einem ausgeblendeten Video liefert der Browser keine neuen Bilder mehr. Kommt trotzdem immer genau dasselbe Bild (Video steht), misst der Pi es nicht noch einmal: das zählt als Ausfall der Kamera, und der Test lässt sich so auch nicht starten.

## Ablauf eines Tests

| Handy | Befehl an C++ | Zustand |
| --- | --- | --- |
| Daten eingeben, «Kamera-Ansicht» | `set …`, `weiter`, `eingespannt` | BEREIT → EINSPANNEN → KAMERA |
| Warten, bis das Linienpaar gefunden ist, im Vorschaubild prüfen | – | KAMERA |
| «Probe gut sichtbar» (erst aktiv, wenn ein Paar gefunden ist) | Python übernimmt das Paar, dann `bestaetigen` | KAMERA |
| «Test starten» | `start` (nur mit allen 4 Markern und verfolgtem Linienpaar) | NULLEN → PRUEFUNG |
| (Vorlauf: Motor fährt, bis die Vorkraft erreicht ist; dann Dehnung = 0 und Messlänge L0 = Linienabstand) | – | PRUEFUNG |
| «Stopp» oder Bruch / Grenze / Endschalter / Kamera > 3 s weg | `stopp` | AUSWERTEN → ENDE |
| «Neuer Test» | `quittieren` | BEREIT |

## Prüfung und Kennwerte (angelehnt an ISO 527)

- **Vorkraft** (`set vorkraft`, Handy: 1 N): Kraft wird beim Start genullt, die Dehnung erst bei Vorkraft. Spiel in den Klemmen zählt so nicht als Dehnung.
- **Messlänge L0** = Abstand der zwei Linien bei Vorkraft, gemessen von der Kamera (wie ein Video-Extensometer). Die eingegebene Probenlänge wird nur ohne Kamerawert benutzt.
- **Geschwindigkeit**: bis 0.25 % Dehnung mit der E-Modul-Geschwindigkeit (`set egeschwindigkeit`, ISO 527: 1 mm/min), danach mit der Prüfgeschwindigkeit (`set geschwindigkeit`). Umgerechnet über `WEG_PRO_SCHRITT_MM` in `pins.hpp` – **dieser Wert ist noch ein Platzhalter und muss am Prüfstand gemessen werden**.
- **Ende**: Bruch (Kraft fällt unter 50 % der Höchstkraft, ab 10 N), max. Dehnung, max. Kraft, Endschalter, Stopp, oder Kamera länger als 3 s ohne Linienabstand.
  Im Vorlauf: Abbruch, wenn die Vorkraft nach 5 mm Motorweg nicht erreicht ist, Fehler bei negativer Kraft (Wägezelle verpolt?).
- **Kamera-Lücken**: Ist der letzte Linienabstand älter als 0.5 s, wird kein Messpunkt gespeichert (Kraftgrenze und Bruch werden weiter geprüft).
- **Einstellungen**: Eine abgelehnte Einstellung (z. B. zu hohe Geschwindigkeit) blockiert «weiter», bis sie gültig ist. «Neuer Test» setzt alle Einstellungen zurück.
- **Kennwerte** (Handy, Terminal und unten in der CSV): Fmax, Zugfestigkeit Rm, Dehnung bei Fmax, Bruchspannung und Bruchdehnung, E-Modul (0.05–0.25 %), Rp0.2.
- **CSV** (`daten/messungen/`, Handy: «CSV + Diagramme (ZIP)»): oben die Blöcke PROBE, EINSTELLUNGEN und ERGEBNIS (`Name;Wert;Einheit`), darunter MESSDATEN mit Spaltennamen und Einheiten. `;` getrennt, Dezimalpunkt, UTF-8 mit BOM (öffnet sich in Excel direkt). Eine Messung wird nie überschrieben: bei gleichem Namen entsteht `name_2.csv`.
- **Diagramme** (Handy: «Diagramme ansehen», und im ZIP; `webserver/diagramme.py`): Seite 1 Spannung–Dehnung mit E-Modul-Gerade, Rp0.2, Rm und Bruch plus alle Werte aus der CSV, Seite 2 Kraft–Weg, Kraft–Zeit, Dehnung–Zeit, Spannung–Zeit. Wird jedes Mal frisch aus der CSV gezeichnet.

## Probe und Markierungen

- Erlaubt sind **helle Proben mit dunklen Strichen** und **dunkle Proben mit hellen Strichen**. Am Handy wird die **Farbe der Probe** gewählt (Schwarz = helle Striche, Weiss = dunkle Striche); der Webserver gibt sie an die Linienerkennung weiter, und die sucht nur diese Art. Das braucht halb so viel Rechenzeit und findet weniger falsche Paare. Ist die Farbe falsch gewählt, wird meist gar kein Paar gefunden: das Handy meldet dann «Farbe der Probe, Licht und Kamera prüfen». Ohne Angabe (z. B. `LineDetection/` allein mit Testbildern) findet die Erkennung es selbst heraus (`MODE = "AUTO"` in `LineDetection/config.py`).
- Die Striche müssen sich deutlich von der Probe abheben (mindestens etwa 30 % dunkler bzw. heller), gerade und gleich dick sein. Farbige Striche zählen nur, wenn sie in allen Farbkanälen dunkel (bzw. hell) sind: Schwarz/Weiss ist am sichersten.
- Das entzerrte Bild ist ein Streifen zwischen den Markern (30 × 150 mm, `HOEHE_MM` in `webserver/kamera.py`), darin liegen keine Marker. Lägen Marker im Bild, würde dort nicht nach Linien gesucht. Die Erkennung rechnet ihre Filter immer wie im ganzen Marker-Quadrat (900 Pixel, `REFERENCE_SIZE`), denn die Striche bleiben gleich gross, egal wie schmal der Ausschnitt ist.

## Ohne Prüfstand testen

- Ganzer Ablauf ohne Hardware: `SIM=1 ./start.sh`. Motor, Wägezelle und Endschalter sind dann simuliert (`steuerung/simulation/gpio_simulation.cpp`), alles andere ist das echte Programm. Läuft auf jedem Linux-Rechner, auch am Laptop oder auf einem Pi 5. Die simulierte Probe verhält sich wie PLA (Typ 5A, 4 × 2 mm: 0.3 mm Spiel, E = 3000 MPa, Bruch bei 3 % Dehnung und ca. 380 N). Das Handy muss zwei ruhende Linien zwischen den Markern sehen (z. B. auf Papier). Ohne echte Probe rechnet die Simulation die Dehnung der simulierten Probe zum gemessenen Linienabstand dazu (`SIM_DEHNUNG=1`, setzt `start.sh` bei `SIM=1` selbst), so kommt der Test mit den Standardwerten in etwa 45 s zum Bruch. Mit echter, gedehnter Probe oder von Hand auseinandergezogenen Linien: `SIM=1 SIM_DEHNUNG=0 ./start.sh`.
- Automatische Prüfung der Steuerung (ohne Handy, spielt Webserver und Kamera selbst): `python3 tests/pruefablauf.py` – 8 Abläufe (Bruch, Grenzen, Stopp, Kamera-Ausfall, Not-Halt …) und Vergleich der Kennwerte mit der simulierten Probe. Vorher `cmake -S steuerung -B steuerung/build && cmake --build steuerung/build`.
- Genauigkeit der Linienmessung: `python3 tests/optik_aufloesung.py` (künstliche Bilder, Rauschen und Fehler in µm).
- Dasselbe unter schwierigen Bedingungen und für beide Proben-Arten (schwarze Striche auf weiss, weisse Striche auf schwarz; schräg, unscharf, verrauscht, ungleichmässig beleuchtet, JPEG): `python3 tests/optik_genauigkeit.py`.
- Echte Handyfotos auf dem Markerblatt 180 × 267 mm (16 Stück, hartes Seitenlicht, verschiedene Blickwinkel): `python3 tests/fotos_marker.py`. Das grosse Blatt gehört nur zu diesen Testfotos; am Prüfstand gilt das 90-mm-Quadrat aus `webserver/kamera.py`.
- Linienerkennung mit den Testfotos, je als Original und als Negativ: `cd LineDetection && python3 test_messung.py`.
- Linienerkennung und Backtracking **trainieren**: `python3 tests/linien_training.py` stellt die Zahlen in `LineDetection/config.py` an 800 künstlichen Bildern mit bekanntem Abstand ein (4-mm- und 10-mm-Proben, bunt, Schatten, Klemmen, Glanz, Massstab daneben, Unschärfe, JPEG). Eine Änderung zählt nur, wenn sie auch auf Bildern hilft, die das Training nicht kennt, und alle echten Testfotos weiter stimmen. Dauert mit 8 Kernen 1–2 Stunden; `--bewerten` bewertet nur die aktuelle `config.py` (1 min), `--probelauf` prüft in 2 min, ob alles läuft. Mit `--verfolgung` werden stattdessen die Werte der Verfolgung (`TRACK_*`) an nachgestellten Zugversuchen trainiert: je 30 Bilder bis 5 % Dehnung, mit Kamera-Zittern, Flackern und JPEG (etwa 30 min). Die gefundenen Werte von Hand in `config.py` eintragen. Die mit «Trainiert» markierten Werte dort stammen daraus.
- Handy-Seite allein: `web/index.html?demo` über einen Webserver öffnen, simuliert einen Zugversuch.
- Webserver am Laptop ohne Zertifikat: `venv/bin/python webserver/server.py --http` (die Kamera geht dann nicht, Safari verlangt HTTPS).
