"""Entraine un Isolation Forest par client sur le trafic normal (lot 6, etape 6.3).

Un modele par client : nodered n'envoie que quelques commandes et conv01 deux messages par
seconde ; melanges, l'un paraitrait toujours anormal a cote de l'autre.

Un bloc de 5 min sur 5 (20 %) ne sert pas a l'entrainement : il donne une premiere estimation
des fausses alertes (la vraie est T6.2, sur un autre jour). Des blocs repartis sur tout le fichier,
et non les 20 % de la fin, pour que chaque mode (moteur arrete, moteur en marche) soit appris.
"""
import joblib
import pandas as pd
from sklearn.ensemble import IsolationForest

from ids import ANOMALY_WINDOWS, FEATURES, MODEL, NORMAL_CSV, WINDOW_S

BLOC = 30         # 30 fenetres de 10 s = 5 min
MARGE = 0.02      # en plus de contamination : une fenetre doit etre nettement anormale

df = pd.read_csv(NORMAL_CSV)
out = {}
for who, d in df.groupby("client"):
    if len(d) < 60:
        print(f"{who} : {len(d)} fenetres seulement, pas de modele (regles seules)")
        continue
    bloc = (pd.Series(range(len(d)), index=d.index) // BLOC) % 5 == 4
    train, test = d.loc[~bloc, FEATURES], d.loc[bloc, FEATURES]
    cols = [c for c in FEATURES if train[c].nunique() > 1]     # une colonne constante n'apprend rien
    if not cols:
        print(f"{who} : trafic constant, pas de modele (regles seules)")
        continue
    m = IsolationForest(n_estimators=200, contamination=0.01, random_state=0).fit(train[cols])
    seuil = -MARGE
    bad = m.decision_function(test[cols]) < seuil
    runs = sum(bad[i - ANOMALY_WINDOWS + 1: i + 1].all() for i in range(ANOMALY_WINDOWS - 1, len(bad)))
    out[who] = {"model": m, "cols": cols, "seuil": seuil, "max_msg": int(d["n_msg"].max())}
    print(f"{who} : {len(train)} fenetres de {WINDOW_S} s, colonnes {cols}, "
          f"debit max {out[who]['max_msg']} ; sur {len(test)} fenetres gardees a part : "
          f"{bad.sum()} anormales, {runs} alertes")
joblib.dump(out, MODEL)
print(f"-> {MODEL}")
