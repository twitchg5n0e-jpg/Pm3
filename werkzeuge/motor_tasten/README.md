# Motortest mit Wägezelle (Raspberry Pi 4)

Einzelnes Testprogramm für Motor (AMIS-30543) und Wägezelle (HX711), unabhängig vom Hauptprogramm in `steuerung/`.

Drei Arten:

| Befehl | Was der Motor macht |
| --- | --- |
| `make run` | dreht abwechselnd `TAKT_S` Sekunden rechts und links, bis `Ctrl+C` |
| `make hoch` / `make runter` | dreht dauernd in eine Richtung, bis Ctrl+C oder Endschalter |
| `make tasten` | Up-Taster (GPIO 9) gedrückt halten → rechts, Down-Taster (GPIO 11) → links |
| `make schritte N=10000` | fährt genau `N` Schritte rechts (negativ = links), dann Ende. Zum Bestimmen von `WEG_PRO_SCHRITT_MM` |

Am Endschalter in Drehrichtung hält er an (wie in `steuerung/`: rechts → GPIO 20 oben, links → GPIO 21 unten). Die Taster liegen
zwischen GPIO und 3,3 V (gedrückt = HIGH). Die Wägezelle wird die ganze Zeit gelesen und ausgegeben (beim Start wird
tariert, ohne HX711 wartet das Programm dabei 3 s). Beim Beenden wird der Treiber ausgeschaltet.

## Struktur
```
werkzeuge/motor_tasten/
├── src/            Quellcode (motor_tasten.cpp)
├── build/          hier landet das kompilierte Programm (legt make an)
└── Makefile
```

## Voraussetzungen auf dem Pi
```bash
sudo apt install build-essential gdb
```

## Im Terminal
```bash
make        # kompilieren
make run    # kompilieren und starten: abwechselnd rechts/links (Beenden mit Ctrl+C)
make tasten # mit den Up/Down-Tastern fahren
make schritte N=10000   # genau 10 000 Schritte rechts
make clean  # Build löschen
```

Einstellungen (Richtung, Geschwindigkeit, SPI, Dehnmessstreifen) stehen oben in `src/motor_tasten.cpp`.

**Achtung:** Die Pins sind dort noch einmal eingetragen. Sie müssen zu `steuerung/src/hardware/pins.hpp` passen
(NXT 17, DIR 27, ERR 22, CLR 4, SPI 5/6/13/26, HX711 23/24, Endschalter 20/21). Wird dort etwas geändert, auch hier ändern.
Das Programm nicht gleichzeitig mit `./start.sh` laufen lassen: beide steuern dieselben Pins.
