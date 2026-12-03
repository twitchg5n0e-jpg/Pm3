"""Diagramme eines Tests als PDF, aus der CSV in daten/messungen/ (die schreibt C++, siehe protokoll in main.cpp).

Seite 1: Spannung–Dehnung mit E-Modul-Gerade, Rp0.2, Rm und Bruch, daneben die Kennwerte
Seite 2: die übrigen Diagramme (Kraft–Weg, Kraft–Zeit, Dehnung–Zeit, Spannung–Zeit)

Modular: Die Spalten werden über ihren Namen aus der CSV gefunden, egal wie viele Messpunkte es sind.
Ein weiteres Diagramm = eine Zeile in WEITERE. Fehlt eine Spalte oder ein Kennwert, fällt nur das weg.

Aufruf ohne Webserver:  python webserver/diagramme.py daten/messungen/test.csv   (-> test_diagramme.pdf daneben)
"""
import io
import pathlib
import sys

import matplotlib
matplotlib.use("Agg")                      # ohne Bildschirm zeichnen
from matplotlib.backends.backend_pdf import PdfPages   # noqa: E402
# Figure direkt statt pyplot: pyplot hat einen gemeinsamen Zustand für alle Threads, und der Webserver
# zeichnet in eigenen Threads (zwei Downloads gleichzeitig vermischten sonst ihre Diagramme).
from matplotlib.figure import Figure      # noqa: E402

# Weitere Diagramme auf Seite 2: (x-Spalte, y-Spalte). Namen wie in der CSV-Zeile unter MESSDATEN.
WEITERE = [("Weg", "Kraft"), ("Zeit", "Kraft"), ("Zeit", "Dehnung"), ("Zeit", "Spannung")]
FARBE, FARBE_HILFE = "#2F75B5", "#C00000"


def zahl(text):
    try:
        return float(text)
    except (TypeError, ValueError):
        return None


def csv_lesen(pfad):
    """Gibt (bloecke, spalten, einheiten, daten) zurück.
    bloecke: {"PROBE": {name: (wert, einheit)}, ...}; daten: {spalte: [werte]}"""
    bloecke, block = {}, None
    spalten, einheiten, daten = [], [], {}
    zeilen = pathlib.Path(pfad).read_text(encoding="utf-8-sig", errors="replace").splitlines()
    i = 0
    while i < len(zeilen):
        teile = zeilen[i].split(";")
        if teile[0] == "MESSDATEN":
            spalten = zeilen[i + 1].split(";")
            einheiten = zeilen[i + 2].split(";")
            daten = {s: [] for s in spalten}
            for z in zeilen[i + 3:]:
                werte = z.split(";")
                if len(werte) == len(spalten):
                    for s, w in zip(spalten, werte):
                        daten[s].append(zahl(w))
            break
        if len(teile) == 1 and teile[0].isupper():          # Blocktitel, z. B. PROBE
            block = bloecke.setdefault(teile[0], {})
        elif block is not None and len(teile) >= 2:
            block[teile[0]] = (teile[1], teile[2] if len(teile) > 2 else "")
        i += 1
    return bloecke, spalten, einheiten, daten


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
    titel = f"{probe.get('Prüfung', (pathlib.Path(pfad_csv).stem,))[0]} · {probe.get('Material', ('',))[0]} · " \
            f"{probe.get('Datum', ('',))[0]}"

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
            e_modul, rp02, rm = wert("E-Modul"), wert("Dehngrenze Rp0.2"), wert("Zugfestigkeit Rm")
            if e_modul:   # E-Modul-Gerade und 0.2-%-Parallele (Dehnung in %, darum /100)
                bis = min(sig_max * 1.05 / e_modul * 100, eps_max)
                ax.plot([0, bis], [0, e_modul * bis / 100], "--", color=FARBE_HILFE, lw=1, label=f"E = {e_modul:.0f} MPa")
                if rp02:
                    eps_rp = rp02 / e_modul * 100 + 0.2
                    ax.plot([0.2, eps_rp], [0, rp02], ":", color=FARBE_HILFE, lw=1)
                    ax.plot(eps_rp, rp02, "o", color=FARBE_HILFE, label=f"Rp0.2 = {rp02:.2f} MPa")
            if rm and (wert("Dehnung bei Fmax") or 0) > 0:   # 0: nicht bestimmt (z. B. Test mit Fehler beendet)
                ax.plot(wert("Dehnung bei Fmax"), rm, "^", color="#548235", ms=9, label=f"Rm = {rm:.2f} MPa")
            if wert("Bruchdehnung") is not None and wert("Bruchspannung") is not None:
                ax.plot(wert("Bruchdehnung"), wert("Bruchspannung"), "x", color="black", ms=10, mew=2,
                        label=f"Bruch bei {wert('Bruchdehnung'):.2f} %")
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
