// CSV-Datei eines Tests (Beschreibung in csv.hpp)
#include "messung/csv.hpp"

#include <filesystem>
#include <system_error>

#include "ausgabe/meldungen.hpp"

namespace csv {

// true = Kopf steht schon in der Datei (genau einmal pro Test)
static bool kopfGeschrieben = false;

// Wird der Test vor der Vorkraft beendet (Stopp, Not-Halt im Vorlauf), fehlt der Kopf noch: dann jetzt
// schreiben, sonst bliebe die Datei leer. Die Messlaenge vom Start des Tests gilt dann.
static void kopfNachholen() {
    if (!kopfGeschrieben) kopfSchreiben();
}

void anlegen() {
    kopfGeschrieben = false;
    // Mit error_code: Ein Fehler (z. B. keine Schreibrechte) beendet so nicht das ganze Programm, sondern der Test
    // laeuft ohne CSV (Meldung unten).
    std::error_code fehler;
    std::filesystem::create_directories(einstellung::ORDNER_MESSUNGEN, fehler);
    std::string name = probe.name;
    for (int nr = 2;
         std::filesystem::exists(std::string(einstellung::ORDNER_MESSUNGEN) + "/" + name + ".csv", fehler); ++nr)
        name = probe.name + "_" + std::to_string(nr);
    test.csvDatei = std::string(einstellung::ORDNER_MESSUNGEN) + "/" + name + ".csv";
    meldungen::senden("csv", name);  // das Handy laedt die Datei spaeter unter diesem Namen herunter
    test.csv.open(test.csvDatei);
    if (!test.csv) meldungen::ereignis("CSV kann nicht geschrieben werden: " + test.csvDatei);  // Test laeuft trotzdem
}

void kopfSchreiben() {
    if (!test.csv.is_open() || kopfGeschrieben) return;
    kopfGeschrieben = true;
    // Dateiname ohne Ordner und ohne .csv, z.B. "TPU_01"
    const std::string name = std::filesystem::path(test.csvDatei).stem().string();
    test.csv << "L;B;T;Name\n"
             << test.messlaenge << ';' << probe.breite << ';' << probe.dicke << ';' << name << '\n'
             << ";;;\n"
             << ";;;" << std::endl;   // endl = sofort auf die Karte
}

void punktSchreiben(const Messpunkt& p) {
    // std::endl schreibt sofort auf die Karte (sonst bleiben einige hundert Punkte im Puffer und sind bei
    // einem Absturz, Stromausfall oder kill weg). Bei hoechstens 50 Punkten pro Sekunde kein Problem.
    if (test.csv.is_open())
        test.csv << test.reihe.size() << ';' << p.zeit * 1000 << ';' << p.weg << ';' << p.kraft << std::endl;
}

bool offen() { return test.csv.is_open(); }

void speichern() {
    if (test.csvDatei.empty()) return;
    kopfNachholen();
    test.csv.close();
    meldungen::ereignis("CSV gespeichert: " + test.csvDatei);
}

void schliessen() {
    kopfNachholen();
    test.csv.close();
}

}  // namespace csv
