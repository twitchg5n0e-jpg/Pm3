#pragma once

// Alle Pins und Hardware-Einstellungen des Pruefstands an EINEM Ort.
// Pin-Nummern sind BCM-Nummern (GPIOxx), NICHT die physischen Pin-Nummern der Stiftleiste.
//
// Belegung (BCM -> Stiftleiste):
//   GPIO  4 -> Pin  7   AMIS-30543 CLR (HIGH = Reset)
//   GPIO  5 -> Pin 29   AMIS-30543 CLK (SPI)
//   GPIO  6 -> Pin 31   AMIS-30543 DI  (SPI, Pi -> Treiber)
//   GPIO  7 -> Pin 26   LED gelb
//   GPIO  8 -> Pin 24   LED gruen
//   GPIO  9 -> Pin 21   Taster Up   (Klemme von Hand nach oben)
//   GPIO 10 -> Pin 19   Taster Start (Test starten)
//   GPIO 11 -> Pin 23   Taster Down (Klemme von Hand nach unten)
//   GPIO 12 -> Pin 32   LED blau
//   GPIO 13 -> Pin 33   AMIS-30543 DO  (SPI, Treiber -> Pi)
//   GPIO 17 -> Pin 11   AMIS-30543 NXT (Schritt)
//   GPIO 20 -> Pin 38   Endschalter oben  (im Code "links": Ende in Zugrichtung, max. ausgezogen)
//   GPIO 21 -> Pin 40   Endschalter unten (im Code "rechts": Ende gegen die Zugrichtung)
//   GPIO 22 -> Pin 15   AMIS-30543 ERR
//   GPIO 23 -> Pin 16   HX711 DOUT
//   GPIO 24 -> Pin 18   HX711 PD_SCK
//   GPIO 25 -> Pin 22   LED rot
//   GPIO 26 -> Pin 37   AMIS-30543 CS  (SPI Chip Select)
//   GPIO 27 -> Pin 13   AMIS-30543 DIR
//
// Abweichung vom Schema: Die blaue LED ist dort an GPIO 1 (Pin 28) gezeichnet. GPIO 1 ist ID_SC und vom Pi
// fuer HAT-EEPROMs reserviert, darum hier GPIO 12 (Pin 32).
//
// Schluesselschalter und Not-Aus haengen laut Schema in der Speisung (24 V bzw. 230 V), nicht an einem GPIO.

namespace pins {

// ---------------------------------------------------------------------------------------------
// Schrittmotor mit Treiber AMIS-30543 (Pololu md27a). IOREF an 3.3 V, VMOT 6 ... 30 V (hier 24 V).
// ---------------------------------------------------------------------------------------------

constexpr unsigned PIN_STEP  = 17;  // NXT: jede steigende Flanke = ein Schritt
constexpr unsigned PIN_DIR   = 27;  // Drehrichtung
constexpr unsigned PIN_FAULT = 22;  // ERR: Fehlermeldung, aktiv LOW
constexpr unsigned PIN_CLR   = 4;   // CLR: HIGH setzt den Treiber zurueck, im Betrieb LOW

// Software-SPI zum AMIS-30543 (SPI-Mode 0, 8 Bit)
constexpr unsigned PIN_SPI_SCLK = 5;   // CLK: Takt
constexpr unsigned PIN_SPI_SDI  = 6;   // DI: Daten Pi -> Treiber
constexpr unsigned PIN_SPI_SDO  = 13;  // DO: Daten Treiber -> Pi
constexpr unsigned PIN_SPI_SCS  = 26;  // CS: Chip Select, aktiv LOW

// Pegel an DIR fuer "rechts" (= Up, nach oben, zum Endschalter oben). Dreht der Motor falsch herum -> umdrehen.
// 10.12.2026 mit AMIS-30543 und neuem Motor: Up fuhr nach unten, darum false.
constexpr bool DIR_RECHTS = false;

// Weg der Klemme (Traverse) pro Schritt in mm. Daraus wird die Zuggeschwindigkeit (mm/min) in die
// Schrittperiode umgerechnet. = Weg pro Motorumdrehung / (Vollschritte pro Umdrehung * Mikroschritte).
// Pruefstand: Riemen 2.2 : 1 ins Langsame, Spindel 2 mm Steigung, Motor 200 Schritte (1.8 Grad),
// Treiber auf 1/16 Mikroschritt eingestellt (motor.cpp).
// Gemessen am Pruefstand (09.12.2026): 0.901 mm pro Motorumdrehung
// (nominell 2 mm / 2.2 = 0.909 mm, also 0.9 % weniger; die echte Untersetzung ist 2 / 0.901 = 2.22).
// -> 0.901 / (200 * 16) = 0.000281563 mm pro Schritt.
constexpr double WEG_PRO_MOTORUMDREHUNG_MM = 0.901;  // gemessen
constexpr double SPINDEL_STEIGUNG_MM = 2.0;
constexpr double RIEMEN_UNTERSETZUNG = SPINDEL_STEIGUNG_MM / WEG_PRO_MOTORUMDREHUNG_MM;  // gemessen 2.22 (nominell 2.2)
constexpr double VOLLSCHRITTE_PRO_UMDREHUNG = 200;
constexpr double MIKROSCHRITTE = 16;
constexpr double WEG_PRO_SCHRITT_MM = WEG_PRO_MOTORUMDREHUNG_MM / (VOLLSCHRITTE_PRO_UMDREHUNG * MIKROSCHRITTE);

// Kuerzeste erlaubte Zeit pro Schritt (us). Schneller verliert der Motor Schritte.
// Begrenzt die hoechste Geschwindigkeit: 60e6 * WEG_PRO_SCHRITT_MM / 200 us = 84 mm/min
// (Motor dann ca. 94 U/min, Spindel 42 U/min).
constexpr double SCHRITT_PERIODE_MIN_US = 200;

// Motorstrom pro Spule in mA. Der AMIS-30543 kann 245 ... 3000 mA in Stufen; genommen wird die naechste Stufe
// darunter (1000 -> 955 mA). Ohne Kuehlkoerper hoechstens ca. 1800 mA. Nicht ueber den Nennstrom des Motors.
// Wird der Motor oder der Treiber zu heiss -> kleiner; fehlt Kraft / verliert Schritte -> groesser.
constexpr unsigned MOTOR_STROM_MA = 1000;

// ---------------------------------------------------------------------------------------------
// Endschalter-Module (VCC 3.3 V, GND, SGN an GPIO; interner Pull-up, betaetigt = LOW).
// !!! Am Modul pruefen: gibt es betaetigt HIGH aus, loest der Endschalter nicht aus !!!
// ---------------------------------------------------------------------------------------------

// Welcher Endschalter wird in welcher Drehrichtung erreicht? Am Pruefstand bestimmt (12.12.2026): beim Ziehen
// (ZUG_RICHTUNG 'l') kommt der Endschalter oben (GPIO 20), also gehoert er zu "links". Vertauscht ueberwacht der
// Motor beim Ziehen den falschen Endschalter und faehrt ueber das Ende hinaus.
constexpr unsigned PIN_ENDSCHALTER_RECHTS = 21;  // END-unten: wird erreicht, wenn der Motor rechts dreht
constexpr unsigned PIN_ENDSCHALTER_LINKS  = 20;  // END-oben:  wird erreicht, wenn der Motor links dreht (Zug)

// ---------------------------------------------------------------------------------------------
// Bedienelemente: 4 LEDs, Schluesselschalter, Not-Aus
// ---------------------------------------------------------------------------------------------

// LEDs: GPIO -> Vorwiderstand (z. B. 330 Ohm) -> LED -> GND. HIGH = leuchtet.
// Ein GPIO liefert hoechstens ca. 16 mA bei 3.3 V. Meldeleuchten mit 12/24 V brauchen einen Transistor!
constexpr unsigned PIN_LED_GRUEN = 8;   // bereit (Schluessel ein, kein Test, kein Fehler)
constexpr unsigned PIN_LED_GELB  = 7;   // Test laeuft
constexpr unsigned PIN_LED_ROT   = 25;  // Fehler oder Not-Aus
constexpr unsigned PIN_LED_BLAU  = 12;  // Kamera sieht die Probe (Marker im Bild, Linienpaar wird verfolgt)

// Schluesselschalter: Schliesser zwischen GPIO und GND, interner Pull-up. "ein" = LOW.
// Ohne Freigabe startet kein Test; wird er waehrend des Tests ausgeschaltet, bricht der Test ab.
// Laut Schema schaltet der Schluesselschalter die 24 V (und damit auch den Pi): kein GPIO, darum false.
constexpr unsigned PIN_SCHLUESSEL = 18;
constexpr bool SCHLUESSEL_VORHANDEN = false;  // true = zusaetzlich an diesem GPIO verdrahtet

// Not-Aus: OEFFNER zwischen GPIO und GND, interner Pull-up. Normal = LOW, gedrueckt oder Kabel ab = HIGH.
// !!! Der Not-Aus muss mit einem zweiten Kontakt die Motorspannung direkt trennen. Dieser Pin meldet es nur. !!!
// Laut Schema trennt der Not-Aus die 230 V vor dem Netzteil (und damit auch den Pi): kein GPIO, darum false.
constexpr unsigned PIN_NOTAUS = 19;
constexpr bool NOTAUS_VORHANDEN = false;     // true = zusaetzlich an diesem GPIO verdrahtet

// Taster Up / Down: Klemme von Hand fahren, solange der Taster gedrueckt ist (nicht waehrend eines Tests).
// Taster zwischen 3.3 V und GPIO, interner Pull-down. Gedrueckt = HIGH. Nicht verdrahtet = nie gedrueckt.
constexpr unsigned PIN_TASTER_UP   = 9;   // Richtung: siehe HANDFAHRT_UMGEKEHRT in einstellungen.hpp
constexpr unsigned PIN_TASTER_DOWN = 11;

// Taster Start: startet den Test (wie der Befehl "start"). Verdrahtet wie Up / Down: 3.3 V -> Taster -> GPIO.
constexpr unsigned PIN_TASTER_START = 10;

// So lange muss ein Eingang den neuen Pegel haben, bis er gilt (ms). Gegen Prellen und Stoerungen.
constexpr unsigned ENTPRELL_MS = 10;

// ---------------------------------------------------------------------------------------------
// Waegezelle / Dehnmessstreifen mit HX711
// ---------------------------------------------------------------------------------------------

constexpr unsigned PIN_HX711_DOUT = 23;  // LOW = neuer Messwert bereit
constexpr unsigned PIN_HX711_SCK  = 24;  // Takt. Laenger als 60 us HIGH -> HX711 schaltet ab!

// Taktpulse pro Messung: 25 = Kanal A, Verstaerkung 128 | 26 = Kanal B, 32 | 27 = Kanal A, 64
constexpr unsigned HX711_TAKTE = 25;
// Halbe Taktperiode in Mikrosekunden. Muss deutlich unter 50 us bleiben.
constexpr unsigned HX711_TAKT_US = 1;
// So lange wird auf einen Messwert gewartet (ms). Der HX711 liefert 10 Werte/s (RATE auf GND).
constexpr unsigned HX711_TIMEOUT_MS = 200;
// So viele Werte nach einem Neustart des HX711 (nach einem unterbrochenen Auslesen) verwerfen. 0: Der Neustart dauert
// schon ca. 0.4 s, ein verworfener Wert mehr liess in der Simulation WAEGEZELLE_AUSFALL_MS (1 s) ablaufen ("Waegezelle
// antwortet nicht", Test abgebrochen). Einen falschen ersten Wert entfernt der Median in kraftLesen().
constexpr unsigned HX711_VERWERFEN_NACH_NEUSTART = 0;

// Kalibrierformel der Waegezelle:  F = -256.39 * (x - x0)
//   x  = Brueckenspannung am HX711-Eingang in mV (wie sie das Programm "Motor und dehnmessstreifen/src/dms.cpp"
//        als U anzeigt: Rohwert / 2^23 * 0.5 * AVDD / Verstaerkung)
//   x0 = Spannung ohne Last; wird beim Start der Steuerung tariert (Waegezelle::tarieren(), ohne Last!)
//   F  = Kraft in N
// ANNAHME: x ist in mV. War x bei der Kalibrierung etwas anderes, nur HX711_MV_PRO_COUNT anpassen
// (x = Rohwert direkt: HX711_MV_PRO_COUNT = 1).
// Mit Gewichten nachgemessen (12.12.2026): 2.2 kg (21.58 N) zeigte 16.5 N, 0.54 kg (5.30 N) zeigte 4.4 N.
// Beide passen zu Steigung 1.346 (+ 0.62 N Versatz, vermutlich Haken ca. 63 g; der Versatz faellt beim Nullen weg).
// -> -256.39 * 1.3458 = -345.06 N/mV. Bei weiteren Gewichten: neu = alt * (Soll / Angezeigt), aus der Steigung.
constexpr double WAEGEZELLE_KORREKTUR = 1.3458;   // aus den Gewichten oben
constexpr double WAEGEZELLE_N_PRO_MV = -256.39 * WAEGEZELLE_KORREKTUR;   // Steigung (N pro mV), ca. -345.06
// Gleiche Werte wie in dms.cpp, mit denen die Formel gemessen wurde (HX711_AVDD_V = HX_AVDD, Kanal A).
constexpr double HX711_AVDD_V = 4.3;              // analoge Speisung des HX711 (V)
constexpr double HX711_VERSTAERKUNG = 128;        // passt zu HX711_TAKTE = 25
constexpr double HX711_MV_PRO_COUNT = 0.5 * HX711_AVDD_V / HX711_VERSTAERKUNG * 1000.0 / 8388608.0;  // ca. 2.0e-6 mV
// Daraus N pro Rohwert (ca. -6.91e-4 N): Vollausschlag des HX711 (16.8 mV) = ca. 5800 N
constexpr double WAEGEZELLE_FAKTOR_N = WAEGEZELLE_N_PRO_MV * HX711_MV_PRO_COUNT;
// Anzahl Messwerte fuer den gleitenden Mittelwert (1 = kein Mittelwert).
// Jeder weitere Wert verzoegert die Kraft um 50 ms gegenueber der Kamera (bei 10 Werten/s). Bei 4 Werten
// liegt die Kurve bei 20 mm/min um ca. 0.1 % Dehnung daneben (Rp0.2 ca. 10 % zu klein).
constexpr unsigned WAEGEZELLE_MITTELWERT = 1;
// Erdbeschleunigung fuer Kalibriergewicht (g) -> Kraft (N).
constexpr double ERDBESCHLEUNIGUNG = 9.81;

}  // namespace pins
