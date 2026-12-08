#pragma once

// Alle Pins und Hardware-Einstellungen des Pruefstands an EINEM Ort.
// Pin-Nummern sind BCM-Nummern (GPIOxx), NICHT die physischen Pin-Nummern der Stiftleiste.
//
// Belegung (BCM -> Stiftleiste):
//   GPIO  4 -> Pin  7   DRV8434S SLP
//   GPIO  5 -> Pin 29   DRV8434S SCLK (SPI)
//   GPIO  6 -> Pin 31   DRV8434S SDI  (SPI, Pi -> Treiber)
//   GPIO 13 -> Pin 33   DRV8434S SDO  (SPI, Treiber -> Pi)
//   GPIO 16 -> Pin 36   Endschalter links
//   GPIO 17 -> Pin 11   DRV8434S STEP
//   GPIO 22 -> Pin 15   DRV8434S FAULT
//   GPIO 23 -> Pin 16   HX711 DOUT
//   GPIO 24 -> Pin 18   HX711 PD_SCK
//   GPIO 25 -> Pin 22   Endschalter rechts
//   GPIO 26 -> Pin 37   DRV8434S SCS  (SPI Chip Select)
//   GPIO 27 -> Pin 13   DRV8434S DIR

namespace pins {

// ---------------------------------------------------------------------------------------------
// Schrittmotor mit Treiber DRV8434S
// ---------------------------------------------------------------------------------------------

constexpr unsigned PIN_STEP  = 17;  // jede Flanke HIGH = ein Schritt
constexpr unsigned PIN_DIR   = 27;  // Drehrichtung
constexpr unsigned PIN_FAULT = 22;  // Fehlermeldung, aktiv LOW
constexpr unsigned PIN_SLP   = 4;   // HIGH = Treiber wach

// Software-SPI zum DRV8434S
constexpr unsigned PIN_SPI_SCLK = 5;   // Takt
constexpr unsigned PIN_SPI_SDI  = 6;   // Daten Pi -> Treiber
constexpr unsigned PIN_SPI_SDO  = 13;  // Daten Treiber -> Pi
constexpr unsigned PIN_SPI_SCS  = 26;  // Chip Select, aktiv LOW

// Pegel an DIR fuer "rechts". Dreht der Motor falsch herum -> false.
constexpr bool DIR_RECHTS = true;

// Weg der Klemme (Traverse) pro Schritt in mm. Daraus wird die Zuggeschwindigkeit (mm/min) in die
// Schrittperiode umgerechnet. = Spindelsteigung / (Vollschritte pro Umdrehung * Mikroschritte * Getriebe).
// Beispiel: 2 mm Steigung, 200 Schritte, 1/16 Mikroschritt -> 2 / 3200 = 0.000625 mm.
// !!! PLATZHALTER: am Pruefstand bestimmen (z. B. 10000 Schritte fahren und den Weg messen) !!!
constexpr double WEG_PRO_SCHRITT_MM = 0.000625;

// Kuerzeste erlaubte Zeit pro Schritt (us). Schneller verliert der Motor Schritte.
// Begrenzt die hoechste Geschwindigkeit: 60e6 * WEG_PRO_SCHRITT_MM / 500 us = 75 mm/min.
constexpr double SCHRITT_PERIODE_MIN_US = 500;

// Motorstrom in Prozent des Maximalstroms des Treibers (6.25 % Schritte, 6.25 … 100).
// Wird der Motor oder der Treiber zu heiss -> kleiner; fehlt Kraft / verliert Schritte -> groesser.
constexpr double STROM_PROZENT = 50.0;

// ---------------------------------------------------------------------------------------------
// Endschalter (zwischen GPIO und GND, interner Pull-up -> betaetigt = LOW)
// ---------------------------------------------------------------------------------------------

constexpr unsigned PIN_ENDSCHALTER_RECHTS = 25;  // wird erreicht, wenn der Motor rechts dreht
constexpr unsigned PIN_ENDSCHALTER_LINKS  = 16;  // wird erreicht, wenn der Motor links dreht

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

// Kalibrierformel der Waegezelle:  F = -256.39 * (x - x0)
//   x  = Rohwert des HX711
//   x0 = Rohwert ohne Last; wird beim Start der Steuerung tariert (Waegezelle::tarieren(), ohne Last!)
//   F  = Kraft in N
constexpr double WAEGEZELLE_FAKTOR_N = -256.39;
// Anzahl Messwerte fuer den gleitenden Mittelwert (1 = kein Mittelwert).
// Jeder weitere Wert verzoegert die Kraft um 50 ms gegenueber der Kamera (bei 10 Werten/s). Bei 4 Werten
// lag die Kurve in der Simulation bei 20 mm/min um ca. 0.1 % Dehnung daneben (Rp0.2 ca. 10 % zu klein).
constexpr unsigned WAEGEZELLE_MITTELWERT = 1;
// Erdbeschleunigung fuer Kalibriergewicht (g) -> Kraft (N).
constexpr double ERDBESCHLEUNIGUNG = 9.81;

}  // namespace pins
