"""Automatische Pruefung der Steuerung wie bei einer Zugpruefmaschine (ohne Pi, ohne Handy).

Startet steuerung/build/pruefstand_sim (simulierte Probe, Motor, Waegezelle, Endschalter) und spielt
selbst den Webserver: schickt die Befehle des Handys und, wie die Kamera, "marker", "linien" und
"optik <mm>". Der Linienabstand wird aus derselben Probe berechnet wie in
steuerung/simulation/gpio_simulation.cpp (Werte unten gleich halten!), mit Messrauschen.

Prueft mehrere Ablaeufe und vergleicht die Kennwerte mit den exakten Werten der simulierten Probe.

Vorher bauen:  cmake -S steuerung -B steuerung/build && cmake --build steuerung/build
Aufruf:        python3 tests/pruefablauf.py              (Kamera-Rauschen 5 um)
               python3 tests/pruefablauf.py 1            (Kamera-Rauschen 1 um)
"""
import asyncio
import json
import math
import os
import pathlib
import random
import re
import subprocess
import sys
import time

ORDNER = pathlib.Path(__file__).resolve().parent.parent
PROGRAMM = ORDNER / "steuerung" / "build" / "pruefstand_sim"

# ---- Simulierte Probe: gleich wie in gpio_simulation.cpp ----
FREIE_LAENGE_MM = 50
QUERSCHNITT_MM2 = 8
SPIEL_MM = 0.3
# Material: E-Modul, Knie, Steigung nach dem Knie (MPa), Bruchdehnung. Welches gilt, waehlt "set material".
PLA = {"e": 3000, "knie": 50, "h": 0, "bruch": 0.03}
TPU = {"e": 40, "knie": 8, "h": 5, "bruch": 8.0}
BRUCH_DEHNUNG = PLA["bruch"]

# ---- Kamera ----
L0_MM = 20.0          # Abstand der zwei Linien auf der Probe
# Rauschen des Linienabstands pro Bild. tests/optik_aufloesung.py misst im Idealbild 0.5 um, eine echte
# Handykamera rauscht mehr (Marker-Ecken zittern, Licht). 5 um ist eine vorsichtige Annahme.
OPTIK_RAUSCHEN_MM = (float(sys.argv[1]) if len(sys.argv) > 1 else 5) / 1000
BILDER_PRO_S = 15


def spannung(eps, m=PLA):
    return m["knie"] * math.tanh((m["e"] - m["h"]) * eps / m["knie"]) + m["h"] * eps


def erwartete_kennwerte(m=PLA):
    """Exakte Kennwerte der simulierten Probe (so wie C++ sie aus perfekten Daten rechnen muesste).
    Den E-Modul rechnet nicht mehr C++, sondern Python aus der CSV (datenverarbeitung/datenverarbeitung.py)."""
    return {"rm_mpa": spannung(m["bruch"], m), "bruchdehnung_prozent": m["bruch"] * 100,
            "fmax_n": spannung(m["bruch"], m) * QUERSCHNITT_MM2}


def messpunkte(text):
    """Messpunkte aus der CSV von C++: [(Nr, Zeit ms, Weg mm, Kraft N)]. Die ersten 4 Zeilen sind der Kopf
    (L;B;T;Name, die Werte dazu, zwei Leerzeilen)."""
    return [[float(w) for w in z.split(";")] for z in text.splitlines()[4:] if z]


class Steuerung:
    """TCP-Verbindung zu C++, wie webserver/cpp_verbindung.py."""

    def __init__(self):
        self.zustand = None
        self.meldungen = []
        self.kennwerte = None
        self.csv = None
        self.status = {}

    async def verbinden(self):
        for _ in range(50):
            try:
                self.leser, self.schreiber = await asyncio.open_connection("127.0.0.1", 7000)
                break
            except OSError:
                await asyncio.sleep(0.1)
        asyncio.create_task(self._lesen())

    async def _lesen(self):
        while zeile := await self.leser.readline():
            d = json.loads(zeile)
            if "zustand" in d:
                self.zustand = d["zustand"]
                self.status = d
            if "kennwerte" in d:
                self.kennwerte = d["kennwerte"]
            if "csv" in d:
                self.csv = d["csv"]
            for art in ("hinweis", "ereignis", "ergebnis"):
                if d.get(art):
                    self.meldungen.append((art, d[art]))

    async def senden(self, *befehle):
        for b in befehle:
            self.schreiber.write((b + "\n").encode())
        await self.schreiber.drain()
        await asyncio.sleep(0.05)

    async def warten(self, *zustaende, max_s=10):
        ende = time.time() + max_s
        while self.zustand not in zustaende and time.time() < ende:
            await asyncio.sleep(0.02)
        return self.zustand in zustaende


class Kamera:
    """Schickt wie server.py "marker 1", "linien 1" und den Linienabstand der simulierten Probe."""

    def __init__(self, steuerung):
        self.st = steuerung
        self.an = True
        self.material = PLA            # wie "set material" (gpio_simulation.cpp waehlt danach)
        self.start = None              # Zeitpunkt, ab dem der Motor zieht
        self.geschwindigkeiten = []    # [(ab Zeit, mm/min)]

    def weg_schlitten(self):
        if self.start is None:
            return 0.0
        t, weg = time.time(), 0.0
        for i, (ab, v) in enumerate(self.geschwindigkeiten):
            bis = self.geschwindigkeiten[i + 1][0] if i + 1 < len(self.geschwindigkeiten) else t
            weg += max(0.0, min(bis, t) - ab) * v / 60
        return weg

    async def laufen(self):
        while True:
            if self.an:
                eps = min(max(0.0, self.weg_schlitten() - SPIEL_MM) / FREIE_LAENGE_MM, self.material["bruch"])
                abstand = L0_MM * (1 + eps) + random.gauss(0, OPTIK_RAUSCHEN_MM)
                await self.st.senden("marker 1", "linien 1", f"optik {abstand:.4f}")
            await asyncio.sleep(1 / BILDER_PRO_S)


ERGEBNISSE = []


def pruefe(name, ok, info=""):
    ERGEBNISSE.append((name, ok))
    print(f"  [{'OK ' if ok else 'FEHLER'}] {name}" + (f"  ({info})" if info else ""), flush=True)


async def test_vorbereiten(st, kamera, name, v=20, v_e=0, vorkraft=1, maxdehnung=10, maxkraft=0, material="PLA",
                          fahrweg=0):
    await st.senden("quittieren")
    await asyncio.sleep(1.3)                       # Simulation: Probe ausspannen (Motor > 1 s still)
    kamera.material = TPU if material == "TPU" else PLA
    await st.senden(f"set name {name}", "set probe 75 4 2", f"set material {material}", f"set maxdehnung {maxdehnung}",
                    f"set maxkraft {maxkraft}", f"set geschwindigkeit {v}", f"set egeschwindigkeit {v_e}",
                    f"set vorkraft {vorkraft}", *([f"set fahrweg {fahrweg}"] if fahrweg else []), "weiter", "oben")
    await asyncio.sleep(1.3)                       # Kraft nullen: Mittel aus 10 Kraftwerten (1 s)
    await st.senden("eingespannt", "bestaetigen")
    kamera.start, kamera.an = None, True
    await asyncio.sleep(0.5)
    st.meldungen.clear()
    st.kennwerte = None


async def test_starten(st, kamera, v, v_e):
    await st.senden("start")
    ok = await st.warten("PRUEFUNG", max_s=3)
    kamera.start = time.time()
    kamera.geschwindigkeiten = [(kamera.start, v_e or v)]
    return ok


async def main():
    erwartet = erwartete_kennwerte()
    print(f"Kamera-Rauschen {OPTIK_RAUSCHEN_MM * 1000:.1f} um")
    print("Erwartete Kennwerte der simulierten Probe:",
          ", ".join(f"{k} {w:.2f}" for k, w in erwartet.items()), flush=True)

    for alt in (ORDNER / "daten" / "messungen").glob("ablauf_*.csv"):
        alt.unlink()
    prozess = subprocess.Popen([str(PROGRAMM)], cwd=ORDNER, stdin=subprocess.DEVNULL,
                               stdout=open(ORDNER / "tests" / "pruefstand_sim.log", "w"), stderr=subprocess.STDOUT)
    try:
        st = Steuerung()
        await st.verbinden()
        kamera = Kamera(st)
        asyncio.create_task(kamera.laufen())
        await st.warten("BEREIT")

        # ---------- 1. Eingaben pruefen ----------
        print("\n1. Eingaben", flush=True)
        await st.senden("set geschwindigkeit 500")
        pruefe("zu hohe Geschwindigkeit abgelehnt", any("Geschwindigkeit" in t for a, t in st.meldungen if a == "hinweis"))
        await st.senden("set name x", "weiter")
        pruefe("weiter ohne vollstaendige Eingabe abgelehnt", st.zustand == "BEREIT")
        await st.senden("set name ablauf_einspannen", "set probe 75 4 2", "set material PLA", "set maxdehnung 10",
                        "set geschwindigkeit 20",
                        "weiter", "eingespannt")
        pruefe("eingespannt ohne Nullen oben abgelehnt", st.zustand == "EINSPANNEN",
               next((t for a, t in reversed(st.meldungen) if a == "hinweis"), ""))
        await st.senden("oben")
        await asyncio.sleep(1.3)
        pruefe("oben: Kraft genullt", any("Kraft genullt" in t for a, t in st.meldungen if a == "ereignis"))
        await st.senden("eingespannt")
        pruefe("danach eingespannt -> KAMERA", st.zustand == "KAMERA")
        await st.senden("zurueck", "zurueck")

        # ---------- 2. Start ohne Linienpaar ----------
        print("\n2. Start ohne bestaetigtes Linienpaar", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_ohne_linien")
        kamera.an = False
        await asyncio.sleep(0.7)                    # letzter Kamerawert wird alt
        await st.senden("start")
        await asyncio.sleep(0.2)
        pruefe("Start ohne frischen Linienabstand abgelehnt", st.zustand == "KAMERA",
               next((t for a, t in st.meldungen if a == "hinweis"), ""))
        kamera.an = True

        # ---------- 3. Normaler Zugversuch mit E-Modul-Geschwindigkeit ----------
        print("\n3. Zugversuch bis Bruch (E-Modul mit 1 mm/min, danach 20 mm/min)", flush=True)
        v, v_e = 20, 1
        await test_vorbereiten(st, kamera, "ablauf_normal", v=v, v_e=v_e)
        t0 = time.time()
        pruefe("Test startet", await test_starten(st, kamera, v, v_e))
        vorlauf_gesehen = False
        while st.zustand == "PRUEFUNG" and time.time() - t0 < 60:
            vorlauf_gesehen |= bool(st.status.get("vorlauf"))
            if len(kamera.geschwindigkeiten) == 1 and any("weiter mit" in t for _, t in st.meldungen):
                kamera.geschwindigkeiten.append((time.time(), v))
            await asyncio.sleep(0.01)
        await st.warten("ENDE", max_s=3)
        dauer = time.time() - t0
        await asyncio.sleep(0.2)
        k = st.kennwerte or {}
        meld = [t for _, t in st.meldungen]
        pruefe("Vorlauf bis Vorkraft gemeldet", vorlauf_gesehen and any("Vorkraft" in t for t in meld))
        pruefe("Umschalten auf Pruefgeschwindigkeit", any("weiter mit 20.0" in t for t in meld))
        pruefe("Bruch erkannt", any(t.startswith("Bruch erkannt") for a, t in st.meldungen if a == "ergebnis"),
               f"{dauer:.1f} s")
        # Bruchdehnung: Der letzte Punkt vor dem Bruch liegt bis zu einen Messtakt (0.1 s) vor dem Bruch, und sein Weg
        # kommt aus dem letzten Kamerabild davor (hier alle 1/BILDER_PRO_S + 0.05 s; die Kamera-Simulation sieht Start
        # und Umschalten zudem etwas spaeter). So lange dehnt sich die Probe weiter: Die Bruchdehnung ist darum bis zu
        # ca. 0.17 % kleiner (20 mm/min auf 50 mm), nie groesser. Dazu das Rauschen der Kamera (2 Sigma).
        # (Vorher +-5 % = +-0.15 %: in je 8 Laeufen mit altem und neuem C++ lag sie bei 2.85 ... 3.01 %.)
        verzug = v / 60 / FREIE_LAENGE_MM * 100 * (0.1 + 1 / BILDER_PRO_S + 0.05 + 0.03)
        rauschen = 2 * OPTIK_RAUSCHEN_MM / L0_MM * 100
        ist, soll = k.get("bruchdehnung_prozent", 0), erwartet["bruchdehnung_prozent"]
        pruefe(f"bruchdehnung_prozent {ist:.2f} (soll {soll - verzug - rauschen:.2f} ... {soll + rauschen:.2f})",
               soll - verzug - rauschen <= ist <= soll + rauschen)
        for schluessel, toleranz in [("fmax_n", 0.02), ("rm_mpa", 0.02)]:
            ist, soll = k.get(schluessel, 0), erwartet[schluessel]
            if soll == 0:
                pruefe(f"{schluessel}: nicht bestimmbar", ist == 0, f"ist {ist:.2f}")
            else:
                pruefe(f"{schluessel} {ist:.2f} (soll {soll:.2f}, +-{toleranz * 100:.0f} %)",
                       abs(ist - soll) <= toleranz * soll)
        csv = ORDNER / "daten" / "messungen" / "ablauf_normal.csv"
        text = csv.read_text(encoding="utf-8") if csv.exists() else ""
        kopf = text.splitlines()[:4]
        werte = kopf[1].split(";") if len(kopf) > 1 else []
        punkte = messpunkte(text) if len(kopf) == 4 else []
        pruefe("CSV mit Kopf (L;B;T;Name) und Messpunkten",
               len(kopf) == 4 and kopf[0] == "L;B;T;Name" and kopf[2] == kopf[3] == ";;;" and len(werte) == 4
               and abs(float(werte[0]) - L0_MM) < 0.1 and float(werte[1]) == 4 and float(werte[2]) == 2
               and werte[3] == "ablauf_normal" and len(punkte) > 0 and all(len(z) == 4 for z in punkte),
               f"{len(text.splitlines())} Zeilen")
        if punkte:
            l0 = float(werte[0])
            dehnung = [z[2] / l0 * 100 for z in punkte]       # Weg / Messlaenge, in %
            pruefe("erster Messpunkt bei Vorkraft (Dehnung ~ 0)", abs(dehnung[0]) < 0.05,
                   f"F={punkte[0][3]} N, Dehnung {dehnung[0]:.3f} %")
            e_punkte = sum(1 for d in dehnung if 0.05 <= d <= 0.25)
            pruefe("genug Punkte im E-Modul-Bereich", e_punkte >= 20, f"{e_punkte} Punkte")

        # ---------- 4. Gleicher Name: nichts wird ueberschrieben ----------
        print("\n4. Gleicher Name noch einmal, Abbruch mit Stopp", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_normal", v=20)
        await test_starten(st, kamera, 20, 0)
        await asyncio.sleep(2.5)
        await st.senden("stopp")
        await st.warten("ENDE", max_s=3)
        pruefe("neue Datei ablauf_normal_2", st.csv == "ablauf_normal_2" and csv.exists(), st.csv or "")
        pruefe("Stopp beendet den Test als 'Abgebrochen'",
               any(t.startswith("Abgebrochen") for a, t in st.meldungen if a == "ergebnis"))

        # Stopp schon im Vorlauf (Spiel 0.3 mm bei 20 mm/min = 0.9 s bis zur Vorkraft): keine Messpunkte, aber Kopf
        await test_vorbereiten(st, kamera, "ablauf_stopp_vorlauf", v=20)
        await test_starten(st, kamera, 20, 0)
        await asyncio.sleep(0.2)
        await st.senden("stopp")
        await st.warten("ENDE", max_s=3)
        text = (ORDNER / "daten" / "messungen" / "ablauf_stopp_vorlauf.csv").read_text(encoding="utf-8")
        pruefe("Stopp im Vorlauf: CSV mit Kopf, ohne Messpunkte",
               text.startswith("L;B;T;Name\n") and len(text.splitlines()) == 4, f"{len(text)} B")

        # ---------- 5. Kraftgrenze ----------
        print("\n5. Max. Kraft 100 N", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_maxkraft", v=20, maxkraft=100)
        await test_starten(st, kamera, 20, 0)
        await st.warten("ENDE", max_s=30)
        await asyncio.sleep(0.2)
        k = st.kennwerte or {}
        pruefe("endet mit 'Max. Kraft erreicht'", any(t.startswith("Max. Kraft") for a, t in st.meldungen if a == "ergebnis"),
               f"Fmax {k.get('fmax_n', 0):.1f} N")

        # ---------- 6. Dehnungsgrenze ----------
        print("\n6. Max. Dehnung 1 %", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_maxdehnung", v=20, maxdehnung=1)
        await test_starten(st, kamera, 20, 0)
        await st.warten("ENDE", max_s=30)
        await asyncio.sleep(0.2)
        pruefe("endet mit 'Max. Dehnung erreicht' bei ~1 %",
               any(t.startswith("Max. Dehnung") for a, t in st.meldungen if a == "ergebnis"))

        # ---------- 7. Kamera faellt aus ----------
        print("\n7. Kamera faellt waehrend des Tests aus", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_kamera", v=20)
        await test_starten(st, kamera, 20, 0)
        await asyncio.sleep(2)
        kamera.an = False
        t_aus = time.time()
        await st.warten("ENDE", max_s=10)
        await asyncio.sleep(0.2)
        hinweis = any(a == "hinweis" and "Kamera" in t for a, t in st.meldungen)
        pruefe("Hinweis 'Kamera: kein Linienabstand' nach 0.5 s", hinweis)
        pruefe("Test nach ~3 s ohne Kamera abgebrochen",
               st.zustand == "ENDE" and any("Kamera" in t for a, t in st.meldungen if a == "ergebnis"),
               f"nach {time.time() - t_aus - 0.2:.1f} s")
        # Waehrend die Kamera fehlt, kommt der Weg aus dem Motor (im Verhaeltnis Kamera/Motor vor dem Ausfall): die
        # Punkte gehen weiter, mit derselben Steigung wie vorher (die simulierte Probe dehnt sich gleichmaessig)
        punkte = messpunkte((ORDNER / "daten" / "messungen" / "ablauf_kamera.csv").read_text(encoding="utf-8"))
        t_ende = punkte[-1][1] / 1000

        def steigung(von, bis):
            p = [(t / 1000, w) for _, t, w, _ in punkte if von <= t / 1000 <= bis]
            return (p[-1][1] - p[0][1]) / (p[-1][0] - p[0][0]) if len(p) > 2 and p[-1][0] > p[0][0] else 0

        vorher, nachher = steigung(0, t_ende - 3), steigung(t_ende - 2, t_ende)
        pruefe("ohne Kamera Weg aus dem Motor (gleiche Steigung +-20 %)",
               t_ende > 3 and vorher > 0 and abs(nachher / vorher - 1) < 0.2,   # ohne Ersatz: Punkte nur bis ~1.6 s
               f"{vorher * 60:.2f} -> {nachher * 60:.2f} mm/min, Punkte bis {t_ende:.1f} s")
        kamera.an = True

        # ---------- 8. Not-Halt ----------
        print("\n8. Not-Halt waehrend des Tests", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_nothalt", v=20)
        await test_starten(st, kamera, 20, 0)
        await asyncio.sleep(1.5)
        await st.senden("nothalt")
        await st.warten("FEHLER", max_s=2)
        pruefe("Zustand FEHLER", st.zustand == "FEHLER")
        text = (ORDNER / "daten" / "messungen" / "ablauf_nothalt.csv").read_text(encoding="utf-8")
        pruefe("CSV bis zum Not-Halt gespeichert", text.startswith("L;B;T;Name") and len(messpunkte(text)) > 0,
               f"{len(messpunkte(text))} Punkte")
        await st.senden("start")
        await asyncio.sleep(0.2)
        pruefe("aus FEHLER kein Start moeglich", st.zustand == "FEHLER")
        await st.senden("quittieren")
        await st.warten("BEREIT", max_s=2)
        pruefe("quittieren -> BEREIT", st.zustand == "BEREIT")

        # ---------- 9. Weicher Kunststoff (TPU): reisst nie, der Test endet an der Grenze oder am Endschalter ----------
        print("\n9. TPU bis max. Dehnung 15 %", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_tpu", v=20, maxdehnung=15, material="TPU")
        pruefe("Test startet", await test_starten(st, kamera, 20, 0))
        await st.warten("ENDE", "FEHLER", max_s=60)
        await asyncio.sleep(0.2)
        k = st.kennwerte or {}
        ergebnis = next((t for a, t in st.meldungen if a == "ergebnis"), "")
        pruefe("endet mit 'Max. Dehnung erreicht', kein Bruch", ergebnis.startswith("Max. Dehnung") and not k.get("bruch"),
               ergebnis[:70])
        # Die Dehnung zaehlt ab der Vorkraft (L0 = Linienabstand bei 1 N, wie in ISO 527). TPU ist dann schon
        # gedehnt: eps_v. Kraft und Dehnung bei Fmax muessen zur Kurve der Probe passen.
        unten, oben = 0.0, 1.0
        for _ in range(60):
            mitte = (unten + oben) / 2
            unten, oben = (mitte, oben) if spannung(mitte, TPU) * QUERSCHNITT_MM2 < 1 else (unten, mitte)
        eps_v = unten
        d = k.get("dehnung_fmax_prozent", 0) / 100
        f_soll = spannung((1 + eps_v) * (1 + d) - 1, TPU) * QUERSCHNITT_MM2
        pruefe(f"Fmax {k.get('fmax_n', 0):.2f} N passt zur Dehnung {d * 100:.2f} % (soll {f_soll:.2f} N +-3 %)",
               abs(k.get("fmax_n", 0) - f_soll) <= 0.03 * f_soll, f"Probe bei 1 N schon {eps_v * 100:.2f} % gedehnt")
        # E-Modul rechnet Python aus der CSV: datenverarbeitung.py (Ausgleichsgerade von 0.5 bis 5 % Dehnung)
        eps = [i / 10000 for i in range(50, 501)]
        sig = [spannung(e, TPU) for e in eps]
        me, ms = sum(eps) / len(eps), sum(sig) / len(sig)
        e_soll = sum((a - me) * (b - ms) for a, b in zip(eps, sig)) / sum((a - me) ** 2 for a in eps)
        aufruf = subprocess.run([sys.executable, str(ORDNER / "datenverarbeitung" / "datenverarbeitung.py"),
                                 str(ORDNER / "daten" / "messungen" / "ablauf_tpu.csv")],
                                capture_output=True, text=True, timeout=60, env={**os.environ, "MPLBACKEND": "Agg"})
        treffer = re.search(r"E = ([\d.]+) MPa", aufruf.stdout)
        e_ist = float(treffer.group(1)) if treffer else 0
        pruefe(f"datenverarbeitung.py: E {e_ist:.1f} MPa (soll {e_soll:.1f}, +-5 %)", abs(e_ist - e_soll) <= 0.05 * e_soll,
               "" if treffer else (aufruf.stderr.strip().splitlines() or ["keine Ausgabe"])[-1])

        print("\n10. TPU mit Fahrweg 8 mm: endet am Fahrweg, vor dem Endschalter", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_tpu_fahrweg", v=75, maxdehnung=1000, material="TPU", fahrweg=8)
        pruefe("Test startet", await test_starten(st, kamera, 75, 0))
        await st.warten("ENDE", "FEHLER", max_s=30)
        await asyncio.sleep(0.2)
        ergebnis = next((t for a, t in st.meldungen if a == "ergebnis"), "")
        pruefe("endet mit 'Max. Fahrweg erreicht', kein Bruch",
               ergebnis.startswith("Max. Fahrweg") and not (st.kennwerte or {}).get("bruch"), ergebnis[:70])
        punkte = messpunkte((ORDNER / "daten" / "messungen" / "ablauf_tpu_fahrweg.csv").read_text(encoding="utf-8"))
        # 8 mm bei 75 mm/min = 6.4 s ab Start; der erste Punkt kommt erst bei der Vorkraft (Spiel 0.3 mm + Dehnung)
        weg_motor = (punkte[-1][1] / 1000) * 75 / 60 if punkte else 0
        pruefe("bei ~8 mm Motorweg angehalten", 7.0 <= weg_motor + 0.3 <= 8.3, f"{weg_motor + 0.3:.2f} mm")

        # ---------- 11. Wie das Handy: Stopp nur ueber die Motorschritte, Kamera misst nur ----------
        # Handy: "Stopp bei Dehnung 20 %" -> fahrweg = 75 mm * 20 % = 15 mm, maxdehnung 0 (Kamera stoppt nicht)
        print("\n11. Wie das Handy: Stopp bei 20 % ueber die Motorschritte (fahrweg 15 mm, maxdehnung 0)", flush=True)
        await test_vorbereiten(st, kamera, "ablauf_handy_schritte", v=50, maxdehnung=0, material="TPU", fahrweg=15)
        pruefe("Eingabe ohne Kamera-Grenze angenommen, Test startet", await test_starten(st, kamera, 50, 0))
        await st.warten("ENDE", "FEHLER", max_s=40)
        await asyncio.sleep(0.2)
        ergebnis = next((t for a, t in st.meldungen if a == "ergebnis"), "")
        pruefe("endet mit 'Max. Fahrweg erreicht'", ergebnis.startswith("Max. Fahrweg"), ergebnis[:70])
        punkte = messpunkte((ORDNER / "daten" / "messungen" / "ablauf_handy_schritte.csv").read_text(encoding="utf-8"))
        # Die Kamera misst die Dehnung der Probe selbst: Motorweg ohne das Spiel in den Klemmen, auf die freie Laenge
        # der simulierten Probe (50 mm) bezogen, abzueglich der Dehnung bis zur Vorkraft
        dehnung_kamera = (st.kennwerte or {}).get("dehnung_fmax_prozent", 0)
        soll = (15 - SPIEL_MM) / FREIE_LAENGE_MM * 100
        pruefe(f"Kamera misst die Dehnung beim Stopp (soll ~{soll:.1f} %, -1 %)", soll - 1.0 <= dehnung_kamera <= soll,
               f"{dehnung_kamera:.2f} %, {len(punkte)} Punkte")
    finally:
        prozess.terminate()
        prozess.wait(timeout=5)

    fehler = [n for n, ok in ERGEBNISSE if not ok]
    print(f"\n{len(ERGEBNISSE) - len(fehler)} von {len(ERGEBNISSE)} Pruefungen bestanden")
    return 1 if fehler else 0


if __name__ == "__main__":
    sys.exit(asyncio.run(main()))
