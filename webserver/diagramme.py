"""Diagramme eines Tests als PDF, aus der CSV in daten/messungen/.

CSV (schreibt C++): Zeile 1 L;B;T;Name, Zeile 2 L0 [mm];Breite [mm];Dicke [mm];Name, Zeile 3+4 ;;;
ab Zeile 5: counter;time [ms];deltaL [mm];force [N]
Seite 1: Spannung–Dehnung mit E-Modul-Gerade (0,5 ... 5 %, mit R²) und Rm, daneben die Kennwerte
Seite 2: die übrigen Diagramme (Kraft–Weg, Kraft–Zeit, Dehnung–Zeit, Spannung–Zeit)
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


def zahl(text):
    try:
        return float(text)
    except (TypeError, ValueError):
        return None


def csv_lesen(pfad):
    """Liest die CSV von C++ und rechnet Spannung, Dehnung und E-Modul.
    Gibt (bloecke, spalten, einheiten, daten) zurück, wie pdf() sie braucht."""
    with open(pfad, encoding="utf-8") as f:
        f.readline()                                   # Zeile 1: L;B;T;Name
        kopf = f.readline().strip().split(";")         # Zeile 2: Werte
    name = kopf[3] if len(kopf) > 3 and kopf[3] else pathlib.Path(pfad).stem
    if len(kopf) < 3 or not kopf[0]:                   # Vorkraft nie erreicht: kein Kopf, keine Daten
        return {"PROBE": {"Prüfung": (name, "")}}, [], [], {}
    L0, B, T = float(kopf[0]), float(kopf[1]), float(kopf[2])

    werte = np.loadtxt(pfad, delimiter=";", skiprows=4, ndmin=2)
    if werte.size == 0:                                # Kopf da, aber noch kein Messpunkt
        werte = np.zeros((0, 4))
    zeit = werte[:, 1] / 1000          # ms -> s
    weg = werte[:, 2]                  # Delta L in mm
    kraft = werte[:, 3]                # N
    spannung = kraft / (B * T)         # MPa
    dehnung = weg / L0 * 100           # %

    spalten = ["Zeit", "Weg", "Kraft", "Dehnung", "Spannung"]
    einheiten = ["s", "mm", "N", "%", "MPa"]
    daten = {"Zeit": list(zeit), "Weg": list(weg), "Kraft": list(kraft),
             "Dehnung": list(dehnung), "Spannung": list(spannung)}

    probe = {"Prüfung": (name, ""), "Messlänge L0": (f"{L0:.3f}", "mm"),
             "Breite": (f"{B:.2f}", "mm"), "Dicke": (f"{T:.2f}", "mm")}
    ergebnis = {}
   

    # E-Modul: lineare Regression im Bereich E_VON_PROZENT ... E_BIS_PROZENT
    maske = (dehnung >= E_VON_PROZENT) & (dehnung <= E_BIS_PROZENT)
    if np.sum(maske) >= 5:
        steigung, achse = np.polyfit(dehnung[maske], spannung[maske], 1)
        vorhersage = steigung * dehnung[maske] + achse
        ss_res = np.sum((spannung[maske] - vorhersage) ** 2)
        ss_tot = np.sum((spannung[maske] - np.mean(spannung[maske])) ** 2)
        ergebnis["E-Modul"] = (f"{steigung * 100:.1f}", "MPa")      # MPa pro % -> MPa
        ergebnis["E-Achsenabschnitt"] = (f"{achse:.4f}", "MPa")
        ergebnis["R²"] = (f"{1 - ss_res / ss_tot:.4f}", "")
    return {"PROBE": probe, "ERGEBNIS": ergebnis}, spalten, einheiten, daten


def _achse(ax, daten, einheit, x, y):
    ax.plot(daten[x], daten[y], color=FARBE, linewidth=1.4)
    ax.set_xlabel(f"{x} [{einheit[x]}]")
    ax.set_ylabel(f"{y} [{einheit[y]}]")
    ax.set_title(f"{y}–{x}", fontweight="bold")
    ax.grid(True, alpha=0.3)
    ax.margins(x=0.02)


def pdf(pfad_csv):
    """Erstellt das Diagramm-PDF und gibt es als Bytes zurück."""
    bloecke, spalten, einheiten, daten = csv_lesen(pfad_csv)
    einheit = dict(zip(spalten, einheiten))
    ergebnis = bloecke.get("ERGEBNIS", {})
    probe = bloecke.get("PROBE", {})
    wert = lambda name: zahl(ergebnis.get(name, ("",))[0])   # noqa: E731
    titel = probe.get("Prüfung", (pathlib.Path(pfad_csv).stem,))[0]

    puffer = io.BytesIO()
    with PdfPages(puffer) as seiten:
        # ---------- Seite 1: Spannung–Dehnung mit Kennwerten ----------
        if "Dehnung" in daten and "Spannung" in daten and daten["Dehnung"]:
            fig = Figure(figsize=(11.69, 8.27))   # A4 quer
            ax = fig.add_axes([0.07, 0.1, 0.62, 0.78])
            _achse(ax, daten, einheit, "Dehnung", "Spannung")
            ax.set_title("Spannung–Dehnung", fontweight="bold")
            eps_max = max(e for e in daten["Dehnung"] if e is not None)
            sig_max = max(s for s in daten["Spannung"] if s is not None)
            e_modul, achse = wert("E-Modul"), wert("E-Achsenabschnitt")            
            if e_modul:   # E-Modul-Gerade über den Bereich der Regression (Dehnung in %, darum /100)
                x = [E_VON_PROZENT, min(E_BIS_PROZENT, eps_max)]
                y = [e_modul / 100 * xi + achse for xi in x]
                ax.plot(x, y, "--", color=FARBE_HILFE, lw=1.5,
                        label=f"E = {e_modul:.0f} MPa (R² = {wert('R²'):.4f})")
            ax.set_xlim(left=0)
            ax.set_ylim(bottom=0, top=sig_max * 1.1 or 1)
            if ax.get_legend_handles_labels()[0]:
                ax.legend(loc="lower right")

            # Kennwerte und Probe als Text rechts daneben (alles, was in der CSV steht)
            text = []
            for block in ("PROBE", "EINSTELLUNGEN", "ERGEBNIS"):
                if block in bloecke:
                    text.append(block)
                    text += [f"  {n}: {w} {e}".rstrip() for n, (w, e) in bloecke[block].items()]
                    text.append("")
            text.append(f"Messpunkte: {len(daten['Dehnung'])}")
            fig.text(0.72, 0.88, "\n".join(text), va="top", fontsize=7.5, family="monospace")
            fig.suptitle(f"Zugprüfung – {titel}", fontsize=14, fontweight="bold")
            seiten.savefig(fig)

        # ---------- Seite 2: weitere Diagramme ----------
        vorhanden = [(x, y) for x, y in WEITERE if x in daten and y in daten and daten[x]]
        if vorhanden:
            spalten_n = 2
            zeilen_n = (len(vorhanden) + 1) // 2
            fig = Figure(figsize=(11.69, 8.27))
            achsen = fig.subplots(zeilen_n, spalten_n, squeeze=False)
            for ax, (x, y) in zip(achsen.flat, vorhanden):
                _achse(ax, daten, einheit, x, y)
            for ax in list(achsen.flat)[len(vorhanden):]:
                ax.axis("off")
            fig.suptitle(f"Zugprüfung – {titel}", fontsize=14, fontweight="bold")
            fig.tight_layout(rect=(0, 0, 1, 0.95))
            seiten.savefig(fig)

        # Keine Messpunkte (z. B. im Vorlauf gestoppt): sonst entstünde ein leeres PDF mit 0 Bytes
        if seiten.get_pagecount() == 0:
            fig = Figure(figsize=(11.69, 8.27))
            fig.text(0.5, 0.55, "Keine Messpunkte", ha="center", fontsize=20, fontweight="bold")
            ende = ergebnis.get("Ende", ("",))[0]
            fig.text(0.5, 0.45, f"Ende: {ende}" if ende else "", ha="center", fontsize=12)
            fig.suptitle(f"Zugprüfung – {titel}", fontsize=14, fontweight="bold")
            seiten.savefig(fig)
    return puffer.getvalue()


if __name__ == "__main__":
    for pfad in sys.argv[1:]:
        ziel = pathlib.Path(pfad).with_name(pathlib.Path(pfad).stem + "_diagramme.pdf")
        ziel.write_bytes(pdf(pfad))
        print("geschrieben:", ziel)
