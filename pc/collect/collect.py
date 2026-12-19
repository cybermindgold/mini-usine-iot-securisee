"""
Collecte des vibrations pour l'entrainement du modele (lot 5, etape 5.2).

Usage (moniteur ESP-IDF FERME, il occupe le port) :
    pc\\.venv\\Scripts\\python pc\\collect\\collect.py --port COM13 --label normal --minutes 5

Envoie « collect 1 » a l'ESP32, recoit tous les echantillons a 500 Hz, verifie chaque ligne
(somme de controle + continuite des numeros), et ecrit un CSV au format accepte par
Edge Impulse (« CSV Wizard ») :
    timestamp,ax,ay,az,current_ma,speed_rpm      (timestamp en ms, accelerations en g)
dans pc/collect/data/<label>/<label>_<rpm>rpm_<date>.csv

Format recu (voir main/collect.c) :
    V,<numero du 1er echantillon>,<n>,<mA>,<tr/min>,<hex>,<cs>
"""
import argparse
import datetime as dt
import pathlib
import sys
import time

import serial  # pyserial

LSB_G = 16384.0
RATE_HZ = 500


def parse_line(line):
    """Renvoie (premier, [(x, y, z) en int16], mA, rpm) ou None si la ligne est abimee."""
    parts = line.split(",")
    if len(parts) != 7 or parts[0] != "V":
        return None
    try:
        first, n = int(parts[1]), int(parts[2])
        ma, rpm = float(parts[3]), float(parts[4])
        raw = bytes.fromhex(parts[5])
        cs = int(parts[6], 16)
    except ValueError:
        return None
    if len(raw) != 6 * n or sum(raw) % 256 != cs:
        return None
    samples = []
    for i in range(n):
        x, y, z = (int.from_bytes(raw[6 * i + 2 * a: 6 * i + 2 * a + 2], "big", signed=True)
                   for a in range(3))
        samples.append((x, y, z))
    return first, samples, ma, rpm


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("--port", default="COM13")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--label", required=True,
                    help="classe : normal, surcharge, balourd, desserrage")
    ap.add_argument("--minutes", type=float, default=5.0)
    ap.add_argument("--note", default="", help="texte libre ajoute au journal (position de la masse...)")
    ap.add_argument("--out", default=str(pathlib.Path(__file__).parent / "data"))
    args = ap.parse_args()

    # DTR/RTS a False AVANT l'ouverture : sinon le circuit de reset automatique de la carte
    # redemarre l'ESP32 (qui repartirait en ARRET).
    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = args.port, args.baud, 0.5
    ser.dtr = ser.rts = False
    try:
        ser.open()
    except serial.SerialException as e:
        sys.exit(f"Port {args.port} indisponible ({e}). Le moniteur ESP-IDF est-il ferme ?")

    ser.reset_input_buffer()
    ser.write(b"\ncollect 1\n")

    duration = args.minutes * 60.0
    rows, lost, bad, expected = [], 0, 0, None
    rpm_sum, rpm_n = 0.0, 0
    t_start = time.monotonic()
    last_print = t_start
    started = False
    print(f"Collecte « {args.label} » pendant {args.minutes:g} min... (Ctrl+C pour arreter)")
    try:
        while time.monotonic() - t_start < duration:
            line = ser.readline().decode("ascii", errors="replace").strip()
            if not line:
                if not started and time.monotonic() - t_start > 3:
                    ser.write(b"\ncollect 1\n")       # relance si la 1re commande s'est perdue
                    t_start = time.monotonic()
                continue
            if line.startswith("#"):
                print("  ESP32 :", line)
                if line.startswith("#COLLECT ON"):
                    started = True
                    t_start = time.monotonic()
                elif line.startswith("#LOST"):
                    lost = int(line.split()[1])
                continue
            if not line.startswith("V,"):
                continue                               # journal ESP-IDF melange : ignore
            p = parse_line(line)
            if p is None:
                bad += 1
                continue
            first, samples, ma, rpm = p
            if expected is None:
                expected = first
            if first != expected:                     # trou : echantillons perdus en route
                lost += first - expected
            expected = first + len(samples)
            for (x, y, z) in samples:
                rows.append((first, x, y, z, ma, rpm))
                first += 1
            rpm_sum += rpm
            rpm_n += 1
            now = time.monotonic()
            if now - last_print >= 10:
                last_print = now
                el = now - t_start
                print(f"  {el:5.0f} s | {len(rows):7d} echantillons ({len(rows) / max(el, 1e-3):.0f}/s)"
                      f" | {rpm:5.0f} tr/min {ma:5.0f} mA | perdus {lost} | lignes abimees {bad}")
    except KeyboardInterrupt:
        print("\nArret demande.")
    finally:
        ser.write(b"\ncollect 0\n")
        time.sleep(0.3)
        ser.close()

    if not rows:
        sys.exit("Aucun echantillon recu. Carte flashee avec le mode collecte ? Bon port ?")

    rpm_mean = rpm_sum / max(rpm_n, 1)
    stamp = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
    folder = pathlib.Path(args.out) / args.label
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / f"{args.label}_{round(rpm_mean / 10) * 10:03d}rpm_{stamp}.csv"
    n0 = rows[0][0]
    with open(path, "w", newline="") as f:
        f.write("timestamp,ax,ay,az,current_ma,speed_rpm\n")
        for (k, x, y, z, ma, rpm) in rows:
            f.write(f"{(k - n0) * 1000 // RATE_HZ},{x / LSB_G:.5f},{y / LSB_G:.5f},{z / LSB_G:.5f},"
                    f"{ma:.1f},{rpm:.1f}\n")

    dur = len(rows) / RATE_HZ
    total = len(rows) + lost
    print(f"\n{path}\n  {len(rows)} echantillons = {dur:.1f} s, vitesse moyenne {rpm_mean:.0f} tr/min,"
          f" perdus {lost} ({100 * lost / max(total, 1):.2f} %), lignes abimees {bad}")
    with open(pathlib.Path(args.out) / "journal.txt", "a", encoding="utf-8") as j:
        j.write(f"{stamp} {args.label} {rpm_mean:.0f}rpm {dur:.0f}s perdus={lost} "
                f"fichier={path.name} {args.note}\n")


if __name__ == "__main__":
    main()
