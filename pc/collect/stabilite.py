"""Verifie qu'un enregistrement est regulier : vibration, courant et vitesse par tranche de 10 s.

Usage : pc\\.venv\\Scripts\\python pc\\collect\\stabilite.py pc\\collect\\data\\j2\\surcharge

Une tranche tres differente de la mediane du fichier (piece qui bouge, main sur la machine)
est signalee Â« <-- Â» : la regarder avant d'utiliser le fichier pour l'entrainement.
"""
import pathlib
import sys

import pandas as pd

for f in sorted(pathlib.Path(sys.argv[1]).rglob("*.csv")):
    d = pd.read_csv(f)
    s = d["timestamp"] // 1000
    w = d.groupby(s).agg(z=("az", "std"), ma=("current_ma", "mean"), ma_sd=("current_ma", "std"),
                         rpm=("speed_rpm", "mean"))
    w = w.iloc[: len(w) // 10 * 10]              # derniere tranche incomplete : ignoree
    t = w.groupby(w.index // 10).median()
    med = t.median()
    print(f"\n{f.name} : Z {med.z:.3f} g, {med.ma:.0f} mA")
    for i, r in t.iterrows():
        far = abs(r.z / med.z - 1) > 0.25 or abs(r.ma / med.ma - 1) > 0.2
        print(f"  {10 * i:4d} s  Z {r.z:.3f} g  {r.ma:4.0f} mA (+-{r.ma_sd:3.0f})  {r.rpm:4.0f} tr/min{'  <--' if far else ''}")
