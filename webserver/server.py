"""Webserver des Prüfstands: verbindet das Handy mit der Kamera-Auswertung und der Steuerung (C++).

  /            Handy-Seite (web/index.html)
  /ws          WebSocket Kamera:  Handy schickt Bilder, bekommt Rahmen und Linienabstand zurück
  /steuerung   WebSocket Knöpfe:  Befehle vom Handy an C++, Zustand und Messwerte zurück
  /csv?name=   Messdatei eines Tests herunterladen

Start (macht start.sh):  venv/bin/python webserver/server.py
Nur am Laptop testen:    venv/bin/python webserver/server.py --http   (ohne Zertifikat, Kamera geht dann nicht)

Die Fenster "Stream" und "Entzerrt" erscheinen nur, wenn ein Bildschirm da ist (am Pi-Desktop oder
über VNC, nicht über SSH). Sie sind nur zum Zuschauen, der Prüfstand braucht sie nicht.
"""
import argparse
import asyncio
import io
import json
import os
import pathlib
import ssl
import time
import zipfile

import cv2
from aiohttp import web

import kamera
from cpp_verbindung import CppVerbindung
from linienmessung import Linienmessung, probenfarbe

ORDNER = pathlib.Path(__file__).resolve().parent.parent   # Projektordner (eine Ebene über webserver/)
MESSUNGEN = ORDNER / "daten" / "messungen"                 # hier speichert C++ die CSV-Dateien

# Fenster nur öffnen, wenn es einen Bildschirm gibt (sonst stürzt OpenCV ab)
FENSTER = bool(os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"))

VORSCHAU_PRO_S = 3   # so oft bekommt das Handy ein Vorschaubild mit den gefundenen Linien
STATISTIK_ALLE_S = 10  # so oft eine Zeile mit Bildrate, Markern und Linienabstand ins Terminal
STEHT_AB_S = 0.5     # so lange immer genau dasselbe Bild = das Video auf dem Handy steht
KAMERA_WECHSEL_S = 2  # so lange ohne Bild, dann darf eine andere Verbindung die Kamera sein
HEARTBEAT_S = 10     # so oft ein Ping an jedes Handy; kommt keine Antwort, wird die Verbindung geschlossen
MAX_NACHRICHT = 16 * 1024 * 1024   # grösste Nachricht vom Handy (ein ganzes 4K-Bild kann über 4 MB haben)

cpp = CppVerbindung(MESSUNGEN)   # eine Verbindung zu C++ für alle Handys


class Kameraauswertung:
    """Was die Kamera-Auswertung sich merkt: einmal für den ganzen Prüfstand, nicht pro Verbindung.

    So überlebt das bestätigte Linienpaar, wenn die Verbindung des Handys kurz abbricht (WLAN, Bildschirm
    gesperrt): Die neue Verbindung verfolgt einfach weiter, ein laufender Test bricht nicht ab.
    Ausserdem misst immer nur eine Verbindung. Öffnet ein zweites Handy die Kamera-Ansicht, werden seine Bilder
    nicht ausgewertet, solange das erste Bilder schickt (sonst gingen Marker-, Linien- und Abstandswerte von zwei
    Kameras durcheinander an C++)."""

    def __init__(self):
        self.entzerrung = kamera.Entzerrung()
        self.messung = Linienmessung()
        self.aktiv = None    # WebSocket, dessen Bilder gerade ausgewertet werden
        self.zuletzt = 0.0   # time.monotonic() des letzten Bildes oder Befehls dieser Verbindung

    def frei_fuer(self, ws):
        """True, wenn ws die Kamera ist oder werden darf: keine Kamera, die bisherige ist getrennt oder hat seit
        KAMERA_WECHSEL_S nichts mehr geschickt. Ändert nichts."""
        return (self.aktiv is ws or self.aktiv is None or self.aktiv.closed
                or time.monotonic() - self.zuletzt >= KAMERA_WECHSEL_S)

    def uebernehmen(self, ws):
        """True, wenn ws die Kamera ist oder es jetzt wird (siehe frei_fuer)."""
        if not self.frei_fuer(ws):
            return False
        if self.aktiv is not ws:
            self.aktiv = ws
            self.entzerrung = kamera.Entzerrung()   # neue Verbindung: Glättung der Ecken neu beginnen
        self.zuletzt = time.monotonic()
        return True


auswertung = Kameraauswertung()


# ===================== Handy-Seite =====================

async def startseite(request):
    return web.FileResponse(ORDNER / "web" / "index.html")


# ===================== /ws: Kamerabilder =====================

async def kamera_ws(request):
    """Ein Handy schickt hier sein Kamerabild. Pro Bild kommen zwei Nachrichten:
      1. Text {"cropX", "cropY"}: wo der Ausschnitt im ganzen Video liegt
      2. Binär: der Ausschnitt als JPEG
    Ausserdem Befehle an die Linienerkennung: {"linien": "bestaetigen"} oder {"linien": "neu"}.

    Zurück ans Handy:
      - auf jedes Bild mit allen 4 Markern: {"x", "y", "b", "h", "abstand_mm", "linien", "bestaetigt"}
        (Rahmen für den nächsten Ausschnitt, gemessener Abstand, Status der Linienerkennung)
      - auf ein Bild ohne alle 4 Marker: {"marker": false}
      - auf {"linien": "bestaetigen"}: {"bestaetigung": true/false} (false = gerade kein Paar gefunden)
      - höchstens VORSCHAU_PRO_S mal pro Sekunde: Vorschaubild mit den gefundenen Linien (binär, JPEG)
      - {"steht": false/true} auf jedes Bild, das genau gleich ist wie das letzte (true: schon seit
        STEHT_AB_S, das Video auf dem Handy steht still)
      - {"andere_kamera": true}, solange ein anderes Gerät die Kamera ist (siehe Kameraauswertung)
    """
    ws = web.WebSocketResponse(heartbeat=HEARTBEAT_S, max_msg_size=MAX_NACHRICHT)
    await ws.prepare(request)
    print("Kamera: Handy verbunden")

    letzter_stand = None         # ins Terminal nur Änderungen schreiben, nicht jedes Bild

    def melden(stand):
        """Stand der Kamera ins Terminal schreiben, aber nur wenn er sich ändert."""
        nonlocal letzter_stand
        if stand != letzter_stand:
            print("Kamera:", stand)
            letzter_stand = stand

    try:
        await bilder_auswerten(ws, melden)
    except ConnectionError:
        pass   # Handy hat die Verbindung mitten in einer Antwort geschlossen (Seite zu, Netz weg): normal

    print("Kamera: Handy getrennt")
    if FENSTER:
        cv2.destroyAllWindows()
    return ws


def bild_auswerten(jpeg, crop_x, crop_y):
    """Ein Bild vom Handy lesen, Marker suchen, entzerren und den Linienabstand messen.

    Läuft in einem eigenen Thread (siehe bilder_auswerten). Rückgabe: (bild, ecken, ids, marker, entzerrt,
    abstand_mm). bild ist None bei einem kaputten JPEG, marker None, wenn nicht alle 4 Marker im Bild sind.
    """
    bild = kamera.bild_lesen(jpeg)
    if bild is None:
        return None, None, None, None, None, None
    ecken, ids, marker = kamera.marker_finden(bild)
    if marker is None:
        return bild, ecken, ids, None, None, None
    entzerrt = auswertung.entzerrung.entzerren(bild, marker, crop_x, crop_y)
    return bild, ecken, ids, marker, entzerrt, auswertung.messung.messen(entzerrt)


async def bilder_auswerten(ws, melden):
    """Schleife von kamera_ws(): jede Nachricht des Handys bearbeiten, bis die Verbindung zu ist."""
    messung = auswertung.messung
    crop_x = crop_y = 0          # Lage des aktuellen Ausschnitts im ganzen Video
    naechste_vorschau = 0.0      # Zeitpunkt, ab dem wieder ein Vorschaubild geschickt wird
    letztes_jpeg = None          # das zuletzt empfangene Bild, um ein stehendes Video zu erkennen
    gleich_seit = None           # seit wann es unverändert wieder kommt (time.monotonic())
    stat = {"bilder": 0, "kb": 0, "marker": 0, "abstaende": []}   # fuer die Statistik-Zeile
    naechste_statistik = time.monotonic() + STATISTIK_ALLE_S

    async for nachricht in ws:
        # ---------- Text: Lage des Ausschnitts oder Befehl ----------
        if nachricht.type == web.WSMsgType.TEXT:
            try:
                daten = json.loads(nachricht.data)
            except ValueError:
                daten = None
            if not isinstance(daten, dict):
                print("Kamera: unbekannte Nachricht übersprungen:", nachricht.data[:80])
                continue
            # Befehle an die Linienerkennung nur von der Verbindung, die gerade die Kamera ist: Ein zweites Handy,
            # das die Kamera-Ansicht öffnet ("neu"), darf das Linienpaar eines laufenden Tests nicht vergessen
            if daten.get("linien") in ("bestaetigen", "neu") and not auswertung.uebernehmen(ws):
                print("Kamera: Befehl eines zweiten Geräts übersprungen:", daten["linien"])
                if daten["linien"] == "bestaetigen":
                    await ws.send_json({"bestaetigung": False, "andere_kamera": True})
                continue
            if daten.get("linien") == "bestaetigen":
                ok = messung.bestaetigen()   # False, wenn gerade kein Paar gefunden ist
                print("Linienpaar bestätigt:", ok)
                await ws.send_json({"bestaetigung": ok})   # das Handy wartet auf diese Antwort
                # "linien 1" an C++ kommt mit dem nächsten Bild, sobald das Paar dort verfolgt wird
            elif daten.get("linien") == "neu":
                messung.neu()
                print("Linienpaar vergessen, suche neu")
                await cpp.senden("linien 0")
            elif "cropX" in daten and "cropY" in daten:
                try:   # gilt für das nächste Bild. Keine Zahl: beim alten Ausschnitt bleiben
                    crop_x, crop_y = int(daten["cropX"]), int(daten["cropY"])
                except (TypeError, ValueError, OverflowError):
                    print("Kamera: ungültiger Ausschnitt übersprungen:", daten)
            continue

        # ---------- Bild ----------
        if nachricht.type != web.WSMsgType.BINARY:
            continue

        # Ein anderes Gerät ist die Kamera: dieses Bild nicht auswerten
        if not auswertung.frei_fuer(ws):
            await ws.send_json({"andere_kamera": True})
            continue
        # Die Kamera wechseln nur mit einem lesbaren Bild: Sonst nähme ein Gerät, das Unsinn schickt, dem
        # richtigen Handy nach einer kurzen Pause (Bildschirm gesperrt, WLAN) die Kamera weg
        if auswertung.aktiv is not ws and await asyncio.to_thread(kamera.bild_lesen, nachricht.data) is None:
            print("Kamera: kaputtes Bild eines anderen Geräts übersprungen")
            continue
        auswertung.uebernehmen(ws)

        # Genau dasselbe Bild wie zuletzt? Eine laufende Kamera liefert wegen des Bildrauschens nie zweimal
        # dieselben Bytes: das Handy hat also kein neues Bild (Video angehalten oder Kamera unterbrochen).
        # Nicht messen, sonst sähe es so aus, als bewege sich die Probe nicht. C++ bekommt dann keinen
        # Abstand mehr und merkt nach 0.5 s selbst, dass die Kamera fehlt.
        # Auch auf ein doppeltes Bild antworten: Sonst nähme das Handy nach 1 s wieder das ganze Bild statt des
        # Ausschnitts (andere Bytes), und das alte Bild sähe aus wie ein neues.
        if nachricht.data == letztes_jpeg:
            gleich_seit = gleich_seit or time.monotonic()
            steht = time.monotonic() - gleich_seit >= STEHT_AB_S   # ein einzelnes doppeltes Bild ist normal
            if steht:
                melden("Bild steht still")
            await ws.send_json({"steht": steht})
            continue
        letztes_jpeg, gleich_seit = nachricht.data, None
        stat["bilder"] += 1
        stat["kb"] += len(nachricht.data) / 1000
        if time.monotonic() >= naechste_statistik:
            statistik_zeigen(stat)
            naechste_statistik = time.monotonic() + STATISTIK_ALLE_S

        # Eigener Thread: Bild lesen, Marker suchen, entzerren und messen dauert (am Pi deutlich länger als am
        # Laptop). So nimmt der Server in der Zwischenzeit weiter Befehle an, z. B. «Stopp».
        bild, ecken, ids, marker, entzerrt, abstand_mm = await asyncio.to_thread(
            bild_auswerten, nachricht.data, crop_x, crop_y)
        if bild is None:
            print("Kamera: kaputtes Bild übersprungen")
            continue

        stat["bild"] = bild
        # C++ lässt den Test nur starten, wenn alle 4 Marker im Bild sind. Bei jedem Bild senden,
        # weil C++ den Wert beim Wechsel in die Kamera-Ansicht zurücksetzt.
        await cpp.senden("marker 1" if marker else "marker 0")
        stat["marker"] += bool(marker)

        if not marker:
            # Das Handy soll es auch wissen: sonst zeigt es weiter den alten Stand
            await ws.send_json({"marker": False})
        else:
            stat["entzerrt"] = entzerrt
            if abstand_mm is not None:
                stat["abstaende"].append(abstand_mm)
            # C++ zieht beim Nullen den Startabstand ab, daraus wird der Weg der Probe. Nur das bestätigte und
            # gerade verfolgte Paar senden: Ein zweites Gerät (oder ein neu geladener Tab) findet sonst irgendein
            # Paar, und sein Abstand mischt sich in die Messung (Dehnung springt hin und her).
            if abstand_mm is not None and messung.bereit:
                await cpp.senden(f"optik {abstand_mm:.4f}")

            # C++ lässt den Test nur mit bestätigtem und gerade verfolgtem Linienpaar starten
            await cpp.senden("linien 1" if messung.bereit else "linien 0")

            await ws.send_json({**kamera.rahmen(marker, crop_x, crop_y),
                                "abstand_mm": abstand_mm,          # None = kein Linienpaar in diesem Bild
                                "linien": messung.status,
                                "art": messung.art,                # erkannte Probe: "schwarz auf weiss" / "weiss auf schwarz" / None
                                "bestaetigt": messung.bestaetigt})

            # Vorschau mit den gefundenen Linien, aber nicht bei jedem Bild (spart Zeit und Daten)
            if time.monotonic() >= naechste_vorschau:
                naechste_vorschau = time.monotonic() + 1 / VORSCHAU_PRO_S
                await ws.send_bytes(await asyncio.to_thread(messung.vorschau, entzerrt))
            if FENSTER:
                cv2.imshow("Entzerrt", messung.zeichnen(entzerrt))

        melden(f"Linien: {messung.status}" if marker else "Marker nicht alle im Bild")

        if FENSTER:
            cv2.aruco.drawDetectedMarkers(bild, ecken, ids)
            cv2.imshow("Stream", bild)
            cv2.waitKey(1)       # nötig, damit OpenCV die Fenster neu zeichnet


def statistik_zeigen(stat):
    """Eine Zeile: wie viele Bilder kamen, wie oft alle Marker und ein Linienabstand da waren, wie stark er rauscht."""
    n, a = stat["bilder"], stat["abstaende"]
    text = f"Kamera: {n / STATISTIK_ALLE_S:.1f} Bilder/s, {stat['kb'] / max(n, 1):.0f} kB/Bild, " \
           f"Marker {100 * stat['marker'] / max(n, 1):.0f} %, Linienabstand {100 * len(a) / max(n, 1):.0f} %"
    if len(a) >= 2:
        mittel = sum(a) / len(a)
        streuung = (sum((x - mittel) ** 2 for x in a) / (len(a) - 1)) ** 0.5
        text += f" ({mittel:.3f} mm, Rauschen {streuung * 1000:.1f} um)"
    print(text)
    # Letztes Bild zur Fehlersuche speichern (wird jedes Mal ueberschrieben)
    ordner = ORDNER / "daten" / "kamera"
    ordner.mkdir(parents=True, exist_ok=True)
    for name in ("bild", "entzerrt"):
        if stat.get(name) is not None:
            cv2.imwrite(str(ordner / f"letztes_{name}.jpg"), stat.pop(name))
    stat.update(bilder=0, kb=0, marker=0, abstaende=[])


# ===================== /steuerung: Knöpfe =====================

async def steuerung_ws(request):
    """Jede Textnachricht vom Handy ist ein Befehl für C++ (z. B. "start").
    Die Antworten von C++ verteilt cpp.laufen() an alle Handys."""
    ws = web.WebSocketResponse(heartbeat=HEARTBEAT_S)
    await ws.prepare(request)
    cpp.handys.add(ws)
    print("Steuerung: Handy verbunden")
    if not cpp.verbunden:
        await ws.send_str('{"zustand": "getrennt"}')   # sonst wüsste das Handy es erst nach dem nächsten Abbruch
    for zeile in list(cpp.ergebnis_zeilen.values()):    # Ergebnis des letzten Tests (war das Handy dabei getrennt?)
        await ws.send_str(zeile)
    try:
        async for nachricht in ws:
            if nachricht.type == web.WSMsgType.TEXT:
                print("Befehl:", nachricht.data)
                teile = nachricht.data.split()
                if teile[:2] == ["set", "farbe"]:     # die Linienerkennung braucht die Farbe der Probe auch
                    probenfarbe(teile[2] if len(teile) > 2 else "")
                if not await cpp.senden(nachricht.data):
                    print("C++ nicht verbunden, Befehl verworfen")
    finally:
        cpp.handys.discard(ws)
        print("Steuerung: Handy getrennt")
    return ws


# ===================== /csv: Messdatei =====================

async def csv_herunterladen(request):
    """/csv?name=<Test>: CSV-Datei des Tests aufs Handy."""
    # Den Dateinamen genau so bilden wie C++ beim Speichern (setBefehl in steuerung/src/eingabe/befehle.cpp):
    # jedes Byte ausser a-z, A-Z, 0-9 und "-" wird zu "_". Das verhindert auch Pfade wie "../".
    name = "".join(chr(b) if chr(b).isascii() and (chr(b).isalnum() or chr(b) == "-") else "_"
                   for b in request.query.get("name", "").encode())
    datei = MESSUNGEN / (name + ".csv")
    if not name or not datei.is_file():
        raise web.HTTPNotFound(text="Keine Messdatei für diesen Test gefunden")
    # "attachment": der Browser speichert die Datei, statt sie anzuzeigen
    return web.FileResponse(datei, headers={"Content-Disposition": f'attachment; filename="{name}.csv"'})


def _zip_bauen(name, datei):
    """ZIP mit der CSV und dem Diagramm-PDF eines Tests (im Speicher, als Bytes)."""
    import diagramme
    puffer = io.BytesIO()
    with zipfile.ZipFile(puffer, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(datei, f"{name}.csv")
        z.writestr(f"{name}_diagramme.pdf", diagramme.pdf(datei))
    return puffer.getvalue()


async def zip_herunterladen(request):
    """/zip?name=<Test>: CSV und Diagramme zusammen als eine ZIP-Datei aufs Handy."""
    name = "".join(chr(b) if chr(b).isascii() and (chr(b).isalnum() or chr(b) == "-") else "_"
                   for b in request.query.get("name", "").encode())
    datei = MESSUNGEN / (name + ".csv")
    if not name or not datei.is_file():
        raise web.HTTPNotFound(text="Keine Messdatei für diesen Test gefunden")
    inhalt = await asyncio.to_thread(_zip_bauen, name, datei)
    return web.Response(body=inhalt, content_type="application/zip",
                        headers={"Content-Disposition": f'attachment; filename="{name}.zip"'})


async def diagramme_herunterladen(request):
    """/diagramme?name=<Test>: PDF mit den Diagrammen, jedes Mal frisch aus der CSV gezeichnet."""
    name = "".join(chr(b) if chr(b).isascii() and (chr(b).isalnum() or chr(b) == "-") else "_"
                   for b in request.query.get("name", "").encode())
    datei = MESSUNGEN / (name + ".csv")
    if not name or not datei.is_file():
        raise web.HTTPNotFound(text="Keine Messdatei für diesen Test gefunden")
    import diagramme   # erst hier: matplotlib laden dauert ein paar Sekunden
    inhalt = await asyncio.to_thread(diagramme.pdf, datei)
    # "inline": Safari zeigt das PDF gleich an (von dort aus teilen/sichern)
    return web.Response(body=inhalt, content_type="application/pdf",
                        headers={"Content-Disposition": f'inline; filename="{name}_diagramme.pdf"'})


# ===================== Start =====================

async def beim_start(app):
    """Verbindung zu C++ im Hintergrund starten. Die Aufgabe in app merken, sonst kann Python sie wegräumen."""
    app["cpp"] = asyncio.create_task(cpp.laufen())
    # diagramme (matplotlib) schon jetzt im Hintergrund laden: Am Testende rechnet es den E-Modul fürs Handy,
    # und das erste Laden dauert auf dem Pi ein paar Sekunden
    app["diagramme"] = asyncio.create_task(asyncio.to_thread(__import__, "diagramme"))


def main():
    argumente = argparse.ArgumentParser(description="Webserver des Prüfstands")
    argumente.add_argument("--port", type=int, default=8443)
    argumente.add_argument("--http", action="store_true", help="ohne HTTPS (nur zum Testen, Kamera geht nicht)")
    args = argumente.parse_args()

    app = web.Application()
    app.router.add_get("/", startseite)
    app.router.add_get("/ws", kamera_ws)
    app.router.add_get("/steuerung", steuerung_ws)
    app.router.add_get("/csv", csv_herunterladen)
    app.router.add_get("/diagramme", diagramme_herunterladen)
    app.router.add_get("/zip", zip_herunterladen)
    app.on_startup.append(beim_start)

    ssl_kontext = None
    if not args.http:
        # Safari gibt die Kamera nur über HTTPS frei. Das Zertifikat erzeugt start.sh beim ersten Start.
        ssl_kontext = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH)
        ssl_kontext.load_cert_chain(ORDNER / "cert.pem", ORDNER / "key.pem")
    if not FENSTER:
        print("Kein Bildschirm: Server läuft ohne Fenster")
    web.run_app(app, host="0.0.0.0", port=args.port, ssl_context=ssl_kontext)   # 0.0.0.0 = vom Handy erreichbar


if __name__ == "__main__":
    main()
