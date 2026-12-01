# Motortest mit Wägezelle (Raspberry Pi 4)

Einzelnes Testprogramm für Motor (DRV8434S) und Wägezelle (HX711), unabhängig vom Hauptprogramm in `steuerung/`.

**Aktueller Stand:** Die Steuerung mit den Up/Down-Tastern (GPIO 9 / 11) ist auskommentiert. Der Motor dreht
abwechselnd `TAKT_S` Sekunden rechts und links, bis `Ctrl+C`. Die Wägezelle wird dabei die ganze Zeit gelesen
und ausgegeben (beim Start wird tariert).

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
make run    # kompilieren und starten (Beenden mit Ctrl+C)
make clean  # Build löschen
```

Einstellungen (Richtung, Geschwindigkeit, SPI, Dehnmessstreifen) stehen oben in `src/motor_tasten.cpp`.

**Achtung:** Die Pins sind dort noch einmal eingetragen. Sie müssen zu `steuerung/src/hardware/pins.hpp` passen
(STEP 17, DIR 27, FAULT 22, SLP 4, SPI 5/6/13/26, HX711 23/24). Wird dort etwas geändert, auch hier ändern.
Das Programm nicht gleichzeitig mit `./start.sh` laufen lassen: beide steuern dieselben Pins.
