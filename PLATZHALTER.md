# Offene Platzhalter und TODOs

Stand: 10.12.2026. Diese Werte sind noch geschätzt oder nicht am Prüfstand bestätigt. Vor dem ersten echten Test
müssen mindestens die Punkte 1 und 2 bestimmt werden, sonst stimmen Kraft und Fahrweg nicht.

## Muss vor dem ersten echten Test bestimmt werden

### 1. Kraftfaktor der Wägezelle – `WAEGEZELLE_N_PRO_MV`, `HX711_MV_PRO_COUNT`
- **Wo:** `steuerung/src/hardware/pins.hpp`
- **Jetzt:** Kalibrierformel `F = -256.39 N/mV * (U - U0)`, U0 wird beim Start tariert. Das gibt ca. -5.13e-4 N pro
  Rohwert. **Nicht bestätigt:** dass x in der Formel die Brückenspannung in mV ist (AVDD 4.3 V, Verstärkung 128),
  ist eine Annahme. War x etwas anderes, nur `HX711_MV_PRO_COUNT` anpassen.
- **Wofür:** Rohwert des HX711 → Newton. Alle Kräfte, Spannungen, Rm, Bruch- und Überlasterkennung hängen daran.
- **So bestimmen:** Ein bekanntes Gewicht anhängen, z. B. 1 kg = 9.81 N, und mit der angezeigten Kraft vergleichen.
  Mit 2–3 Gewichten prüfen, ob es linear ist. `werkzeuge/motor_tasten` zeigt Counts und Newton an.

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
| Überlast | `einstellungen.hpp` `UEBERLAST_N` | 1000 N | Auf die Nennlast der Wägezelle setzen (mit Reserve darunter). Der HX711 selbst stösst mit dem jetzigen Faktor erst bei ca. 4300 N an. TPU braucht unter 100 N. |
| HX711-Messrate | Hardware: RATE-Pin des HX711 | 10 Werte/s (RATE auf GND) | Mit RATE auf VCC wären es 80/s. Dann `HX711_TIMEOUT_MS` (`pins.hpp`) und `MESSFREQUENZ_HZ` (`einstellungen.hpp`) anpassen. |
| Marker-Vorlage | `webserver/kamera.py` `ARUCO_GROESSE_MM`, `ARUCO_LUECKE_MM` | Marker 30 mm, Lücke 30 mm | Die gedruckten Marker nachmessen. Stimmt das Verhältnis nicht, stimmt der Linienabstand in mm nicht. |
| Tiefen-Faktor | `webserver/kamera.py` `TIEFEN_FAKTOR` | 1.0 (Probe in der Ebene der Marker) | Die Probe liegt vor den Markern und wirkt darum grösser. Bekannten Linienabstand durch den angezeigten teilen, oder (Kamera-Abstand − Vorstand) / Kamera-Abstand. |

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
