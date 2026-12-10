#pragma once

// GPIO fuer den Raspberry Pi 4 (BCM2711), direkt ueber /dev/gpiomem.
// Keine Bibliothek noetig. Der Benutzer muss in der Gruppe "gpio" sein.
// Pin-Nummern sind BCM-Nummern, siehe hardware/pins.hpp. Nur Raspberry Pi 4 (BCM2711).
//
// Beispiel:
//   gpio::ausgang(17);          // Pin 17 als Ausgang, Startwert LOW
//   gpio::schreiben(17, true);  // HIGH
//   gpio::eingang(22, gpio::Pull::Hoch);
//   bool pegel = gpio::lesen(22);
//
// /dev/gpiomem wird beim ersten Aufruf automatisch geoeffnet (std::runtime_error bei Fehler).

namespace gpio {

enum class Pull { Keiner, Hoch, Runter };  // interner Widerstand eines Eingangs

void ausgang(unsigned pin, bool startwert = false);
void eingang(unsigned pin, Pull pull = Pull::Keiner);

void schreiben(unsigned pin, bool hoch);  // true = 3,3 V, false = 0 V
bool lesen(unsigned pin);                 // true = HIGH

// Aktives Warten in Mikrosekunden (sleep waere fuer kurze Pulse viel zu ungenau).
void warteUs(double us);

// Den Raspberry Pi sauber herunterfahren (sudo shutdown). false = nicht erlaubt (sudo verlangt ein Passwort).
// Systemd beendet danach auch dieses Programm mit SIGTERM: der Motor haelt an, ein laufender Test wird gespeichert.
bool piHerunterfahren();

}  // namespace gpio
