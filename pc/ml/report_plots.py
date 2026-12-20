"""Produit les figures du rapport a partir des mesures (lot 7, etape 7.3).

Usage : pc\\.venv\\Scripts\\python pc\\ml\\report_plots.py      -> docs/figures/*.png

Une figure n'est produite que si ses donnees existent : relancer le script apres chaque
nouvelle mesure. Rien n'est simule.

  ia_confusion_<essai>.png   matrice de confusion en direct (docs/mesures/ia_<essai>.csv)
  ia_vitesse_<essai>.png     taux de reconnaissance par classe et par vitesse
  vibrations_rms.png         intensite des vibrations par classe, une colonne par jour
  vibrations_spectre.png     spectre des trois classes a 180 tr/min
Les deux dernieres lisent pc/collect/data, qui n'est pas dans Git.
"""
import pathlib

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
import pandas as pd
from matplotlib.colors import LinearSegmentedColormap
from scipy.signal import welch

ROOT = pathlib.Path(__file__).resolve().parents[2]
MES, DATA, OUT = ROOT / "docs/mesures", ROOT / "pc/collect/data", ROOT / "docs/figures"

CLASSES = ["normal", "balourd", "surcharge"]
COLOR = dict(zip(CLASSES, ["#257de0", "#f47230", "#00b894"]))   # une couleur fixe par classe
INK, INK2, GRID, AXIS = "#191919", "#666666", "#e7e7e7", "#c2c2c2"
BLUES = LinearSegmentedColormap.from_list("b", ["#ffffff", "#84b9f3", "#257de0", "#0e3d7e"])
TARGET = 85                                # T5.5, en %

plt.rcParams.update({
    "font.family": "Segoe UI", "font.size": 10, "text.color": INK, "axes.labelcolor": INK2,
    "xtick.color": INK2, "ytick.color": INK2, "axes.edgecolor": AXIS, "axes.grid": True,
    "axes.axisbelow": True, "grid.color": GRID, "grid.linewidth": 0.8, "xtick.major.size": 0,
    "ytick.major.size": 0, "axes.spines.top": False, "axes.spines.right": False,
    "axes.spines.left": False, "axes.titlelocation": "left", "axes.titlesize": 11,
    "legend.frameon": False, "savefig.dpi": 200, "savefig.bbox": "tight"})


def save(fig, name):
    OUT.mkdir(parents=True, exist_ok=True)
    fig.savefig(OUT / name)
    plt.close(fig)
    print("docs/figures/" + name)


def confusion(df, name):
    m = pd.crosstab(df.vraie, df.predite).reindex(index=CLASSES, columns=CLASSES, fill_value=0)
    pct = 100 * m.div(m.sum(axis=1), axis=0)
    fig, ax = plt.subplots(figsize=(4.6, 3.9))
    ax.imshow(pct, cmap=BLUES, vmin=0, vmax=100)
    ax.grid(False)
    ax.spines["bottom"].set_visible(False)
    for i in range(3):
        for j in range(3):
            ax.text(j, i, f"{pct.iloc[i, j]:.0f} %\n{m.iloc[i, j]}", ha="center", va="center",
                    color="white" if pct.iloc[i, j] > 45 else INK)
    ax.set_xticks(range(3), CLASSES)
    ax.set_yticks(range(3), CLASSES)
    ax.set_xlabel("Classe annoncée par l'IA")
    ax.set_ylabel("Défaut réel")
    good = int(np.trace(m))
    ax.set_title(f"{good} bonnes réponses sur {int(m.values.sum())} ({100 * good / m.values.sum():.0f} %)")
    save(fig, f"ia_confusion_{name}.png")


def by_speed(df, name):
    r = (df.assign(ok=100.0 * (df.vraie == df.predite)).groupby(["consigne", "vraie"]).ok.mean()
         .unstack())
    cls = [c for c in CLASSES if c in r]
    fig, ax = plt.subplots(figsize=(6.2, 3.4))
    w = 0.26
    for k, c in enumerate(cls):
        x = np.arange(len(r)) + (k - (len(cls) - 1) / 2) * w
        ax.bar(x, r[c], w - 0.03, color=COLOR[c], label=c)
        for xi, v in zip(x, r[c]):
            if v == v:
                ax.text(xi, v + 1.5, f"{v:.0f}", ha="center", color=INK, fontsize=9,
                        bbox=dict(fc="white", ec="none", pad=0.6))
    ax.axhline(TARGET, color=INK2, lw=1, zorder=1.5)
    ax.text(1.01, TARGET, f"objectif {TARGET} %", transform=ax.get_yaxis_transform(), va="center",
            color=INK2, fontsize=9)
    ax.set_xticks(range(len(r)), [f"{v:g} tr/min" for v in r.index])
    ax.set_ylim(0, 108)
    ax.set_yticks(range(0, 101, 25))
    ax.set_ylabel("Réponses correctes (%)")
    ax.grid(axis="x", visible=False)
    if len(cls) > 1:
        ax.legend(ncols=3, loc="lower left", bbox_to_anchor=(0, 1.0))
    else:
        ax.set_title(cls[0])
    save(fig, f"ia_vitesse_{name}.png")


def load(folder, c):
    """{vitesse: DataFrame} pour une classe (dernier enregistrement de chaque vitesse)."""
    return {int(f.name.split("_")[1][:3]): pd.read_csv(f, comment="#")
            for f in sorted((folder / c).glob(f"{c}_*rpm_*.csv"))}


def rms_z(d):
    return 1000 * d.az.groupby(d.timestamp // 1000).std().median()     # mg, mediane des secondes


def vibrations():
    days = [(t, p) for t, p in (("19 décembre", DATA), ("20 décembre", DATA / "j2"))
            if all((p / c).is_dir() for c in CLASSES)]
    if not days:
        return
    rec = {t: {c: load(p, c) for c in CLASSES} for t, p in days}
    fig, axs = plt.subplots(1, len(days), figsize=(3.7 * len(days), 3.4), sharey=True, squeeze=False)
    for ax, (t, _) in zip(axs[0], days):
        for c in CLASSES:
            s = sorted(rec[t][c])
            ax.plot(s, [rms_z(rec[t][c][v]) for v in s], "-o", color=COLOR[c], lw=2, ms=7,
                    mec="white", mew=1.5, label=c)
        ax.set_title(t)
        ax.set_xticks([120, 150, 180])
        ax.set_xlabel("Consigne (tr/min)")
        ax.grid(axis="x", visible=False)
    axs[0][0].set_ylim(bottom=0)              # apres tous les traces : axe commun aux deux jours
    axs[0][0].set_ylabel("Vibration verticale (mg RMS)")
    h, lab = axs[0][0].get_legend_handles_labels()
    fig.legend(h, lab, ncols=3, loc="upper left", bbox_to_anchor=(0.06, 1.06))
    fig.tight_layout()
    save(fig, "vibrations_rms.png")

    t = days[0][0]
    fig, ax = plt.subplots(figsize=(6.6, 3.4))
    for c in CLASSES:
        f, p = welch(rec[t][c][180].az.to_numpy(), fs=500, nperseg=1024)
        keep = (f >= 2) & (f <= 150)
        ax.plot(f[keep], 1000 * np.sqrt(p[keep]), color=COLOR[c], lw=1.6, label=c)
    ax.set_xlabel("Fréquence (Hz)")
    ax.set_ylabel("Vibration verticale (mg/√Hz)")
    ax.set_ylim(bottom=0)
    ax.set_title(f"180 tr/min, {t}", pad=24)
    ax.legend(ncols=3, loc="lower left", bbox_to_anchor=(0, 0.99))
    save(fig, "vibrations_spectre.png")


def main():
    for f in sorted(MES.glob("ia_*.csv")):
        df, name = pd.read_csv(f), f.stem[3:]
        if set(CLASSES) <= set(df.vraie):
            confusion(df, name)
        by_speed(df, name)
    vibrations()


if __name__ == "__main__":
    main()
