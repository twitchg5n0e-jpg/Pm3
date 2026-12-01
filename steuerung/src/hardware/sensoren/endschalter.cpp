#include "hardware/sensoren/endschalter.hpp"

#include "hardware/gpio/gpio.hpp"
#include "hardware/pins.hpp"

namespace {

// Pin beim ersten Aufruf als Eingang mit Pull-up einrichten, dann lesen.
bool gedrueckt(unsigned pin, bool& eingerichtet) {
    if (!eingerichtet) {
        gpio::eingang(pin, gpio::Pull::Hoch);
        gpio::warteUs(10);  // Pull-up kurz wirken lassen
        eingerichtet = true;
    }
    return !gpio::lesen(pin);  // nach GND geschaltet -> LOW = gedrueckt
}

bool rechtsEingerichtet = false;
bool linksEingerichtet = false;

}  // namespace

namespace endschalter {

bool rechts() { return gedrueckt(pins::PIN_ENDSCHALTER_RECHTS, rechtsEingerichtet); }
bool links() { return gedrueckt(pins::PIN_ENDSCHALTER_LINKS, linksEingerichtet); }

}  // namespace endschalter
