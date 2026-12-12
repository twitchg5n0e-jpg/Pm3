# Offene Platzhalter und TODOs

Stand: 12.12.2026. Im Code ist nichts mehr offen. Was noch fehlt, braucht eine Messung am Prüfstand oder eine Angabe
aus einem Datenblatt.

## Noch zu bestimmen (am Prüfstand oder im Datenblatt)

| Was | Wo | Jetzt | So bestimmen |
| --- | --- | --- | --- |
| **Überlast** | `einstellungen.hpp` `UEBERLAST_N` | 1000 N | Auf die Nennlast der Wägezelle setzen (Typenschild / Datenblatt), mit Reserve darunter. Der HX711 stösst erst bei ca. 5800 N an. TPU braucht unter 100 N. |
| **Motorstrom** | `pins.hpp` `MOTOR_STROM_MA` | 1000 mA (Stufe 955 mA) | Nennstrom vom Typenschild des Motors; nicht darüber. Motor/Treiber zu heiss → kleiner, Schrittverlust → grösser (ohne Kühlkörper höchstens ca. 1800 mA). |
| **Marker-Vorlage** | `webserver/kamera.py` `ARUCO_GROESSE_MM`, `ARUCO_LUECKE_MM` | 30 mm / 30 mm | Die gedruckten Marker mit der Schieblehre nachmessen. Weicht das Verhältnis ab, stimmen die mm-Werte nicht (der Tiefen-Faktor gleicht das bisher mit aus). |
| **HX711-Messrate** | Hardware: RATE-Pin des HX711 | 10 Werte/s (RATE auf GND) | Am Board nachsehen. Mit RATE auf VCC wären es 80/s: dann `HX711_TIMEOUT_MS` (`pins.hpp`) und `MESSFREQUENZ_HZ` (`einstellungen.hpp`) anpassen. |
| **Höchste Schrittrate** | `pins.hpp` `SCHRITT_PERIODE_MIN_US` | 200 µs (= 84 mm/min) | Nur bei Schrittverlust grösser machen. Der Test fährt fest 10 mm/min, die Handfahrt 30 mm/min. |

## Verdrahtung (offen)

- **ERR anschliessen** – GPIO 22 (Pin 15) zum ERR des AMIS-30543. Ohne ihn merkt das Programm keinen Treiberfehler
  (z. B. eine abgerissene Motorlitze) und schickt weiter Schritte.
- **Endschalter unten (GPIO 21)** – Das Modul lieferte am 12.12.2026 keine eigene Spannung (VCC oder SGN prüfen).
  Mit dem Pull-up des Pi liest der Pin frei, auch wenn das Kabel ab ist: dann hielte der Motor dort nicht an.
- **Not-Aus trennt auch den Pi** (er sitzt vor dem 24-V-Netzteil, der DC-DC-Wandler für den Pi hängt daran). Ein
  harter Stromausfall kann die SD-Karte beschädigen. Vorher mit Up + Down herunterfahren. Besser: Not-Aus nur in die
  24-V-Leitung zum Treiber, der Pi bleibt am Netzteil.

## Erledigt

- **Grösster Klemmenabstand** (12.12.2026) – 165 mm von Klemmenspitze zu Klemmenspitze, bewegliche Klemme am
  Endschalter in Zugrichtung. `KLEMMEN_ABSTAND_MAX_MM = 165` in `web/index.html` (vorher geschätzt 440 mm). Von der
  eingegebenen (ganzen) Probenlänge stecken `EINSPANN_MM = 80` in den Backen. Das Handy hält 5 mm vor dem Endschalter
  an: Fahrweg höchstens 160 mm − (Probenlänge − 80 mm).
- **Kraftfaktor der Wägezelle** (12.12.2026) – Mit Gewichten: 2.2 kg (21.58 N) zeigte 16.5 N, 0.54 kg (5.30 N)
  zeigte 4.4 N. Steigung 1.346 plus 0.62 N Versatz (vermutlich der Haken, fällt beim Nullen weg).
  `WAEGEZELLE_KORREKTUR = 1.3458` in `pins.hpp` → −345.06 N/mV. Nachprüfen mit einem dritten Gewicht: weicht es ab,
  `WAEGEZELLE_KORREKTUR` × (Soll / Angezeigt).
- **Tiefen-Faktor der Kamera** (12.12.2026) – Linien mit Schieblehre 69 mm, im entzerrten Bild 871 px →
  `TIEFEN_FAKTOR = 0.792` in `webserver/kamera.py`. Bei anderem Abstand Handy–Probe neu messen; ändert nur die
  mm-Werte, nicht die Dehnung in %.
- **Drehrichtung und Endschalter** (10. und 12.12.2026) – `DIR_RECHTS = false`, `ZUG_RICHTUNG = 'l'`. In Zugrichtung
  kommt der Endschalter oben (GPIO 20, im Code `links`), gegen die Zugrichtung der untere (GPIO 21, `rechts`).
  Taster Up / Down nicht vertauscht (`HANDFAHRT_UMGEKEHRT = false`).
- **Treiber nach einem Ausfall der 24 V** (12.12.2026) – `motor::start()` liest vor jedem Start CR2 zurück. Hat sich
  der AMIS-30543 zurückgesetzt (Not-Aus, Schlüsselschalter), wird er neu eingeschaltet. Vorher drehte der Motor erst
  nach einem Neustart des Programms wieder.
- **Herunterfahren mit Up + Down** (10.12.2026) – `sudo` ohne Passwort nur für `shutdown`, Datei
  `/etc/sudoers.d/pruefstand`: `user ALL=(root) NOPASSWD: /usr/sbin/shutdown`. Nach einem Neuaufsetzen der SD-Karte
  wieder anlegen.
- **Weg pro Motorschritt** (09.12.2026) – Gemessen 0.901 mm pro Motorumdrehung (Riemen nominell 2.2 : 1, Spindel
  2 mm), mit 200 Schritten × 1/16 Mikroschritt → `WEG_PRO_SCHRITT_MM` = 0.000281563 mm in `pins.hpp`.
- **Klemmen positionieren** (10.12.2026) – Kein automatisches Fahren nötig: Die Probe wird oben eingespannt, die
  Kraft genullt, dann fährt man die Klemme mit Up / Down an die Probe und spannt unten ein.
- **Weg ohne Kamera** (05.12.2026) – Fällt die Kamera aus, rechnet `weg()` in `steuerung/src/daten.hpp` ab dem
  letzten Kamerawert mit dem Motorweg weiter. Nach 3 s ohne Kamera bricht der Test ab.
- **`DMS_FAKTOR` in `werkzeuge/motor_tasten`** – gleich wie in `pins.hpp` (mit Korrektur 1.3458).
