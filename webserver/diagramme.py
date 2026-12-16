"""Diagramme eines Tests als PDF, aus der CSV in daten/messungen/.

CSV (schreibt C++): Zeile 1 L;B;T;Name, Zeile 2 L0 [mm];Breite [mm];Dicke [mm];Name, Zeile 3+4 ;;;
ab Zeile 5: counter;time [ms];deltaL [mm];force [N]
Seite 1: Spannung–Dehnung mit E-Modul-Gerade (0,5 ... 5 %, mit R²) und Rm, daneben die Kennwerte
Seite 2: die übrigen Diagramme (Kraft–Weg, Kraft–Zeit, Dehnung–Zeit, Spannung–Zeit)
Beschriftung im PDF englisch (für den Anhang des Berichts), intern bleiben die deutschen Spaltennamen.
"""

import io
import pathlib
import sys
import numpy as np
import matplotlib
matplotlib.use("Agg")                      # ohne Bildschirm zeichnen
from matplotlib.backends.backend_pdf import PdfPages   # noqa: E402
# Figure direkt statt pyplot: pyplot hat einen gemeinsamen Zustand für alle Threads, und der Webserver
# zeichnet in eigenen Threads (zwei Downloads gleichzeitig vermischten sonst ihre Diagramme).
from matplotlib.figure import Figure      # noqa: E402

# Weitere Diagramme auf Seite 2: (x-Spalte, y-Spalte). Namen wie in der CSV-Zeile unter MESSDATEN.
WEITERE = [("Weg", "Kraft"), ("Zeit", "Kraft"), ("Zeit", "Dehnung"), ("Zeit", "Spannung")]
FARBE, FARBE_HILFE = "#2F75B5", "#C00000"
E_VON_PROZENT, E_BIS_PROZENT = 0.5, 5.0      # Bereich für den E-Modul in % Dehnung
FARBE_ROH = "#9DC3E6"                         # Messwerte ungeglättet (dünn, hell hinter der geglätteten Kurve)
AUSREISSER_FENSTER = 7     # Ausreisser: Wert weicher als 3 x MAD vom Median der 7 Nachbarn ab -> durch den Median ersetzt
GLAETTEN_FENSTER = 5       # danach gleitender Mittelwert über so viele Punkte (ungerade)
# Englische Beschriftung der Spalten im PDF
ENGLISCH = {"Zeit": "Time", "Weg": "Displacement", "Kraft": "Force", "Dehnung": "Strain", "Spannung": "Stress"}


def zahl(text):
    try:
        return float(text)
    except (TypeError, ValueError):
        return None


def ausreisser_weg(werte, fenster=AUSREISSER_FENSTER, schwelle=3.0):
    """Hampel-Filter: Weicht ein Wert mehr als `schwelle` x die typische Streuung (MAD) vom Median seiner Nachbarn
    ab, ist er ein Ausreisser und wird durch diesen Median ersetzt. Echte Sprünge (Bruch) bleiben, sobald mehr als
    die Hälfte des Fensters sie zeigt."""
    werte = np.asarray(werte, dtype=float)
    n, h = len(werte), fenster // 2
    if n < fenster:
        return werte.copy()
    aus = werte.copy()
    for i in range(n):
        teil = werte[max(0, i - h):i + h + 1]
        median = np.median(teil)
        mad = 1.4826 * np.median(np.abs(teil - median))
        if abs(werte[i] - median) > schwelle * max(mad, 1e-9):
            aus[i] = median
    return aus


def _mittel(werte, fenster):
    """Gleitender Mittelwert, zentriert, am Rand über weniger Punkte."""
    n, h = len(werte), fenster // 2
    summe = np.concatenate(([0.0], np.cumsum(werte)))
    von = np.clip(np.arange(n) - h, 0, n)
    bis = np.clip(np.arange(n) + h + 1, 0, n)
    return (summe[bis] - summe[von]) / (bis - von)


def glaetten(werte, fenster=GLAETTEN_FENSTER):
    """Ausreisser weg, dann gleitender Mittelwert.

    Derselbe Wert mehrmals hintereinander ist kein neuer Messwert (Kamera ~5 Bilder/s, oder der HX711 lieferte nach
    einer Störung eine Weile nichts und der letzte, oft falsche Wert blieb stehen). Darum nur mit den neuen Werten
    rechnen und dazwischen linear auffüllen: Sonst zählte ein falscher Wert, der 5x in der CSV steht, wie 5 Werte
    und der Ausreisser-Filter hielte ihn für echt."""
    werte = np.asarray(werte, dtype=float)
    n = len(werte)
    if n < fenster:
        return werte.copy()
    neu = np.concatenate(([True], werte[1:] != werte[:-1]))
    stellen = np.flatnonzero(neu)
    if len(stellen) < fenster:
        return werte.copy()
    gefiltert = _mittel(ausreisser_weg(werte[stellen]), fenster)
    return np.interp(np.arange(n), stellen, gefiltert)


def csv_lesen(pfad):
    """Liest die CSV von C++ und rechnet Spannung, Dehnung und E-Modul.
    Gibt (bloecke, spalten, einheiten, daten) zurück, wie pdf() sie braucht."""
    with open(pfad, encoding="utf-8") as f:
        f.readline()                                   # Zeile 1: L;B;T;Name
        kopf = f.readline().strip().split(";")         # Zeile 2: Werte
    name = kopf[3] if len(kopf) > 3 and kopf[3] else pathlib.Path(pfad).stem
    if len(kopf) < 3 or not kopf[0]:                   # Vorkraft nie erreicht: kein Kopf, keine Daten
        return {"SPECIMEN": {"Test": (name, "")}}, [], [], {}
    L0, B, T = float(kopf[0]), float(kopf[1]), float(kopf[2])

    werte = np.loadtxt(pfad, delimiter=";", skiprows=4, ndmin=2)
    if werte.size == 0:                                # Kopf da, aber noch kein Messpunkt
        werte = np.zeros((0, 4))
    zeit = werte[:, 1] / 1000          # ms -> s
    weg_roh = werte[:, 2]              # Delta L in mm
    kraft_roh = werte[:, 3]            # N
    # Geglättet und ohne Ausreisser (Kamera und Wägezelle rauschen). Kennwerte und Diagramme aus diesen Werten,
    # die rohen Werte bleiben in der CSV und erscheinen hell im Diagramm.
    weg, kraft = glaetten(weg_roh), glaetten(kraft_roh)
    spannung = kraft / (B * T)         # MPa
    dehnung = weg / L0 * 100           # %

    spalten = ["Zeit", "Weg", "Kraft", "Dehnung", "Spannung"]
    einheiten = ["s", "mm", "N", "%", "MPa"]
    daten = {"Zeit": list(zeit), "Weg": list(weg), "Kraft": list(kraft),
             "Dehnung": list(dehnung), "Spannung": list(spannung)}
    roh = {"Zeit": list(zeit), "Weg": list(weg_roh), "Kraft": list(kraft_roh),
           "Dehnung": list(weg_roh / L0 * 100), "Spannung": list(kraft_roh / (B * T))}

    probe = {"Test": (name, ""), "Gauge length L0": (f"{L0:.3f}", "mm"),
             "Width": (f"{B:.2f}", "mm"), "Thickness": (f"{T:.2f}", "mm")}
    ergebnis = {}
    if len(kraft):
        i = int(np.argmax(kraft))
        ergebnis["Fmax (smoothed)"] = (f"{kraft[i]:.1f}", "N")
        ergebnis["Rm (smoothed)"] = (f"{spannung[i]:.2f}", "MPa")
        ergebnis["Strain at Fmax"] = (f"{dehnung[i]:.2f}", "%")
   

    # E-Modul: lineare Regression im Bereich E_VON_PROZENT ... E_BIS_PROZENT
    maske = (dehnung >= E_VON_PROZENT) & (dehnung <= E_BIS_PROZENT)
    if np.sum(maske) >= 5:
        steigung, achse = np.polyfit(dehnung[maske], spannung[maske], 1)
        vorhersage = steigung * dehnung[maske] + achse
        ss_res = np.sum((spannung[maske] - vorhersage) ** 2)
        ss_tot = np.sum((spannung[maske] - np.mean(spannung[maske])) ** 2)
        ergebnis["Young's modulus E"] = (f"{steigung * 100:.1f}", "MPa")      # MPa pro % -> MPa
        ergebnis["Intercept of E line"] = (f"{achse:.4f}", "MPa")
        ergebnis["R²"] = (f"{1 - ss_res / ss_tot:.4f}", "")
    return {"SPECIMEN": probe, "RESULTS": ergebnis, "_roh": roh}, spalten, einheiten, daten


def e_modul(pfad_csv):
    """E-Modul des Tests (MPa) und R² der Geraden, genau wie im Diagramm-PDF (gleiche Glättung, 0,5 ... 5 %).
    Für die Ergebnis-Ansicht auf dem Handy, damit dort derselbe Wert steht wie im Diagramm.
    None, wenn zu wenige Punkte im Bereich liegen."""
    ergebnis = csv_lesen(pfad_csv)[0].get("RESULTS", {})
    if "Young's modulus E" not in ergebnis:
        return None
    return float(ergebnis["Young's modulus E"][0]), float(ergebnis["R²"][0])


def _achse(ax, daten, einheit, x, y, roh=None):
    if roh:   # ungeglättete Messwerte hell dahinter: man sieht, was die Glättung gemacht hat
        ax.plot(roh[x], roh[y], color=FARBE_ROH, linewidth=0.8, label="Measured")
    ax.plot(daten[x], daten[y], color=FARBE, linewidth=1.6, label="Smoothed" if roh else None)
    ax.set_xlabel(f"{ENGLISCH[x]} [{einheit[x]}]")
    ax.set_ylabel(f"{ENGLISCH[y]} [{einheit[y]}]")
    ax.set_title(f"{ENGLISCH[y]}–{ENGLISCH[x]}", fontweight="bold")
    ax.grid(True, alpha=0.3)
    ax.margins(x=0.02)


def pdf(pfad_csv):
    """Erstellt das Diagramm-PDF und gibt es als Bytes zurück."""
    bloecke, spalten, einheiten, daten = csv_lesen(pfad_csv)
    roh = bloecke.pop("_roh", None)
    einheit = dict(zip(spalten, einheiten))
    ergebnis = bloecke.get("RESULTS", {})
    probe = bloecke.get("SPECIMEN", {})
    wert = lambda name: zahl(ergebnis.get(name, ("",))[0])   # noqa: E731
    titel = probe.get("Test", (pathlib.Path(pfad_csv).stem,))[0]

    puffer = io.BytesIO()
    with PdfPages(puffer) as seiten:
        # ---------- Seite 1: Spannung–Dehnung mit Kennwerten ----------
        if "Dehnung" in daten and "Spannung" in daten and daten["Dehnung"]:
            fig = Figure(figsize=(11.69, 8.27))   # A4 quer
            ax = fig.add_axes([0.07, 0.1, 0.62, 0.78])
            _achse(ax, daten, einheit, "Dehnung", "Spannung", roh)
            ax.set_title("Stress–Strain", fontweight="bold")
            eps_max = max(e for e in daten["Dehnung"] if e is not None)
            sig_max = max(s for s in daten["Spannung"] if s is not None)
            e_modul, achse = wert("Young's modulus E"), wert("Intercept of E line")
            if e_modul:   # E-Modul-Gerade über den Bereich der Regression (Dehnung in %, darum /100)
                x = [E_VON_PROZENT, min(E_BIS_PROZENT, eps_max)]
                y = [e_modul / 100 * xi + achse for xi in x]
                ax.plot(x, y, "--", color=FARBE_HILFE, lw=1.5,
                        label=f"E = {e_modul:.1f} MPa (R² = {wert('R²'):.4f})")
            ax.set_xlim(left=0)
            ax.set_ylim(bottom=0, top=sig_max * 1.1 or 1)
            if ax.get_legend_handles_labels()[0]:
                ax.legend(loc="lower right")

            # Kennwerte und Probe als Text rechts daneben (alles, was in der CSV steht)
            text = []
            for block in ("SPECIMEN", "SETTINGS", "RESULTS"):
                if block in bloecke:
                    text.append(block)
                    text += [f"  {n}: {w} {e}".rstrip() for n, (w, e) in bloecke[block].items()]
                    text.append("")
            text.append(f"Data points: {len(daten['Dehnung'])}")
            fig.text(0.72, 0.88, "\n".join(text), va="top", fontsize=7.5, family="monospace")
            fig.suptitle(f"Tensile test – {titel}", fontsize=14, fontweight="bold")
            seiten.savefig(fig)

        # ---------- Seite 2: weitere Diagramme ----------
        vorhanden = [(x, y) for x, y in WEITERE if x in daten and y in daten and daten[x]]
        if vorhanden:
            spalten_n = 2
            zeilen_n = (len(vorhanden) + 1) // 2
            fig = Figure(figsize=(11.69, 8.27))
            achsen = fig.subplots(zeilen_n, spalten_n, squeeze=False)
            for ax, (x, y) in zip(achsen.flat, vorhanden):
                _achse(ax, daten, einheit, x, y, roh)
            for ax in list(achsen.flat)[len(vorhanden):]:
                ax.axis("off")
            fig.suptitle(f"Tensile test – {titel}", fontsize=14, fontweight="bold")
            fig.tight_layout(rect=(0, 0, 1, 0.95))
            seiten.savefig(fig)

        # Keine Messpunkte (z. B. im Vorlauf gestoppt): sonst entstünde ein leeres PDF mit 0 Bytes
        if seiten.get_pagecount() == 0:
            fig = Figure(figsize=(11.69, 8.27))
            fig.text(0.5, 0.55, "No data points", ha="center", fontsize=20, fontweight="bold")
            ende = ergebnis.get("End", ("",))[0]
            fig.text(0.5, 0.45, f"End: {ende}" if ende else "", ha="center", fontsize=12)
            fig.suptitle(f"Tensile test – {titel}", fontsize=14, fontweight="bold")
            seiten.savefig(fig)
    return puffer.getvalue()


if __name__ == "__main__":
    for pfad in sys.argv[1:]:
        ziel = pathlib.Path(pfad).with_name(pathlib.Path(pfad).stem + "_diagramme.pdf")
        ziel.write_bytes(pdf(pfad))
        print("geschrieben:", ziel)
