// Meldungen ins Terminal und ans Netz (Beschreibung in meldungen.hpp)
#include "ausgabe/meldungen.hpp"

#include <chrono>
#include <cstdio>

#include "daten.hpp"
#include "hardware/motor/motor.hpp"
#include "messung/auswertung.hpp"
#include "netzwerk/befehlsserver.hpp"

namespace {

// Text als JSON-String in Anfuehrungszeichen. " und \ bekommen ein \ davor, Steuerzeichen
// (z. B. Zeilenumbruch) werden zu Leerzeichen, sonst waere die JSON-Zeile kaputt.
std::string json(const std::string& text) {
    std::string aus = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') aus += '\\';
        aus += (static_cast<unsigned char>(ch) < 0x20) ? ' ' : ch;
    }
    return aus + "\"";
}

}  // namespace

namespace meldungen {

void senden(const char* art, const std::string& text) {
    befehlsserver::senden(std::string("{\"") + art + "\": " + json(text) + "}");
}

// z. B. {"zustand": "PRUEFUNG", "kraft": 12.3, "weg": 0.45, "dehnung": 0.9}
void status(double kraft, double weg) {
    char zeile[200];
    const bool vorlauf = zustand == Zustand::PRUEFUNG && !test.vorkraftErreicht;
    std::snprintf(zeile, sizeof zeile, "{\"zustand\": \"%s\", \"kraft\": %.4f, \"weg\": %.5f, \"dehnung\": %.5f%s}",
                  zustandName(zustand), kraft, weg, auswertung::dehnungProzent(weg),
                  vorlauf ? ", \"vorlauf\": true" : "");
    befehlsserver::senden(zeile);
}

void status() { status(werte.kraft(), werte.weg()); }

void hinweis(const std::string& text) {
    std::printf("   abgelehnt: %s\n", text.c_str());
    senden("hinweis", text);
}

void ereignis(const std::string& text) {
    std::printf("   %s\n", text.c_str());
    senden("ereignis", text);
}

void fehler(const std::string& ursache) {
    std::printf("   FEHLER: %s\n", ursache.c_str());
    senden("ergebnis", "Fehler: " + ursache);
}

// In der Pruefung (nach dem Vorlauf) geht kein Status ans Netz: dort schickt jede Messung ihre Werte selbst,
// damit im Diagramm auf dem Handy genau die Punkte der CSV erscheinen.
void datenstrom() {
    static Uhr::time_point naechsteAusgabe, naechsterStatus;
    const auto jetzt = Uhr::now();
    if (jetzt >= naechsterStatus && (zustand != Zustand::PRUEFUNG || !test.vorkraftErreicht)) {
        naechsterStatus = jetzt + std::chrono::milliseconds(einstellung::STATUS_MS);
        status();
    }
    if (jetzt < naechsteAusgabe) return;   // ins Terminal nur 1x pro Sekunde, sonst wird es zu viel
    naechsteAusgabe = jetzt + std::chrono::seconds(1);
    // Der Weg gilt nur ab dem Nullen. Vor dem Test den gemessenen Linienabstand zeigen (zum Ausrichten).
    const bool testLaeuft = zustand == Zustand::PRUEFUNG || zustand == Zustand::AUSWERTEN || zustand == Zustand::ENDE;
    char optik[48] = "Linienabstand -";
    if (testLaeuft) std::snprintf(optik, sizeof optik, "Weg = %.4f mm", werte.weg());
    else if (werte.optikAktuell()) std::snprintf(optik, sizeof optik, "Linienabstand = %.4f mm", werte.optik);
    std::printf("[%s] F = %.3f N  %s  Motor %s\n", zustandName(zustand), werte.kraft(), optik,
                motor::laeuft() ? "laeuft" : "steht");
}

void ergebnis() {
    std::string text = test.grund;
    char teil[120];
    // Kein Rm in der Zeile: Auf dem Handy steht statt Rm der E-Modul (rechnet der Webserver aus der CSV, wie im PDF)
    std::snprintf(teil, sizeof teil, " · Fmax %.1f N bei %.2f %%", test.maxKraft, test.dehnungBeiMaxKraft);
    text += teil;
    if (test.bruch) std::snprintf(teil, sizeof teil, " · Bruch bei %.2f %% (%.2f MPa)", test.bruchDehnung, test.bruchSpannung);
    else std::snprintf(teil, sizeof teil, " · kein Bruch");
    text += teil;
    if (test.fmaxOhneKamera || test.bruchOhneKamera) text += " · Dehnung unsicher (Kamera fehlte)";
    std::printf("   ERGEBNIS: %s\n", text.c_str());
    senden("ergebnis", text);

    // Dieselben Werte als Zahlen fuer die Ergebnis-Ansicht auf dem Handy (0 = nicht bestimmbar)
    char kennwerte[400];
    std::snprintf(kennwerte, sizeof kennwerte,
                  "{\"kennwerte\": {\"fmax_n\": %.3f, \"rm_mpa\": %.3f, \"dehnung_fmax_prozent\": %.4f, "
                  "\"bruch\": %s, \"bruchspannung_mpa\": %.3f, \"bruchdehnung_prozent\": %.4f, "
                  "\"punkte\": %zu}}",
                  test.maxKraft, test.maxSpannung, test.dehnungBeiMaxKraft, test.bruch ? "true" : "false",
                  test.bruchSpannung, test.bruchDehnung, test.reihe.size());
    befehlsserver::senden(kennwerte);
}

}  // namespace meldungen
