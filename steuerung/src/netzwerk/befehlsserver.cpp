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

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <deque>
#include <vector>

namespace befehlsserver {

namespace {  // nur in dieser Datei sichtbar

// Grenzen, damit eine fehlerhafte Gegenseite weder den Speicher fuellen noch ein "stopp" aufhalten kann
constexpr std::size_t MAX_ZEILE = 1000;        // so lang ist kein Befehl: laengere Zeilen werden verworfen
constexpr std::size_t MAX_BEFEHLE = 100;       // so viele Befehle duerfen warten (main.cpp holt etwa einen pro ms);
                                               // weitere werden verworfen, ausser stopp und nothalt
constexpr std::size_t MAX_LESEN = 64 * 1024;   // hoechstens so viele Bytes pro Verbindung und Aufruf lesen
constexpr std::size_t MAX_RAUS = 64 * 1024;    // so viel darf pro Verbindung aufs Senden warten, sonst trennen

// Eine offene Verbindung (normalerweise nur eine: der Python-Webserver)
struct Verbindung {
    int fd;                // Socket der Verbindung
    std::string puffer;    // angefangene Zeile: TCP liefert Bytes, nicht ganze Zeilen
    bool zuLang = false;   // die angefangene Zeile ist zu lang: alles bis zum naechsten "\n" verwerfen
    std::string raus;      // Zeilen, die noch nicht gesendet werden konnten (Sendepuffer des Systems voll)
};

int server = -1;                     // Socket, der auf neue Verbindungen wartet, -1 = nicht gestartet
std::vector<Verbindung> verbindungen;
std::deque<std::string> befehle;     // fertige Zeilen, die main.cpp noch nicht abgeholt hat
std::size_t verworfen = 0;           // Befehle, die keinen Platz mehr hatten (wird gemeldet)

void nichtBlockierend(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK); }

// stopp und nothalt duerfen nie wegfallen, auch wenn schon viele Befehle warten
bool mussAnkommen(const std::string& zeile) {
    std::string wort;
    for (const char ch : zeile) {
        if (std::isspace(static_cast<unsigned char>(ch))) {
            if (wort.empty()) continue;   // Leerzeichen vor dem ersten Wort
            break;
        }
        wort += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return wort == "stopp" || wort == "stop" || wort == "nothalt";
}

// Eine fertige Zeile hinten an die Warteschlange fuer main.cpp
void einreihen(const std::string& zeile) {
    if (befehle.size() < MAX_BEFEHLE || mussAnkommen(zeile)) befehle.push_back(zeile);
    else ++verworfen;
}

// Alle neuen Verbindungen annehmen, die gerade warten
void annehmen() {
    while (true) {
        const int fd = accept(server, nullptr, nullptr);
        if (fd < 0) return;  // keine (weitere) neue Verbindung
        nichtBlockierend(fd);
        verbindungen.push_back({fd, "", false, ""});
        std::puts("   Netz: verbunden");
    }
}

// Lesen, was gerade da ist (hoechstens MAX_LESEN, der Rest kommt beim naechsten Mal), und an jedem "\n" in eine
// fertige Zeile trennen. Rueckgabe false = die Gegenseite hat die Verbindung geschlossen.
bool lesen(Verbindung& v) {
    char daten[1024];
    for (std::size_t gelesen = 0; gelesen < MAX_LESEN;) {
        const ssize_t n = read(v.fd, daten, sizeof daten);
        if (n == 0) return false;                                   // geschlossen
        if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK;  // im Moment nichts mehr da: ok
        gelesen += static_cast<std::size_t>(n);
        for (ssize_t i = 0; i < n; ++i) {
            const char ch = daten[i];
            if (ch == '\n') {                       // Zeile fertig -> in die Warteschlange
                if (!v.zuLang) einreihen(v.puffer);
                v.puffer.clear();
                v.zuLang = false;
            } else if (ch == '\r' || v.zuLang) {    // '\r' weglassen (Windows-Zeilenende), ebenso den Rest einer
                continue;                           // zu langen Zeile
            } else if (v.puffer.size() < MAX_ZEILE) {
                v.puffer += ch;
            } else {
                std::puts("   Netz: Zeile zu lang – verworfen");
                v.puffer.clear();
                v.zuLang = true;
            }
        }
    }
    return true;
}

// Wartende Zeilen senden, so viel der Sendepuffer des Systems gerade nimmt. Rueckgabe false = Verbindung kaputt.
bool abschicken(Verbindung& v) {
    while (!v.raus.empty()) {
        // MSG_NOSIGNAL: ist die Gegenseite weg, nur einen Fehler melden statt das Programm zu beenden (SIGPIPE)
        const ssize_t n = send(v.fd, v.raus.data(), v.raus.size(), MSG_NOSIGNAL);
        if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK;  // Puffer voll: der Rest geht beim naechsten Mal
        v.raus.erase(0, static_cast<std::size_t>(n));
    }
    return true;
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
    // Rueckwaerts durchgehen, damit schliessen() (loescht aus dem vector) die Zaehlung nicht stoert.
    // Dabei auch weitersenden, was beim letzten senden() keinen Platz mehr hatte.
    for (std::size_t i = verbindungen.size(); i-- > 0;)
        if (!lesen(verbindungen[i]) || !abschicken(verbindungen[i])) schliessen(i);
    // Immer nur einen Befehl zurueckgeben: main.cpp bearbeitet pro Durchlauf genau einen.
    // Kommen mehrere auf einmal (z. B. "weiter" und "eingespannt"), folgt der naechste im naechsten Durchlauf.
    if (befehle.empty()) {
        if (verworfen > 0) {
            std::printf("   Netz: %zu Befehle verworfen (zu viele auf einmal)\n", verworfen);
            verworfen = 0;
        }
        return "";
    }
    std::string befehl = befehle.front();
    befehle.pop_front();
    return befehl;
}

void senden(const std::string& zeile) {
    for (std::size_t i = verbindungen.size(); i-- > 0;) {  // rueckwaerts, siehe befehlHolen()
        Verbindung& v = verbindungen[i];
        // Immer ganze Zeilen: Was der Sendepuffer gerade nicht nimmt, wartet in v.raus und geht als Erstes weiter
        // (sonst fiele die Zeile weg, oder eine halb gesendete klebte an der naechsten). Liest die Gegenseite gar
        // nicht mehr, wird sie getrennt; der Webserver verbindet sich von selbst neu.
        if (v.raus.size() + zeile.size() + 1 > MAX_RAUS) {
            std::puts("   Netz: Gegenseite liest nicht mehr");
            schliessen(i);
            continue;
        }
        v.raus += zeile;
        v.raus += '\n';
        if (!abschicken(v)) schliessen(i);
    }
}

}  // namespace befehlsserver
