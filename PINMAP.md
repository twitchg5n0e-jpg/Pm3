# Pin-Map Raspberry Pi 4

Stand wie in `steuerung/src/hardware/pins.hpp`. Wird dort ein Pin geändert, auch hier ändern.
Ansicht von oben auf die Stiftleiste, Pin 1 ist bei der SD-Karte.

**So liegt der Pi:** Bauteile nach oben, die Stiftleiste am oberen Rand, USB-A und LAN rechts, USB-C (Strom) und die
zwei HDMI unten, SD-Karte links (Unterseite). Dann ist Pin 1 oben links in der inneren Reihe (eckiges Pad), Pin 2
direkt darüber am Platinenrand. Ungerade Pins innen, gerade Pins am Rand; Pin 39 und 40 sind bei USB und LAN.

**Strom für den Pi:** über die **USB-C-Buchse** (5.1 V, mindestens 3 A, vom DC-DC-Wandler am 24-V-Netzteil).
Pin 2 und 4 (5 V) bleiben frei.

**Legende:** ✅ vom Programm benutzt · ⏳ im Schema, vom Programm noch nicht benutzt · ⚪ vorbereitet, abgeschaltet · – frei

## Stiftleiste (40 Pins)

| Anschluss | GPIO | Pin | Pin | GPIO | Anschluss |
| ---: | ---: | :---: | :---: | :--- | :--- |
| 3.3 V: DRV8434S ENABLE und VSDO, Endschalter VCC, Taster | 3V3 | **1** | **2** | 5V | – frei (Strom über USB-C) |
| – (I2C) | 2 | **3** | **4** | 5V | – frei (Strom über USB-C) |
| – (I2C) | 3 | **5** | **6** | GND | GND |
| ✅ DRV8434S SLEEP | 4 | **7** | **8** | 14 | – (UART) |
| GND | GND | **9** | **10** | 15 | – (UART) |
| ✅ DRV8434S STEP | 17 | **11** | **12** | 18 | ⚪ Schlüsselschalter |
| ✅ DRV8434S DIR | 27 | **13** | **14** | GND | GND |
| ✅ DRV8434S FAULT | 22 | **15** | **16** | 23 | ✅ HX711 DAT |
| 3.3 V: HX711 VDD und VCC | 3V3 | **17** | **18** | 24 | ✅ HX711 CLK |
| ✅ Taster Start | 10 | **19** | **20** | GND | HX711 GND |
| ✅ Taster Up | 9 | **21** | **22** | 25 | ✅ LED rot |
| ✅ Taster Down | 11 | **23** | **24** | 8 | ✅ LED grün |
| GND | GND | **25** | **26** | 7 | ✅ LED gelb |
| – (reserviert, ID_SD) | 0 | **27** | **28** | 1 | – (reserviert, ID_SC) |
| ✅ DRV8434S SCLK | 5 | **29** | **30** | GND | GND |
| ✅ DRV8434S SDI | 6 | **31** | **32** | 12 | ✅ LED blau |
| ✅ DRV8434S SDO | 13 | **33** | **34** | GND | GND |
| ⚪ Not-Aus | 19 | **35** | **36** | 16 | – frei |
| ✅ DRV8434S SCS | 26 | **37** | **38** | 20 | ✅ Endschalter oben |
| GND | GND | **39** | **40** | 21 | ✅ Endschalter unten |

## Nach Baugruppe

### Schrittmotor-Treiber DRV8434S

| Treiber | GPIO | Pin | Richtung | Bemerkung |
| --- | ---: | ---: | --- | --- |
| STEP | 17 | 11 | Pi → Treiber | jede steigende Flanke = ein Schritt |
| DIR | 27 | 13 | Pi → Treiber | Drehrichtung |
| FAULT | 22 | 15 | Treiber → Pi | aktiv LOW, interner Pull-up |
| SLEEP | 4 | 7 | Pi → Treiber | HIGH = wach |
| SCLK | 5 | 29 | Pi → Treiber | SPI-Takt |
| SDI | 6 | 31 | Pi → Treiber | SPI-Daten |
| SDO | 13 | 33 | Treiber → Pi | SPI-Daten |
| SCS | 26 | 37 | Pi → Treiber | Chip Select, aktiv LOW |
| ENABLE | – | 1 | – | fest an 3.3 V |
| VSDO | – | 1 | – | **3.3 V, nicht 5 V** (sonst liefert SDO 5 V an den Pi) |
| VMOT / GND | – | – | – | 24 V und 0 V, 100 µF dazwischen |

Ohne die fünf Leitungen SLEEP, SCLK, SDI, SDO und SCS schaltet das Programm die Endstufe nicht ein.

### Wägezelle (HX711)

| HX711 | GPIO | Pin | Bemerkung |
| --- | ---: | ---: | --- |
| DAT | 23 | 16 | LOW = neuer Messwert bereit |
| CLK | 24 | 18 | Takt |
| VDD + VCC | – | 17 | 3.3 V (nicht 5 V) |
| GND | – | 20 | |

### Endschalter (Module mit VCC, GND, SGN)

| Endschalter | Im Code | GPIO | Pin | Bemerkung |
| --- | --- | ---: | ---: | --- |
| oben | `rechts` | 20 | 38 | betätigt = LOW, interner Pull-up |
| unten | `links` | 21 | 40 | betätigt = LOW, interner Pull-up |

VCC der Module an 3.3 V.

### LEDs

GPIO → Vorwiderstand ca. 330 Ω → LED → GND. HIGH = leuchtet.

| LED | GPIO | Pin | Bedeutung |
| --- | ---: | ---: | --- |
| rot | 25 | 22 | Fehler oder Not-Aus |
| grün | 8 | 24 | bereit |
| gelb | 7 | 26 | Test läuft |
| blau | 12 | 32 | Kamera sieht die Probe. Grün + Blau: der Taster Start startet den Test. Geht sie im Test aus, fehlt der Linienabstand |

Im Papier-Schema ist die blaue LED an GPIO 1 (Pin 28) gezeichnet. Dieser Pin ist beim Pi reserviert,
darum benutzt das Programm GPIO 12 (Pin 32). Im Schema nachziehen.

### Taster

Taster zwischen 3.3 V und GPIO, interner Pull-down. Gedrückt = HIGH.

| Taster | GPIO | Pin | Funktion |
| --- | ---: | ---: | --- |
| Up | 9 | 21 | Klemme fährt nach oben, solange gedrückt. Erst wenn die Probe oben eingespannt und genullt ist, und nach dem Test zum Entlasten. Hält bei 5 N an |
| Down | 11 | 23 | Klemme fährt nach unten, solange gedrückt. Gleich wie Up |
| Start | 10 | 19 | startet den Test, genau wie der Knopf «Test starten» auf dem Handy |
| Up + Down | 9 + 11 | 21 + 23 | **beide 3 s halten: Pi herunterfahren**. Nur vor dem Test (BEREIT) oder danach (ENDE, FEHLER). Beim Halten blinken alle LEDs |

**Ausschalten:** Up + Down 3 s halten, warten, bis die grüne LED auf dem Pi aus ist (ca. 10 s), erst dann den Strom
abschalten. Der Not-Aus trennt auch den Pi vom Strom: Wird er bei laufendem Pi gedrückt, kann die SD-Karte kaputtgehen
(der Pi startet dann immer wieder neu). Zum Herunterfahren braucht der Benutzer `sudo` ohne Passwort (Raspberry Pi OS:
Standard).

### Schlüsselschalter und Not-Aus

Beide hängen laut Schema in der Speisung und brauchen keinen GPIO:

- **Not-Aus:** Öffner in der 230-V-Phase vor dem Netzteil.
- **Schlüsselschalter:** in der 24-V-Leitung nach dem Netzteil (C und NO).

GPIO 18 (Pin 12) und GPIO 19 (Pin 35) sind im Programm dafür vorbereitet, aber abgeschaltet
(`SCHLUESSEL_VORHANDEN` und `NOTAUS_VORHANDEN` in `pins.hpp` stehen auf `false`).

## Noch frei

GPIO 16 (Pin 36), dazu GPIO 18 und 19, solange Schlüsselschalter und Not-Aus nicht am Pi hängen.
GPIO 2, 3 (I2C) und 14, 15 (UART) besser frei lassen.
