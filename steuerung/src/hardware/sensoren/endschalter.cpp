#include "hardware/sensoren/endschalter.hpp"

#include "hardware/gpio/gpio.hpp"
#include "hardware/pins.hpp"

namespace {

// Pin beim ersten Aufruf als Eingang mit Pull-up einrichten, dann lesen.
// Gedrueckt gilt nur, wenn der Pin bei ENDSCHALTER_LESUNGEN Messungen im Abstand von ENDSCHALTER_ABSTAND_US
// jedes Mal LOW ist: kurze Stoerimpulse (z. B. von den Motorkabeln eingestreut) halten den Motor so nicht an.
// Ein echter Druck dauert viel laenger und wird trotzdem sofort erkannt (ca. 40 us spaeter).
// Kein Zustand zwischen den Aufrufen: Motor-Thread und Hauptschleife duerfen gleichzeitig lesen.
constexpr int ENDSCHALTER_LESUNGEN = 5;
constexpr double ENDSCHALTER_ABSTAND_US = 10;

bool gedrueckt(unsigned pin, bool& eingerichtet) {
    if (!eingerichtet) {
        gpio::eingang(pin, gpio::Pull::Hoch);
        gpio::warteUs(10);  // Pull-up kurz wirken lassen
        eingerichtet = true;
    }
    for (int i = 0; i < ENDSCHALTER_LESUNGEN; ++i) {
        if (gpio::lesen(pin)) return false;  // einmal HIGH = nicht gedrueckt (nach GND geschaltet -> LOW = gedrueckt)
        if (i + 1 < ENDSCHALTER_LESUNGEN) gpio::warteUs(ENDSCHALTER_ABSTAND_US);
    }
    return true;
}

bool rechtsEingerichtet = false;
bool linksEingerichtet = false;

}  // namespace

namespace endschalter {

bool rechts() { return gedrueckt(pins::PIN_ENDSCHALTER_RECHTS, rechtsEingerichtet); }
bool links() { return gedrueckt(pins::PIN_ENDSCHALTER_LINKS, linksEingerichtet); }

}  // namespace endschalter
