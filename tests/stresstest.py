"""Stresstest des ganzen Systems (Webserver + Steuerung), Ende-zu-Ende ueber die Handy-Schnittstellen.

Vorher starten:  SIM=1 ./start.sh   (Simulation mit SIM_DEHNUNG=1, sonst bricht keine Probe)
Aufruf:          venv/bin/python tests/stresstest.py [Anzahl Tests] [Sekunden fuer den langen Test]

Spielt ein Handy (Kamera mit der Testvorlage, Knoepfe) und fuehrt viele Tests hintereinander aus:
bis zum Bruch, mit Stopp, mit Not-Halt, mit Kamera-Ausfall. Gleichzeitig laufen Stoerer:
  - weitere Handys verbinden und trennen sich dauernd (/steuerung)
  - eine zweite "Kamera" schickt kaputte Bilder, Zufallsbytes, riesige Nachrichten und falsches JSON (/ws)
  - Downloads von CSV, PDF und ZIP laufen dauernd parallel
Alle 5 s: Speicher (RSS) und CPU von Webserver und Steuerung, Temperatur des Pi.
"""
import asyncio
import json
import os
import pathlib
import random
import ssl
import subprocess
import sys
import time

import aiohttp
import cv2
import numpy as np

ORDNER = pathlib.Path(__file__).resolve().parent.parent
URL = "https://127.0.0.1:8443"
N_TESTS = int(sys.argv[1]) if len(sys.argv) > 1 else 40
LANG_S = float(sys.argv[2]) if len(sys.argv) > 2 else 60
SSL = ssl.create_default_context()
SSL.check_hostname, SSL.verify_mode = False, ssl.CERT_NONE

fehler = []          # gefundene Probleme
statistik = {"tests": 0, "ergebnisse": {}, "downloads": 0, "download_fehler": 0, "stoerer_verbindungen": 0}


def problem(text):
    print("!! PROBLEM:", text, flush=True)
    fehler.append(text)


def bilder_vorbereiten():
    """10 leicht verrauschte JPEGs der Testvorlage, schraeg wie vom Handy (nie zweimal dieselben Bytes)."""
    vorlage = cv2.imread(str(ORDNER / "tests" / "testvorlage.png"))
    h, w = vorlage.shape[:2]
    quelle = np.float32([[0, 0], [w, 0], [w, h], [0, h]])
    ziel = np.float32([[300, 200], [1500, 260], [1460, 1000], [260, 960]])
    foto = cv2.warpPerspective(vorlage, cv2.getPerspectiveTransform(quelle, ziel), (1920, 1080), borderValue=(80, 80, 80))
    zufall = np.random.default_rng(1)
    bilder = []
    for _ in range(10):
        verrauscht = np.clip(foto + zufall.normal(0, 3, foto.shape), 0, 255).astype(np.uint8)
        bilder.append(cv2.imencode(".jpg", verrauscht, [cv2.IMWRITE_JPEG_QUALITY, 90])[1].tobytes())
    return bilder


class Handy:
    def __init__(self, sitzung, bilder):
        self.s, self.bilder = sitzung, bilder
        self.zustand, self.status, self.meldungen, self.csv = None, {}, [], None
        self.linien, self.bestaetigt = None, None
        self.kamera_an = True

    async def verbinden(self):
        self.ctl = await self.s.ws_connect(URL + "/steuerung", ssl=SSL)
        self.cam = await self.s.ws_connect(URL + "/ws", ssl=SSL, max_msg_size=0)
        asyncio.create_task(self._ctl_lesen())
        asyncio.create_task(self._cam_lesen())
        asyncio.create_task(self._cam_senden())

    async def _ctl_lesen(self):
        async for m in self.ctl:
            d = json.loads(m.data)
            if "zustand" in d:
                self.zustand, self.status = d["zustand"], d
            if "csv" in d:
                self.csv = d["csv"]
            for art in ("hinweis", "ereignis", "ergebnis"):
                if d.get(art):
                    self.meldungen.append((art, d[art]))

    async def _cam_lesen(self):
        async for m in self.cam:
            if m.type == aiohttp.WSMsgType.TEXT:
                d = json.loads(m.data)
                if "bestaetigung" in d:
                    self.bestaetigt = d["bestaetigung"]
                if "linien" in d:
                    self.linien = d["linien"]

    async def _cam_senden(self):
        i = 0
        while True:
            if self.kamera_an:
                await self.cam.send_str(json.dumps({"cropX": 0, "cropY": 0}))
                await self.cam.send_bytes(self.bilder[i % len(self.bilder)])
                i += 1
            await asyncio.sleep(1 / 15)

    async def befehl(self, *texte):
        for t in texte:
            await self.ctl.send_str(t)
        await asyncio.sleep(0.05)

    async def warten(self, pruefung, max_s):
        ende = time.time() + max_s
        while not pruefung() and time.time() < ende:
            await asyncio.sleep(0.05)
        return pruefung()

    async def test(self, nr, art, v=60, frequenz=10, max_s=30):
        """Ein ganzer Test wie am Handy. art: bruch | stopp | nothalt | kamera"""
        await self.befehl("quittieren")
        await asyncio.sleep(1.2)   # Simulation: Probe ausspannen (Motor > 1 s still)
        self.meldungen.clear()
        if art == "kamera":
            v = 5   # langsam genug, dass die Probe nicht vor dem Kamera-Abbruch (3 s) bricht
        await self.befehl(f"set name stress_{nr:03d}_{art}", "set probe 75 4 2", "set material PLA", "set maxdehnung 20",
                          f"set geschwindigkeit {v}", "set egeschwindigkeit 0", "set vorkraft 1",
                          f"set messfrequenz {frequenz}", "weiter", "oben")
        await asyncio.sleep(1.3)   # Kraft nullen (oben eingespannt): Mittel aus 10 Kraftwerten
        await self.befehl("eingespannt")
        if not await self.warten(lambda: self.zustand == "KAMERA", 5):
            return problem(f"Test {nr}: nicht in KAMERA ({self.zustand}, {self.meldungen[-3:]})")
        await self.cam.send_str(json.dumps({"linien": "neu"}))
        await asyncio.sleep(0.5)     # Antworten auf Bilder von vor "neu" abwarten
        self.linien = None
        if not await self.warten(lambda: self.linien == "gefunden", 10):
            return problem(f"Test {nr}: Linienpaar nicht gefunden (Status {self.linien})")
        for versuch in range(5):      # wie am Handy: abgelehnt -> noch einmal druecken
            self.bestaetigt = None
            await self.cam.send_str(json.dumps({"linien": "bestaetigen"}))
            await self.warten(lambda: self.bestaetigt is not None, 5)
            if self.bestaetigt:
                break
            statistik["bestaetigen_wiederholt"] = statistik.get("bestaetigen_wiederholt", 0) + 1
            await asyncio.sleep(0.3)
        else:
            return problem(f"Test {nr}: Bestaetigen 5 x abgelehnt (Status {self.linien})")
        await self.befehl("bestaetigen")
        await self.warten(lambda: self.linien == "verfolgt", 3)
        await asyncio.sleep(0.3)
        await self.befehl("start")
        if not await self.warten(lambda: self.zustand == "PRUEFUNG", 5):
            return problem(f"Test {nr}: startet nicht ({self.zustand}, {self.meldungen[-3:]})")
        t0 = time.time()
        if art in ("stopp", "nothalt", "kamera"):
            await asyncio.sleep(random.uniform(0.3, 1.5))
            if art == "stopp":
                await self.befehl("stopp")
            elif art == "nothalt":
                await self.befehl("nothalt")
            else:
                self.kamera_an = False
        ziel = ("FEHLER",) if art == "nothalt" else ("ENDE",)
        ok = await self.warten(lambda: self.zustand in ziel, max_s)
        await self.warten(lambda: any(a == "ergebnis" for a, _ in self.meldungen), 2)   # kommt kurz nach dem Zustand
        self.kamera_an = True
        ergebnis = next((t for a, t in reversed(self.meldungen) if a == "ergebnis"), "")
        grund = ergebnis.split(" · ")[0]
        statistik["ergebnisse"][f"{art}: {grund}"] = statistik["ergebnisse"].get(f"{art}: {grund}", 0) + 1
        statistik["tests"] += 1
        erwartet = {"bruch": "Bruch erkannt", "stopp": "Abgebrochen", "nothalt": "Fehler: Not-Halt",
                    "kamera": "Abgebrochen: Kamera liefert keinen Linienabstand"}[art]
        if not ok or not grund.startswith(erwartet):
            problem(f"Test {nr} ({art}): Zustand {self.zustand}, Ergebnis '{ergebnis}' nach {time.time() - t0:.1f} s")
        # CSV, PDF und ZIP dieses Tests holen und pruefen
        if self.csv:
            for e in ("csv", "diagramme", "zip"):
                async with self.s.get(f"{URL}/{e}?name={self.csv}", ssl=SSL) as r:
                    inhalt = await r.read()
                    # Die CSV hat seit dem neuen Format (03.12.2026) nur Kopf + Messzeilen: ohne Punkte ~50 B
                    if r.status != 200 or len(inhalt) < (30 if e == "csv" else 500):
                        problem(f"Test {nr}: /{e} -> {r.status}, {len(inhalt)} B")
            pfad = ORDNER / "daten" / "messungen" / f"{self.csv}.csv"
            text = pfad.read_text(encoding="utf-8-sig") if pfad.exists() else ""
            # Neues Format: Kopf "L;B;T;Name", Werte, zwei Leerzeilen, dann "Nr;Zeit ms;Weg mm;Kraft N" je Punkt.
            # Ein Bruch hat Messpunkte; Stopp, Not-Halt und Kamera-Ausfall kommen oft schon im Vorlauf (nur Kopf).
            zeilen = text.splitlines()
            punkte = [z for z in zeilen[4:] if z.count(";") == 3 and z.split(";")[0].isdigit()]
            if not text.startswith("L;B;T;Name") or len(zeilen) < 4 or (art == "bruch" and not punkte):
                problem(f"Test {nr}: CSV unvollstaendig ({pfad.name}, {len(punkte)} Punkte)")
        return time.time() - t0


async def stoerer_handys(s):
    """Handys verbinden sich, lesen kurz mit und trennen sich wieder, auch mitten im Test."""
    while True:
        try:
            ws = await s.ws_connect(URL + "/steuerung", ssl=SSL)
            statistik["stoerer_verbindungen"] += 1
            await asyncio.sleep(random.uniform(0.05, 1.0))
            await ws.close()
        except Exception as e:
            problem(f"Stoerer-Handy: {e!r}")
            await asyncio.sleep(1)


async def stoerer_kamera(s):
    """Zweite Kamera mit Unsinn: kaputte JPEGs, Zufallsbytes, 8 MB Nachricht, falsches JSON, Abbruch."""
    while True:
        try:
            ws = await s.ws_connect(URL + "/ws", ssl=SSL)
            for _ in range(random.randint(5, 40)):
                art = random.choice(["zufall", "jpeg_kaputt", "gross", "json", "json_falsch", "leer"])
                if art == "zufall":
                    await ws.send_bytes(os.urandom(random.randint(10, 200_000)))
                elif art == "jpeg_kaputt":
                    await ws.send_bytes(b"\xff\xd8\xff\xe0" + os.urandom(5000))
                elif art == "gross":
                    await ws.send_bytes(os.urandom(8_000_000))
                elif art == "json":
                    await ws.send_str(json.dumps({"cropX": "abc", "cropY": None}))
                elif art == "json_falsch":
                    await ws.send_str("{kein json")
                else:
                    await ws.send_bytes(b"")
                await asyncio.sleep(random.uniform(0.01, 0.2))
            await ws.close()
            statistik["stoerer_verbindungen"] += 1
        except (aiohttp.ClientConnectionResetError, ConnectionResetError, ConnectionError):
            statistik["kamera_getrennt"] = statistik.get("kamera_getrennt", 0) + 1   # z. B. nach 8 MB: erwartet
        except Exception as e:
            problem(f"Stoerer-Kamera: {e!r}")
            await asyncio.sleep(1)


async def stoerer_downloads(s, name):
    while True:
        e = random.choice(["csv", "diagramme", "zip", "zip", "csv?name=../../etc/passwd&x", "csv?name="])
        url = f"{URL}/{e}" if "?" in e else f"{URL}/{e}?name={name}"
        try:
            async with s.get(url, ssl=SSL) as r:
                await r.read()
                statistik["downloads"] += 1
                if r.status >= 500:
                    statistik["download_fehler"] += 1
                    problem(f"Download {url} -> {r.status}")
        except Exception as ex:
            statistik["download_fehler"] += 1
            problem(f"Download {url}: {ex!r}")


def prozesse():
    werte = {}
    for name, muster in (("webserver", "webserver/server.py"), ("steuerung", "build/pruefstand_sim")):
        pid = subprocess.run(["pgrep", "-f", muster], capture_output=True, text=True).stdout.split()
        if not pid:
            werte[name] = None
            continue
        aus = subprocess.run(["ps", "-o", "rss=,pcpu=", "-p", pid[0]], capture_output=True, text=True).stdout.split()
        werte[name] = (int(pid[0]), int(aus[0]) // 1024, float(aus[1])) if aus else None
    try:   # nur auf dem Pi (bzw. Linux mit Temperatursensor), am Laptop oder in einer VM oft nicht vorhanden
        temp = int(pathlib.Path("/sys/class/thermal/thermal_zone0/temp").read_text()) / 1000
    except (OSError, ValueError):
        temp = float("nan")
    return werte, temp


async def beobachten(verlauf):
    start = prozesse()[0]
    while True:
        werte, temp = prozesse()
        verlauf.append((time.time(), werte, temp))
        zeile = "  ".join(f"{n}: {w[1]} MB, {w[2]:.0f} % CPU" if w else f"{n}: WEG" for n, w in werte.items())
        print(f"[{time.strftime('%H:%M:%S')}] {zeile}, {temp:.1f} °C, Tests {statistik['tests']}, "
              f"Downloads {statistik['downloads']}, Stoerer {statistik['stoerer_verbindungen']}", flush=True)
        for n, w in werte.items():
            if not w:
                problem(f"Prozess {n} ist weg (abgestuerzt?)")
            elif start.get(n) and w[0] != start[n][0]:
                problem(f"Prozess {n} wurde neu gestartet (PID {start[n][0]} -> {w[0]})")
        await asyncio.sleep(5)


async def main():
    bilder = bilder_vorbereiten()
    verlauf = []
    async with aiohttp.ClientSession() as s:
        handy = Handy(s, bilder)
        await handy.verbinden()
        await handy.warten(lambda: handy.zustand is not None, 5)
        aufgaben = [asyncio.create_task(beobachten(verlauf))]

        # 1. Warmlauf: ein Test ohne Stoerer (liefert auch die Datei fuer die Download-Stoerer)
        print("== 1. Ein Test ohne Stoerer", flush=True)
        await handy.test(0, "bruch")
        name = handy.csv

        # 2. Viele Tests mit allen Stoerern
        print(f"== 2. {N_TESTS} Tests mit Stoerern", flush=True)
        aufgaben += [asyncio.create_task(stoerer_handys(s)) for _ in range(4)]
        aufgaben += [asyncio.create_task(stoerer_kamera(s)) for _ in range(2)]
        aufgaben += [asyncio.create_task(stoerer_downloads(s, name)) for _ in range(3)]
        arten = ["bruch", "bruch", "stopp", "nothalt", "kamera"]
        t0 = time.time()
        for nr in range(1, N_TESTS + 1):
            await handy.test(nr, arten[nr % len(arten)])
        dauer_viele = time.time() - t0

        # 3. Langer Test: langsam, 50 Messungen/s, viele Punkte
        print(f"== 3. Langer Test (~{LANG_S:.0f} s, 50 Hz)", flush=True)
        v = 1.8 * 60 / LANG_S          # so schnell, dass die Probe nach LANG_S Sekunden bricht
        await handy.test(999, "bruch", v=v, frequenz=50, max_s=LANG_S * 2 + 30)
        pfad = ORDNER / "daten" / "messungen" / f"{handy.csv}.csv"
        punkte = 0 if not pfad.exists() else sum(1 for z in pfad.read_text(encoding="utf-8-sig").splitlines() if z[:1].isdigit())
        t = time.time()
        async with s.get(f"{URL}/zip?name={handy.csv}", ssl=SSL) as r:
            groesse = len(await r.read())
        print(f"   langer Test: {punkte} Messpunkte, ZIP {groesse // 1024} kB in {time.time() - t:.1f} s", flush=True)

        for a in aufgaben:
            a.cancel()

    # Auswertung
    erste, letzte = verlauf[0], verlauf[-1]
    print("\n========== ERGEBNIS ==========")
    print(f"Tests: {statistik['tests']} ({dauer_viele:.0f} s fuer {N_TESTS} Tests mit Stoerern)")
    for k, n in sorted(statistik["ergebnisse"].items()):
        print(f"   {n:3d} x {k}")
    print(f"Bestaetigen wiederholt: {statistik.get('bestaetigen_wiederholt', 0)}, "
          f"Stoerer-Kamera vom Server getrennt: {statistik.get('kamera_getrennt', 0)}")
    print(f"Downloads parallel: {statistik['downloads']} (Fehler {statistik['download_fehler']}), "
          f"Stoerer-Verbindungen: {statistik['stoerer_verbindungen']}")
    for n in ("webserver", "steuerung"):
        rss = [w[n][1] for _, w, _ in verlauf if w.get(n)]
        cpu = [w[n][2] for _, w, _ in verlauf if w.get(n)]
        if rss:
            print(f"{n}: Speicher {rss[0]} -> {rss[-1]} MB (max {max(rss)}), CPU max {max(cpu):.0f} %")
    temps = [t for _, _, t in verlauf]
    print(f"Temperatur: {min(temps):.1f} ... {max(temps):.1f} °C, Laufzeit {letzte[0] - erste[0]:.0f} s")
    print(f"Probleme: {len(fehler)}")
    for f in dict.fromkeys(fehler):
        print("   -", f)


if __name__ == "__main__":
    asyncio.run(main())
