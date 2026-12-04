"""Verbindung zum C++-Hauptprogramm (steuerung/) über TCP 127.0.0.1:7000.

Hin:     Textbefehle, eine Zeile pro Befehl, genau wie im Terminal: "set probe 50 10 2", "start", ...
         Dazu schickt server.py selbst "marker 0|1", "linien 0|1" und "optik <mm>" aus der Kamera.
Zurück:  JSON-Zeilen, z. B. {"zustand": "PRUEFUNG", "kraft": 12.3, "weg": 0.45}.
         Python schaut sie nicht an, sondern gibt sie unverändert an alle Handys weiter.
         Die Logik (was in welchem Zustand erlaubt ist) liegt also nur in C++.

Python und C++ dürfen in beliebiger Reihenfolge starten oder abstürzen: Python versucht es einfach
alle paar Sekunden wieder.
"""
import asyncio
import json

HOST = "127.0.0.1"   # C++ läuft auf demselben Pi
PORT = 7000          # muss zu BEFEHL_PORT in steuerung/src/einstellungen.hpp passen
NEU_VERSUCHEN_S = 2  # Wartezeit vor dem nächsten Verbindungsversuch
ZEILE_MAX = 1024 * 1024   # längste Zeile von C++ (Bytes); länger = Fehler, Verbindung neu aufbauen
SENDEN_MAX_S = 1     # so lange darf das Senden an ein Handy dauern, sonst gilt es als weg


class CppVerbindung:
    def __init__(self):
        self.schreiber = None    # Schreib-Ende der TCP-Verbindung, None = nicht verbunden
        self.handys = set()      # alle offenen /steuerung-WebSockets (mehrere Handys gehen gleichzeitig)
        self._aufgaben = set()   # laufende Hintergrund-Aufgaben (Verbindungen schliessen)
        # Letzte Zeilen mit "csv", "ergebnis" und "kennwerte". C++ schickt sie nur einmal; ein Handy, das genau
        # dann kurz getrennt war (oder sich später verbindet), bekommt sie beim Verbinden nachgeschickt.
        self.ergebnis_zeilen = {}

    def _merken(self, text):
        if text.startswith('{"zustand"'):   # Statuszeilen (viele pro Sekunde) nicht ansehen
            return
        try:
            daten = json.loads(text)
        except ValueError:
            return
        if "csv" in daten:                    # neuer Test: altes Ergebnis vergessen
            self.ergebnis_zeilen = {}
        for schluessel in ("csv", "ergebnis", "kennwerte"):
            if schluessel in daten:
                self.ergebnis_zeilen[schluessel] = text

    @property
    def verbunden(self):
        return self.schreiber is not None

    async def senden(self, befehl):
        """Schickt einen Befehl an C++. False = nicht verbunden, der Befehl ist verloren."""
        if self.schreiber is None:
            return False
        try:
            self.schreiber.write((befehl + "\n").encode())   # "\n" = Ende des Befehls
            await self.schreiber.drain()                       # warten, bis er wirklich weg ist
        except ConnectionError:
            return False         # C++ ist gerade weg; laufen() merkt das und verbindet neu
        return True

    async def an_handys(self, text):
        """Schickt einen Text an alle offenen /steuerung-WebSockets.

        Ein Handy, das nicht mehr liest (Netz weg, aber die Verbindung ist noch nicht zu), darf die anderen nicht
        aufhalten: Dauert das Senden länger als SENDEN_MAX_S, wird seine Verbindung geschlossen. Die Seite auf dem
        Handy verbindet sich dann von selbst neu."""
        for ws in list(self.handys):   # Kopie, weil discard() die Menge während der Schleife ändern kann
            try:
                await asyncio.wait_for(ws.send_str(text), SENDEN_MAX_S)
            except (ConnectionError, RuntimeError, asyncio.TimeoutError):
                self.handys.discard(ws)   # Handy ist weg (z. B. Seite geschlossen) oder hängt
                schliessen = asyncio.create_task(ws.close())   # im Hintergrund, die anderen warten nicht
                self._aufgaben.add(schliessen)                 # Referenz halten, sonst räumt Python sie weg
                schliessen.add_done_callback(self._aufgaben.discard)

    async def laufen(self):
        """Läuft die ganze Zeit im Hintergrund: verbinden, Zeilen von C++ an die Handys weitergeben,
        und nach einem Abbruch wieder von vorne."""
        while True:
            try:
                leser, schreiber = await asyncio.open_connection(HOST, PORT, limit=ZEILE_MAX)
            except OSError:                       # C++ läuft (noch) nicht
                await asyncio.sleep(NEU_VERSUCHEN_S)
                continue

            print("C++ verbunden")
            self.schreiber = schreiber
            try:
                while zeile := await leser.readline():   # wartet auf die nächste Zeile; leer = C++ hat geschlossen
                    # errors="replace": ein kaputtes Zeichen (z. B. ein halb gesendetes "–") darf die Weitergabe
                    # an die Handys nicht beenden
                    text = zeile.decode(errors="replace").strip()
                    self._merken(text)
                    await self.an_handys(text)
            except ConnectionError:
                pass                                      # C++ ist abgestürzt oder wurde beendet
            except Exception as fehler:                   # z. B. Zeile länger als ZEILE_MAX: neu verbinden
                print("C++: Verbindung wird neu aufgebaut nach", repr(fehler))
            finally:
                self.schreiber = None
                schreiber.close()

            print("C++ getrennt")
            await self.an_handys('{"zustand": "getrennt"}')   # Handy zeigt "Keine Verbindung zum Prüfstand"
            await asyncio.sleep(NEU_VERSUCHEN_S)
