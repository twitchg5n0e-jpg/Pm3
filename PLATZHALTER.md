# Offene Platzhalter und TODOs

Stand: 10.12.2026. Diese Werte sind noch geschätzt oder nicht am Prüfstand bestätigt. Vor dem ersten echten Test
müssen mindestens die Punkte 1 und 2 bestimmt werden, sonst stimmen Kraft und Fahrweg nicht.

## Muss vor dem ersten echten Test bestimmt werden

### 1. Kraftfaktor der Wägezelle – erledigt (12.12.2026)
- **Wo:** `steuerung/src/hardware/pins.hpp`, `WAEGEZELLE_KORREKTUR` und `WAEGEZELLE_N_PRO_MV`
- **Gemessen:** 2.2 kg (21.58 N) zeigte 16.5 N, 0.54 kg (5.30 N) zeigte 4.4 N. Steigung 1.346, dazu ein Versatz von
  0.62 N (vermutlich der Haken, ca. 63 g; fällt beim Nullen weg). Neu: −256.39 × 1.3458 = **−345.06 N/mV**.
- **Nachprüfen:** mit einem dritten Gewicht. Weicht es ab: `WAEGEZELLE_KORREKTUR` × (Soll / Angezeigt).

### 2. Grösster Klemmenabstand – `KLEMMEN_ABSTAND_MAX_MM`
- **Wo:** `web/index.html`, oben im Script
- **Jetzt:** `440` mm (ungefähr)
- **Wofür:** Daraus rechnet das Handy den Fahrweg bis kurz vor den Endschalter (440 − 5 mm Reserve − Probenlänge)
  und die grösste Dehnung, die eingegeben werden kann.
- **So bestimmen:** Bewegliche Klemme (unten) an den Endschalter in Zugrichtung (unten) fahren, Abstand zwischen den Klemmen messen.

## Am Prüfstand prüfen (Wert ist plausibel, aber nicht bestätigt)

| Was | Wo | Jetzt | Prüfen |
| --- | --- | --- | --- |
| Drehrichtung | `pins.hpp` `DIR_RECHTS`, `einstellungen.hpp` `ZUG_RICHTUNG` | `false`, `'l'` (10.12.2026: Up fährt nach oben, die bewegliche Klemme ist unten, Ziehen = nach unten) | Bestätigen: Up fährt nach oben, «Test starten» fährt die Klemmen auseinander. Der Endschalter unten (GPIO 21) liegt damit in Zugrichtung. |
| Motorstrom | `pins.hpp` `MOTOR_STROM_MA` | 1000 mA (Stufe 955 mA) | Nicht über den Nennstrom des Motors. Motor/Treiber zu heiss → kleiner; Motor verliert Schritte → grösser. Ohne Kühlkörper höchstens ca. 1800 mA. |
| Höchste Schrittrate | `pins.hpp` `SCHRITT_PERIODE_MIN_US` | 200 µs (= 84 mm/min) | Bei Schrittverlust grösser machen. |
| Überlast | `einstellungen.hpp` `UEBERLAST_N` | 1000 N | Auf die Nennlast der Wägezelle setzen (mit Reserve darunter). Der HX711 selbst stösst mit dem jetzigen Faktor erst bei ca. 5800 N an. TPU braucht unter 100 N. |
| HX711-Messrate | Hardware: RATE-Pin des HX711 | 10 Werte/s (RATE auf GND) | Mit RATE auf VCC wären es 80/s. Dann `HX711_TIMEOUT_MS` (`pins.hpp`) und `MESSFREQUENZ_HZ` (`einstellungen.hpp`) anpassen. |
| Marker-Vorlage | `webserver/kamera.py` `ARUCO_GROESSE_MM`, `ARUCO_LUECKE_MM` | Marker 30 mm, Lücke 30 mm | Die gedruckten Marker nachmessen. Stimmt das Verhältnis nicht, stimmt der Linienabstand in mm nicht. |
| Tiefen-Faktor | `webserver/kamera.py` `TIEFEN_FAKTOR` | **0.792** (12.12.2026: 69 mm gemessen, 871 px angezeigt) | Bei anderem Abstand Handy–Probe neu messen. Ändert nur die mm-Werte, nicht die Dehnung in %. |

## Verdrahtung und Einrichtung (offen)

- **ERR anschliessen** – GPIO 22 (Pin 15) zum ERR des AMIS-30543. Ohne ihn merkt das Programm keinen Treiberfehler
  (z. B. eine abgerissene Motorlitze) und schickt weiter Schritte.
- **Herunterfahren mit Up + Down** braucht `sudo` ohne Passwort für `shutdown`. Auf dem Pi eingerichtet
  (10.12.2026) mit der Datei `/etc/sudoers.d/pruefstand`: `user ALL=(root) NOPASSWD: /usr/sbin/shutdown`.
  Nach einem Neuaufsetzen der SD-Karte wieder anlegen.
- **Not-Aus trennt auch den Pi** (er sitzt vor dem 24-V-Netzteil, der DC-DC-Wandler für den Pi hängt daran). Ein
  harter Stromausfall kann die SD-Karte beschädigen. Vorher mit Up + Down herunterfahren. Besser: Not-Aus nur in die
  24-V-Leitung zum Treiber, der Pi bleibt am Netzteil.

## Noch nicht umgesetzt (im Code)

- **Treiber nach einem Ausfall der 24 V neu einschalten** – `steuerung/src/hardware/motor/motor.cpp` schaltet den
  AMIS-30543 nur beim ersten Motorstart ein (`einschalten()`). Fehlen die 24 V einmal (Not-Aus, Schlüsselschalter),
  setzt sich der Treiber zurück, die Endstufe bleibt aus, und der Motor dreht erst nach einem Neustart des Programms.

## Erledigt

- **Weg pro Motorschritt** (09.12.2026) – Gemessen 0.901 mm pro Motorumdrehung (Riemen nominell 2.2 : 1, Spindel
  2 mm), mit 200 Schritten × 1/16 Mikroschritt → `WEG_PRO_SCHRITT_MM` = 0.000281563 mm in `pins.hpp`.
- **Klemmen positionieren** (10.12.2026) – Kein automatisches Fahren mehr nötig: Die Probe wird oben eingespannt,
  die Kraft genullt, dann fährt man die Klemme mit Up / Down an die Probe und spannt unten ein.
- **Weg ohne Kamera** (05.12.2026) – Fällt die Kamera aus, rechnet `weg()` in `steuerung/src/daten.hpp` ab dem
  letzten Kamerawert mit dem Motorweg weiter. Nach 3 s ohne Kamera bricht der Test ab.
- **`DMS_FAKTOR` in `werkzeuge/motor_tasten`** – gleich wie in `pins.hpp`.
