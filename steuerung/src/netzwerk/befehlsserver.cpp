// Befehlsserver: nimmt Befehle ueber TCP an und schickt Zeilen zurueck (Beschreibung in befehlsserver.hpp).
//
// Alles ist "nicht blockierend": accept(), read() und send() kehren sofort zurueck, auch wenn nichts
// da ist. So bleibt die Hauptschleife in main.cpp nie haengen und misst weiter, egal ob und was
// ueber das Netz kommt.
#include "netzwerk/befehlsserver.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <deque>
#include <vector>

namespace befehlsserver {

namespace {  // nur in dieser Datei sichtbar

// Eine offene Verbindung (normalerweise nur eine: der Python-Webserver)
struct Verbindung {
    int fd;              // Socket der Verbindung
    std::string puffer;  // angefangene Zeile: TCP liefert Bytes, nicht ganze Zeilen
};

int server = -1;                     // Socket, der auf neue Verbindungen wartet, -1 = nicht gestartet
std::vector<Verbindung> verbindungen;
std::deque<std::string> befehle;     // fertige Zeilen, die main.cpp noch nicht abgeholt hat

void nichtBlockierend(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

// Alle neuen Verbindungen annehmen, die gerade warten
void annehmen() {
    while (true) {
        const int fd = accept(server, nullptr, nullptr);
        if (fd < 0) return;  // keine (weitere) neue Verbindung
        nichtBlockierend(fd);
        verbindungen.push_back({fd, ""});
        std::puts("   Netz: verbunden");
    }
}

// Alles lesen, was gerade da ist, und an jedem "\n" in eine fertige Zeile trennen.
// Rueckgabe false = die Gegenseite hat die Verbindung geschlossen.
bool lesen(Verbindung& v) {
    char daten[1024];
    while (true) {
        const ssize_t n = read(v.fd, daten, sizeof daten);
        if (n == 0) return false;                                   // geschlossen
        if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK;  // im Moment nichts mehr da: ok
        for (ssize_t i = 0; i < n; ++i) {
            if (daten[i] == '\n') {          // Zeile fertig -> in die Warteschlange
                befehle.push_back(v.puffer);
                v.puffer.clear();
            } else if (daten[i] != '\r') {   // '\r' weglassen (Windows-Zeilenende)
                v.puffer += daten[i];
            }
        }
    }
}

void schliessen(std::size_t i) {
    close(verbindungen[i].fd);
    verbindungen.erase(verbindungen.begin() + static_cast<long>(i));
    std::puts("   Netz: getrennt");
}

}  // namespace

bool starten(unsigned short port) {
    server = socket(AF_INET, SOCK_STREAM, 0);  // TCP
    if (server < 0) return false;
    const int ja = 1;
    // Nach einem Neustart des Programms ist der Port sonst noch ca. 1 Minute "belegt"
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &ja, sizeof ja);

    sockaddr_in adresse{};
    adresse.sin_family = AF_INET;
    adresse.sin_port = htons(port);
    // Nur 127.0.0.1: Befehle kommen nur vom Pi selbst (Python), nicht direkt aus dem Netz.
    // Das Handy redet immer ueber den Python-Webserver.
    adresse.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(server, reinterpret_cast<sockaddr*>(&adresse), sizeof adresse) < 0 || listen(server, 4) < 0) {
        close(server);
        server = -1;
        return false;
    }
    nichtBlockierend(server);
    return true;
}

std::string befehlHolen() {
    if (server < 0) return "";
    annehmen();
    // Rueckwaerts durchgehen, damit schliessen() (loescht aus dem vector) die Zaehlung nicht stoert
    for (std::size_t i = verbindungen.size(); i-- > 0;)
        if (!lesen(verbindungen[i])) schliessen(i);
    // Immer nur einen Befehl zurueckgeben: main.cpp bearbeitet pro Durchlauf genau einen.
    // Kommen mehrere auf einmal (z. B. "weiter" und "eingespannt"), folgt der naechste im naechsten Durchlauf.
    if (befehle.empty()) return "";
    std::string befehl = befehle.front();
    befehle.pop_front();
    return befehl;
}

void senden(const std::string& zeile) {
    const std::string text = zeile + "\n";
    for (std::size_t i = verbindungen.size(); i-- > 0;) {  // rueckwaerts, siehe befehlHolen()
        // MSG_NOSIGNAL: ist die Gegenseite weg, nur einen Fehler melden statt das Programm zu beenden (SIGPIPE)
        const ssize_t n = send(verbindungen[i].fd, text.data(), text.size(), MSG_NOSIGNAL);
        // EAGAIN = Sendepuffer gerade voll: diese Zeile faellt weg, die naechste kommt gleich (kein Problem
        // fuer Messwerte). Jeder andere Fehler: Verbindung ist kaputt.
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) schliessen(i);
    }
}

}  // namespace befehlsserver
