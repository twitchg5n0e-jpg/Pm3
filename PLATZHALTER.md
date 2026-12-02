# Offene Platzhalter und TODOs

Stand: 30.11.2026. Diese Werte sind noch geschätzt oder nicht umgesetzt. Bevor am echten Prüfstand (Raspberry Pi 4)
gemessen wird, müssen mindestens die Punkte 1 und 2 bestimmt werden, sonst stimmen Geschwindigkeit und Kraft nicht.

## Muss vor dem ersten echten Test bestimmt werden

### 1. Weg pro Motorschritt – `WEG_PRO_SCHRITT_MM`
- **Wo:** `steuerung/src/hardware/pins.hpp`
- **Jetzt:** `0.000625` mm (angenommen: 2 mm Spindelsteigung, 200 Schritte/Umdrehung, 1/16 Mikroschritt)
- **Wofür:** Daraus wird die Zuggeschwindigkeit (mm/min) in die Schrittperiode umgerechnet und die
  Höchstgeschwindigkeit begrenzt (`60e6 * WEG_PRO_SCHRITT_MM / SCHRITT_PERIODE_MIN_US` = 75 mm/min).
  Die Dehnung misst die Kamera, die ist davon nicht betroffen.
- **So bestimmen:** Mit `werkzeuge/motor_tasten` eine bekannte Zahl Schritte fahren (z. B. 10 000), den Weg der
  Klemme mit Messschieber messen, Weg / Schritte eintragen. Mikroschritt-Einstellung des DRV8434S beachten.

### 2. Kraftfaktor der Wägezelle – `WAEGEZELLE_FAKTOR_N`
- **Wo:** `steuerung/src/hardware/pins.hpp`
- **Jetzt:** `0.0001` N pro Rohwert (Schätzung)
- **Wofür:** Rohwert des HX711 → Newton. Alle Kräfte, Spannungen, Rm, E-Modul, Bruch- und Überlasterkennung hängen daran.
- **So bestimmen:** `werkzeuge/motor_tasten` starten (tariert beim Start, zeigt Counts an, `DMS_FAKTOR = 1`).
  Ein bekanntes Gewicht anhängen, z. B. 1 kg = 9,81 N. Faktor = 9,81 / angezeigte Counts. Mit 2–3 Gewichten prüfen,
  ob es linear ist. Hinweis: `Waegezelle::kalibrieren()` gibt es im Code, sie wird aber von der Steuerung nirgends
  aufgerufen (kein Befehl dafür). Der Wert muss darum von Hand in `pins.hpp` eingetragen werden.
- Danach in `werkzeuge/motor_tasten/src/motor_tasten.cpp` Zeile 52 `DMS_FAKTOR` gleich setzen, falls das Werkzeug
  Newton anzeigen soll.

## Am Prüfstand prüfen (Wert ist plausibel, aber nicht bestätigt)

| Was | Wo | Jetzt | Prüfen |
| --- | --- | --- | --- |
| Drehrichtung | `pins.hpp` `DIR_RECHTS` und `pruefung/daten.hpp` `ZUG_RICHTUNG` | `true`, `'r'` | Zieht der Motor bei «Test starten» die Klemmen auseinander? Sonst `DIR_RECHTS` umdrehen. Endschalter rechts muss in Zugrichtung liegen. |
| Motorstrom | `pins.hpp` `STROM_PROZENT` | 50 % | Motor/Treiber zu heiss → kleiner; Motor verliert Schritte → grösser. |
| Höchste Schrittrate | `pins.hpp` `SCHRITT_PERIODE_MIN_US` | 500 µs | Bei Schrittverlust grösser machen. |
| Überlast | `pruefung/daten.hpp` `UEBERLAST_N` | 1000 N | Auf die Nennlast der Wägezelle setzen (mit Reserve darunter). |
| HX711-Messrate | Hardware: RATE-Pin des HX711 | 10 Werte/s (RATE auf GND) | Mit RATE auf VCC wären es 80/s. Dann `HX711_TIMEOUT_MS` und `MESSFREQUENZ_HZ` (`pruefung/daten.hpp`) anpassen. |
| LEDs | `pins.hpp` «Bedienelemente» | rot GPIO 25, grün GPIO 8, gelb GPIO 7 (wie im Schema), blau GPIO 12 | Jede LED braucht einen Vorwiderstand (ca. 330 Ω). Blau weicht vom Schema ab: dort GPIO 1 (Pin 28), der ist beim Pi reserviert. Auf Pin 32 verdrahten. |
| Taster Up / Down | `pins.hpp` `PIN_TASTER_…`, `pruefung/daten.hpp` `HANDFAHRT_MM_MIN` | GPIO 9 / 11, 30 mm/min, Kraftgrenze 5 N (`HANDFAHRT_MAX_KRAFT_N`) | Fährt Up wirklich nach oben? Sonst die zwei Pins tauschen. Die Kraftgrenze setzt voraus, dass Zug positiv gemessen wird und `WAEGEZELLE_FAKTOR_N` stimmt. Die Wägezelle liefert nur 10 Werte/s: an einer steifen Probe steigt die Kraft bei 30 mm/min bis zum Anhalten noch über die Grenze. Dann `HANDFAHRT_MM_MIN` kleiner machen. |
| Schlüsselschalter, Not-Aus | `pins.hpp` `SCHLUESSEL_VORHANDEN`, `NOTAUS_VORHANDEN` | beide `false` | Laut Schema schalten sie die Speisung (24 V bzw. 230 V), der Pi ist dann aus. Nur wenn sie zusätzlich an GPIO 18 / 19 verdrahtet werden: auf `true`. |
| Endschalter | `pins.hpp` `PIN_ENDSCHALTER_…` | oben GPIO 20 = «rechts», unten GPIO 21 = «links» | Stimmt die Zuordnung (Zug = rechts = nach oben)? Gibt das Modul betätigt LOW aus? Sonst hält der Motor am Endschalter nicht an. |
| Treiber-SPI | Schema DRV8434S | SDI, SCLK, SCS, SDO, SLEEP im Schema nicht verbunden | Müssen an GPIO 6, 5, 26, 13 und 4: ohne SPI schaltet das Programm die Endstufe nicht ein. VSDO an 3.3 V (nicht 5 V). |
| Marker-Vorlage | `webserver/kamera.py` Z. 20–21 | Marker 30 mm, Lücke 30 mm | Die gedruckten Marker am Prüfstand nachmessen. Stimmt das Verhältnis Marker/Lücke nicht, stimmt der Linienabstand in mm nicht. |

## Noch nicht umgesetzt (TODO im Code)

- **Klemmen positionieren** – `steuerung/src/main.cpp` `klemmenPositionieren()` gibt sofort `true` zurück.
  Im Zustand EINSPANNEN fährt der Motor also noch nicht auf die Probenlänge; die Klemmen müssen von Hand stehen.
- **Weg ohne Kamera** – `steuerung/src/main.cpp` `weg()`: Fällt die Kamera aus, bleibt der letzte Weg stehen
  (nach 3 s bricht der Test ab). Der Weg aus den Motorschritten wird noch nicht als Ersatz benutzt.
- **Raspberry Pi 5** – `steuerung/src/hardware/gpio/gpio.cpp` geht nur auf dem Pi 4 (`/dev/gpiomem`, BCM2711).
  Gewollt: der echte Prüfstand ist der Pi 4.
- **Tastersteuerung** im Werkzeug `werkzeuge/motor_tasten` ist auskommentiert (Up/Down-Taster GPIO 9/11).
