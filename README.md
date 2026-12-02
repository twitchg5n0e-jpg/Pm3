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
Beenden mit `Ctrl+C`. Befehle können auch direkt im Terminal eingetippt werden (Liste oben in `steuerung/src/main.cpp`).

## Ordner

| Ordner | Inhalt |
| --- | --- |
| `steuerung/` | **C++-Hauptprogramm**: Zustandsmaschine, Motor, Endschalter, Wägezelle, CSV in `daten/messungen/` |
| `steuerung/src/main.cpp` | nur noch die Zustandsmaschine: Befehle, Ablauf des Tests, Meldungen |
| `steuerung/src/pruefung/daten.hpp` | Einstellungen (Grenzwerte, Standardwerte) und Datentypen: Probe, Messpunkt, Test |
| `steuerung/src/auswertung/` | `kennwerte.cpp`: E-Modul, Rp0.2, Bruch berechnen · `protokoll.cpp`: CSV schreiben |
| `steuerung/src/hardware/pins.hpp` | alle Pins und Hardware-Werte an einem Ort |
| `PINMAP.md` | Belegung der Stiftleiste des Pi als Tabelle |
| `steuerung/src/hardware/bedienung/` | 4 LEDs (grün = bereit, gelb = Test läuft, rot = Fehler/Not-Aus, blau = Kamera sieht die Probe), Taster Start (Test starten), Taster Up/Down (Klemme von Hand fahren), Schlüsselschalter (ohne Freigabe kein Start), Not-Aus (→ FEHLER) |
| `webserver/server.py` | **Python-Webserver**: liefert die Handy-Seite, verbindet Handy, Kamera-Auswertung und C++ |
| `webserver/kamera.py` | 4 ArUco-Marker finden, Bild entzerren (fester Massstab 10 px/mm) |
| `webserver/linienmessung.py` | Linienabstand im entzerrten Bild messen (benutzt `LineDetection/`) |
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
| Taster «Start» am Prüfstand (nicht auf dem Handy) | `start` (nur mit allen 4 Markern und verfolgtem Linienpaar) | NULLEN → PRUEFUNG |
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

## Ohne Prüfstand testen

- Genauigkeit der Linienmessung: `python3 tests/optik_aufloesung.py` (künstliche Bilder, Rauschen und Fehler in µm).
- Handy-Seite allein: `web/index.html?demo` über einen Webserver öffnen, simuliert einen Zugversuch.
- Webserver am Laptop ohne Zertifikat: `venv/bin/python webserver/server.py --http` (die Kamera geht dann nicht, Safari verlangt HTTPS).
