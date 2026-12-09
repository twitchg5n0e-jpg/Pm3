# Weg pro Motorschritt nachmessen (Raspberry Pi 4)

Prüft `WEG_PRO_SCHRITT_MM` in `steuerung/src/hardware/pins.hpp`, also Riemen-Untersetzung 2.2, Spindel 2 mm,
200 Schritte, 1/16 Mikroschritt. Das Programm fährt einen Soll-Weg; du misst nach, wie weit die Klemme wirklich
gefahren ist, und es rechnet den echten Weg pro Schritt aus.

Motor, Endschalter und Pins kommen direkt aus `steuerung/src` (nichts doppelt eingetragen). Der **Endschalter
bleibt der Stopp**: In jeder Richtung hält der Motor dort an, das Programm meldet es mit `STOPP: Endschalter …`.

## Ablauf

1. `./start.sh` beenden (beide Programme steuern dieselben Pins).
2. `make run` (Standard: 15 mm mit 20 mm/min, **gegen die Zugrichtung**: die Klemmen fahren zusammen).
3. Messschieber oder Massstab an der beweglichen Klemme ansetzen, Position ablesen, **Enter**.
4. Der Motor fährt die Schritte. Danach den gemessenen Weg eintippen (Komma geht auch: `14,9`).
5. Das Programm zeigt:
   - den gemessenen Weg pro Schritt und die Abweichung von `pins.hpp` (bis 1 % = Messgenauigkeit),
   - welche Untersetzung dazu passt,
   - bei Faktor 2 einen Hinweis auf die Mikroschritte oder einen Motor mit 400 Schritten.
6. Zurückfahren (`j`) und noch einmal messen (`j`). Am Ende kommt der Mittelwert aller Messungen.

Weicht der Mittelwert mehr als 1 % ab: `RIEMEN_UNTERSETZUNG` in `pins.hpp` auf die angezeigte Untersetzung setzen
und die Steuerung neu bauen.

## Befehle

```bash
make run              # 15 mm, 20 mm/min
make run WEG=30 V=40  # anderer Soll-Weg (mm) und andere Geschwindigkeit (mm/min)
make run RICHTUNG=zug # in Zugrichtung statt dagegen
make sim              # dasselbe ohne Hardware (simulierter Motor, Endschalter nach 365 mm)
make clean
```

Ctrl+C hält den Motor jederzeit an und schaltet den Treiber aus.
