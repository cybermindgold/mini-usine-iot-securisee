"""Decoupe les enregistrements de 5 min (pc/collect/data/<classe>/*.csv) en segments de 10 s
pour Edge Impulse (pc/collect/segments/<classe>/<classe>.<fichier>_sNN.csv).

Pourquoi : Edge Impulse repartit les ECHANTILLONS (fichiers) entre entrainement et test.
Avec 3 fichiers de 5 min par classe, pas de repartition 80/20 possible. Avec 30 segments
par fichier, il tire 20 % des segments au hasard. Les fenetres de 1 s (pas de 500 ms)
sont decoupees a l'interieur d'un segment et ne le traversent jamais : une fenetre de test
ne recouvre pas une fenetre d'entrainement (pas de fuite de donnees).

Option --session j2 : lit data/j2/<classe>/ et ecrit segments/j2/<classe>/ (enregistrements
d'un autre jour, a garder separes : ils servent d'abord de test, T5.5).

Le nom commence par "<classe>." : Edge Impulse en deduit le label a l'import.
"""
import argparse
import pathlib

import pandas as pd

DATA = pathlib.Path(__file__).parent / "data"
OUT = pathlib.Path(__file__).parent / "segments"
SEG_MS = 10_000          # duree d'un segment
PERIOD_MS = 2            # 500 Hz
MIN_ROWS = SEG_MS // PERIOD_MS - 10   # tolere quelques echantillons manquants
CLASSES = ("normal", "balourd", "surcharge")   # data/essai/ (tests du mode collecte) exclu


def main():
    ap = argparse.ArgumentParser(description="Decoupe les enregistrements en segments de 10 s")
    ap.add_argument("--session", default="", help="sous-dossier de data/ (ex. j2)")
    args = ap.parse_args()
    data, out = DATA / args.session, OUT / args.session
    total = 0
    for csv in sorted(data.glob("*/*.csv")):
        label = csv.parent.name
        if label not in CLASSES:
            continue
        df = pd.read_csv(csv, comment="#")
        seg = df["timestamp"] // SEG_MS                 # numero de segment de chaque ligne
        n_ok = 0
        for n, part in df.groupby(seg):
            if len(part) < MIN_ROWS:                    # dernier morceau incomplet
                continue
            part = part.copy()
            part["timestamp"] -= part["timestamp"].iloc[0]   # chaque segment repart de 0
            dest = out / label / f"{label}.{csv.stem}_s{n:02d}.csv"
            dest.parent.mkdir(parents=True, exist_ok=True)
            part.to_csv(dest, index=False)
            n_ok += 1
        total += n_ok
        print(f"{csv.name:45s} {len(df):7d} lignes -> {n_ok} segments")
    print(f"total : {total} segments dans {out}")


if __name__ == "__main__":
    main()
