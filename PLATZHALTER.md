# Offene Platzhalter und TODOs

Stand: 05.12.2026. Diese Werte sind noch geschätzt oder nicht umgesetzt. Bevor am echten Prüfstand (Raspberry Pi 4)
gemessen wird, müssen mindestens die Punkte 1 und 2 bestimmt werden, sonst stimmen Geschwindigkeit und Kraft nicht.

## Muss vor dem ersten echten Test bestimmt werden

### 1. Weg pro Motorschritt – `WEG_PRO_SCHRITT_MM`
- **Wo:** `steuerung/src/hardware/pins.hpp`, Zeile 56
- **Jetzt:** `0.000625` mm (angenommen: 2 mm Spindelsteigung, 200 Schritte/Umdrehung, 1/16 Mikroschritt)
- **Wofür:** Daraus wird die Zuggeschwindigkeit (mm/min) in die Schrittperiode umgerechnet und die
  Höchstgeschwindigkeit begrenzt (`60e6 * WEG_PRO_SCHRITT_MM / SCHRITT_PERIODE_MIN_US` = 75 mm/min).
  Die Dehnung misst die Kamera, die ist davon nicht betroffen.
- **So bestimmen:** In `werkzeuge/motor_tasten` `make schritte N=10000` (fährt genau 10 000 Schritte rechts, dann Ende;
  `N=-10000` = links). Den Weg der Klemme vorher und nachher mit dem Messschieber messen, Weg / Schritte eintragen.
  Mikroschritt-Einstellung des DRV8434S beachten.

### 2. Kraftfaktor der Wägezelle – `WAEGEZELLE_FAKTOR_N`
- **Wo:** `steuerung/src/hardware/pins.hpp`, ab Zeile 122
- **Jetzt:** Kalibrierformel `F = -256.39 * (x - x0)` (2026-12-08), x0 wird beim Start tariert.
  **Annahme:** x ist die Brückenspannung in mV, wie sie `dms.cpp` als U anzeigt (AVDD 4.3 V, Verstärkung 128).
  Das gibt ca. -5.13e-4 N pro Rohwert. War x etwas anderes, nur `HX711_MV_PRO_COUNT` in `pins.hpp` anpassen.
- **Wofür:** Rohwert des HX711 → Newton. Alle Kräfte, Spannungen, Rm, E-Modul, Bruch- und Überlasterkennung hängen daran.
- **So bestimmen:** `werkzeuge/motor_tasten` starten (tariert beim Start, zeigt Counts an, `DMS_FAKTOR = 1`).
  Ein bekanntes Gewicht anhängen, z. B. 1 kg = 9,81 N. Faktor = 9,81 / angezeigte Counts. Mit 2–3 Gewichten prüfen,
  ob es linear ist. Hinweis: `Waegezelle::kalibrieren()` gibt es im Code, sie wird aber von der Steuerung nirgends
  aufgerufen (kein Befehl dafür). Der Wert muss darum von Hand in `pins.hpp` eingetragen werden.
- Danach in `werkzeuge/motor_tasten/src/motor_tasten.cpp` Zeile 56 `DMS_FAKTOR` gleich setzen, falls das Werkzeug
  Newton anzeigen soll.

### 3. Grösster Klemmenabstand – `KLEMMEN_ABSTAND_MAX_MM`
- **Wo:** `web/index.html`, oben im Script
- **Jetzt:** `440` mm (ungefähre Angabe, genau nachmessen)
- **Wofür:** Daraus rechnet das Handy die Max. Dehnung aus der Probenlänge: so weit, wie der Prüfstand fahren kann
  ((Abstand max − 5 mm Reserve − Länge) / Länge). Die TPU-Proben reissen nicht, der Test endet darum dort.
- **So bestimmen:** Bewegliche Klemme an den Endschalter in Zugrichtung fahren, Abstand zwischen den Klemmen messen.

## Am Prüfstand prüfen (Wert ist plausibel, aber nicht bestätigt)

| Was | Wo | Jetzt | Prüfen |
| --- | --- | --- | --- |
| Drehrichtung | `pins.hpp` Z. 38 `DIR_RECHTS` und `einstellungen.hpp` `ZUG_RICHTUNG` | `true`, `'r'` | Zieht der Motor bei «Test starten» die Klemmen auseinander? Sonst `DIR_RECHTS` umdrehen. Endschalter rechts muss in Zugrichtung liegen. |
| Motorstrom | `pins.hpp` Z. 52 `STROM_PROZENT` | 50 % | Motor/Treiber zu heiss → kleiner; Motor verliert Schritte → grösser. |
| Höchste Schrittrate | `pins.hpp` Z. 48 `SCHRITT_PERIODE_MIN_US` | 500 µs | Bei Schrittverlust grösser machen. |
| Überlast | `einstellungen.hpp` `UEBERLAST_N` | 1000 N | Auf die Nennlast der Wägezelle setzen (mit Reserve darunter). Zusätzlich gilt der Anschlag des HX711 als Überlast (mit dem jetzigen Faktor bei ca. 830 N). |
| HX711-Messrate | Hardware: RATE-Pin des HX711 | 10 Werte/s (RATE auf GND) | Mit RATE auf VCC wären es 80/s. Dann `HX711_TIMEOUT_MS` (Z. 73) und `MESSFREQUENZ_HZ` (`einstellungen.hpp`) anpassen. |
| Marker-Vorlage | `webserver/kamera.py` Z. 20–21 | Marker 30 mm, Lücke 30 mm | Die gedruckten Marker am Prüfstand nachmessen. Stimmt das Verhältnis Marker/Lücke nicht, stimmt der Linienabstand in mm nicht. |
| Tiefen-Faktor | `webserver/kamera.py` `TIEFEN_FAKTOR` | 1.0 (Probe in der Ebene der Marker) | Die Probe liegt vor den Markern und wirkt darum grösser. Ausmessen: bekannten Linienabstand durch den angezeigten teilen, oder (Kamera-Abstand − Vorstand) / Kamera-Abstand. |

## Noch nicht umgesetzt (TODO im Code)

- **Klemmen positionieren** – `steuerung/src/pruefung/ablauf.cpp`, `klemmenPositionieren()` gibt sofort `true` zurück.
  Im Zustand EINSPANNEN fährt der Motor also noch nicht auf die Probenlänge; die Klemmen müssen von Hand stehen.
- **Raspberry Pi 5** – `steuerung/src/hardware/gpio/gpio.cpp` geht nur auf dem Pi 4 (`/dev/gpiomem`, BCM2711).
  Der Pi 5 läuft nur mit `SIM=1 ./start.sh`. Gewollt: der echte Prüfstand ist ein Pi 4B.

## Erledigt (05.12.2026, nur in der Simulation getestet)

- **Weg ohne Kamera** – Der Motor zählt seine Schritte (`motor::position()`). Fällt die Kamera aus, rechnet `weg()` in
  `steuerung/src/daten.hpp` ab dem letzten Kamerawert mit dem Motorweg weiter, im Verhältnis Kamera/Motor seit dem
  Nullen (der Motor fährt mehr, als die Linien auseinandergehen). Die Messpunkte gehen dabei weiter, nach 3 s ohne
  Kamera bricht der Test wie bisher ab. Hängt an `WEG_PRO_SCHRITT_MM` (Punkt 1).
- **Tastersteuerung** im Werkzeug `werkzeuge/motor_tasten`: `make tasten` (Up = rechts, Down = links). Die Taster
  liegen zwischen GPIO 9/11 und 3,3 V. `make run` dreht wie bisher abwechselnd.

## Nur für die Simulation (kein Platzhalter für die echte Maschine)

Die Probe in `steuerung/simulation/gpio_simulation.cpp` (PLA, 4 × 2 mm, 50 mm, E = 3000 MPa, Bruch bei 3 %) ist
erfunden und muss gleich bleiben wie in `tests/pruefablauf.py`. Für einen Simulationstest am Handy darum
Breite 4 und Dicke 2 eingeben, sonst stimmen Rm und E nicht.
