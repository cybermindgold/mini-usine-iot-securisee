# Mini-usine IoT sécurisée

Convoyeur miniature piloté par un ESP32-S3 (ESP-IDF + FreeRTOS), supervisé en MQTT sur TLS
mutuel, avec une IA embarquée qui reconnaît les défauts mécaniques et une détection
d'intrusion côté PC.

Projet individuel d'Abdoul Djalilou Compaoré, module Technologies IoT, ENSA Tétouan, 2026-2027.

![Maquette du convoyeur](docs/rapport/images/photo_maquette.jpg)

[Rapport de synthèse](docs/rapport/rapport_synthese.pdf) ·
[Rapport complet](docs/rapport/rapport_complet.pdf) ·
[Vidéo](docs/mini-usine.mp4)

## Résultats mesurés

| Essai | Résultat |
|---|---|
| Arrêt d'urgence jusqu'à la coupure du moteur | 25 ms |
| Fonctionnement continu | 8 h sans redémarrage |
| Commandes rejouées ou falsifiées | 4 sur 4 refusées |
| Faux capteurs | 5 sur 5 bloqués |
| Inondation de messages | détectée en 4,2 s |
| Précision de l'IA en conditions réelles | 73 à 80 % (objectif de 90 % non atteint) |

![Tableau de bord pendant une panne](docs/rapport/images/capture_grafana_panne.png)

## Architecture

```
 capteurs ─┐                         ┌─ Node-RED ── InfluxDB ── Grafana
 moteur  ──┤ ESP32-S3 ── mTLS 8883 ──┤     └──────── Telegram
 sécurité ─┘  (IA locale)  Mosquitto └─ IDS (Python)
```

- **Temps réel** (cœur 1) : sécurité 10 ms, capteurs 20 ms, régulation PID 50 ms.
- **IA** (cœur 0) : 1 s de vibrations à 500 Hz, courant et vitesse → `normal`, `balourd`,
  `surcharge`, d'où un indice de santé de 0 à 100. Sous 40, la machine passe en mode DEGRADE.
- **Sécurité** : certificats clients, droits par appareil (ACL), commandes signées
  HMAC-SHA256 avec anti-rejeu, IDS par règles et Isolation Forest.

L'arrêt d'urgence et les défauts sont traités sur la carte : ils ne dépendent ni du réseau,
ni de l'IA.

## 1. Prérequis

| Outil | Version utilisée | Rôle |
|---|---|---|
| ESP-IDF | 6.1.1 | compilation du firmware |
| Mosquitto | 2.1.4 | broker MQTT |
| Node.js / Node-RED | 22.20 / 5.0.10 | flux, commandes signées, alertes |
| InfluxDB | 2.10 | stockage des mesures |
| Grafana | – | tableau de bord |
| Python | 3.13 | collecte, IDS, attaques, tests |
| OpenSSL | 3.4 ou plus | création des certificats (option `-not_before`) |

Le projet a été développé sous Windows 11 ; les commandes ci-dessous sont en PowerShell, à
lancer depuis la racine du dépôt. Matériel et broches : `main/config.h`.

Certains scripts, `mosquitto.conf` et `flows.json` contiennent les chemins du poste d'origine
(`D:\...`) : les adapter à son installation.

## 2. Installation

### 2.1 Environnement Python

```powershell
python -m venv pc\.venv
pc\.venv\Scripts\python -m pip install -r pc\requirements.txt
```

### 2.2 Certificats

Ni les clés privées ni les certificats ne sont dans le dépôt. Dans un clone neuf, il faut donc
**créer toute la PKI** :

```powershell
powershell -ExecutionPolicy Bypass -File pc\pki\make-pki.ps1 -BrokerIP <IP_DU_PC> -OpenSSL <chemin\openssl.exe>
Copy-Item pc\pki\ca.crt     main\certs\ca.crt
Copy-Item pc\pki\conv01.crt main\certs\device.crt
Copy-Item pc\pki\conv01.key main\certs\device.key
```

Sauvegarder `pc\pki\ca.key` hors du
PC : sans elle, plus aucun certificat ne peut être ajouté. Si l'IP du PC change, relancer
`make-pki.ps1` avec la nouvelle IP : seul le certificat du broker est refait.

### 2.3 Secrets

```powershell
Copy-Item main\secrets.h.example main\secrets.h
```

Remplir `main\secrets.h` : Wi-Fi 2,4 GHz, `mqtts://<IP_DU_PC>:8883`, et une clé HMAC de 32
octets (`openssl rand -hex 32`). Créer ensuite deux variables d'environnement **utilisateur**
(Paramètres Windows → « Modifier les variables d'environnement pour votre compte ») :

| Variable | Valeur |
|---|---|
| `CMD_KEY` | la même clé que `CMD_KEY_HEX` dans `secrets.h` |
| `NODE_RED_CREDENTIAL_SECRET` | une phrase au choix ; chiffre le jeton InfluxDB de Node-RED |

### 2.4 Chemins à adapter

Ces fichiers contiennent les chemins absolus de l'installation d'origine :

| Fichier | À remplacer |
|---|---|
| `pc\mosquitto\mosquitto.conf` | `acl_file`, `cafile`, `certfile`, `keyfile`, `log_dest file` |
| `pc\nodered\flows.json` | chemins des certificats (nœud `cfg_tls`) |
| `pc\nodered\start-nodered.ps1` | chemins de `node-red.cmd` et du dossier de travail |
| `pc\ids\ids.py` | chemin du journal de Mosquitto |
| `pc\tests\*.ps1`, `pc\attacks\a3_spoof.py`, `a5_fake_broker.ps1` | chemins de Mosquitto et d'OpenSSL |

### 2.5 Firmware

Dans un terminal ESP-IDF :

```powershell
idf.py build
idf.py -p COM13 flash monitor
```

La première compilation télécharge les composants (`dependencies.lock` fige les versions) et
dure plus de dix minutes. Au premier démarrage, la carte doit être immobile : les décalages de
l'accéléromètre y sont mesurés.

### 2.6 Services

1. **Pare-feu** (PowerShell administrateur) :
   `New-NetFirewallRule -DisplayName "MQTT TLS 8883" -Direction Inbound -Protocol TCP -LocalPort 8883 -Action Allow -Profile Private`
2. **InfluxDB** (http://localhost:8086) : organisation `Mini_Usine`, bucket `Mesures`, un jeton
   en écriture pour Node-RED et un en lecture pour Grafana.
3. **Node-RED** (http://localhost:1880) : installer la palette `node-red-contrib-influxdb`,
   importer `pc\nodered\flows.json`, saisir le jeton dans le nœud InfluxDB.
4. **Grafana** (http://localhost:3000) : source InfluxDB en langage **Flux**, puis importer
   `pc\grafana\dashboard.json`.
5. **Telegram** (facultatif) : créer un bot avec @BotFather, lui écrire un message, puis lancer
   `pc\nodered\telegram-setup.ps1`. Redémarrer Node-RED ensuite.

## 3. Lancement

Dans cet ordre, chacun dans son terminal :

```powershell
influxd.exe
grafana.exe server --homepath <dossier_grafana>
mosquitto.exe -c pc\mosquitto\mosquitto.conf
powershell -ExecutionPolicy Bypass -File pc\nodered\start-nodered.ps1
pc\.venv\Scripts\python pc\ids\ids.py
```

Ne pas ajouter `-v` à Mosquitto : l'IDS lit son journal. `ids.py` a besoin du modèle produit
par la section 5.

**Démarrer la machine :** bouton START de Node-RED. Si le moteur est alimenté par une batterie
USB qui se met en veille, la réveiller juste avant, sinon la carte passe en ALARME « tension
trop basse ». Une alarme s'acquitte uniquement au bouton de la machine.

| État | Signification | Sortie |
|---|---|---|
| ARRET | relais ouvert | START |
| NORMAL | régulation à la consigne | STOP |
| DEGRADE | santé trop basse, vitesse limitée à 150 tr/min | STOP, puis START |
| ALARME | défaut ou arrêt d'urgence, relais ouvert | cause levée, puis acquittement local |

### Sujets MQTT

| Sujet | Contenu |
|---|---|
| `usine/<id>/telemetry` | vitesse, consigne, courant, tension, température (1/s) |
| `usine/<id>/health` | indice de santé, classe, probabilités (1/s) |
| `usine/<id>/state`, `status` | changement d'état ; en ligne ou non |
| `usine/<id>/alarm` | défauts, commandes refusées, alerte de santé |
| `usine/<id>/cmd` | commandes signées `start`, `stop`, `setpoint` (écrites par Node-RED seul) |
| `ids/alert` | alertes de l'IDS |

## 4. Modèle d'IA

L'export Edge Impulse est versionné dans `components\health_model\ei` : le firmware compile sans
réentraîner. Pour refaire le modèle (moniteur série fermé) :

```powershell
pc\.venv\Scripts\python pc\collect\collect.py --port COM13 --label normal --setpoint 180 --minutes 5
pc\.venv\Scripts\python pc\collect\split.py
```

Répéter pour chaque classe et chaque vitesse, importer `pc\collect\segments` dans Edge Impulse,
puis exporter en « C++ library », int8, et remplacer tout le dossier `ei`. Le code vérifie à la
compilation que les dimensions du modèle correspondent.

Pour mesurer le modèle en direct, sur une journée qui n'a pas servi à l'entraînement :

```powershell
pc\.venv\Scripts\python pc\tests\seance.py --label balourd --session j3 --minutes 3
```

## 5. Détection d'intrusion

```powershell
pc\.venv\Scripts\python pc\ids\ids.py --collect --minutes 60
pc\.venv\Scripts\python pc\ids\train_ids.py
pc\.venv\Scripts\python pc\ids\ids.py
```

La première commande enregistre du trafic **normal** : ne lancer aucune attaque pendant ce temps.

## 6. Tests et attaques de démonstration

À lancer uniquement sur le réseau du projet.

| Commande | Vérifie |
|---|---|
| `pc\tests\test-mtls.ps1` | refus sans certificat, droits par appareil |
| `pc\tests\test-hmac.ps1` | commandes non signées, modifiées ou rejouées |
| `pc\tests\surveille-mqtt.ps1` | coupures de télémétrie et reconnexions |
| `pc\attacks\a2_replay.py`, `a3_spoof.py` | rejeu, usurpation |
| `pc\attacks\a4_flood.py`, `a6_fake_telemetry.py` | inondation, mesures incohérentes (IDS lancé) |
| `pc\attacks\a5_fake_broker.ps1` | faux broker (arrêter le vrai avant) |

Résultats et preuves : `docs\attaques`, dont l'analyse `STRIDE.md`. Mesures : `docs\mesures`.

## 7. Organisation du dépôt

| Dossier | Contenu |
|---|---|
| `main` | firmware : tâches FreeRTOS, réseau, sécurité, écran |
| `components\pid`, `components\health_model` | régulateur PID, modèle d'IA et son pont C |
| `pc\mosquitto`, `nodered`, `grafana`, `pki` | supervision et certificats |
| `pc\collect`, `ids`, `attacks`, `tests` | données, IDS, attaques, essais |
| `docs` | rapports, preuves, mesures, vidéo |

## 8. Limites connues

- Les mesures prises pendant une coupure réseau sont perdues (pas de mémoire tampon).
- Un balourd faible n'est pas détecté : la masse et sa position comptent.
- La flash n'est pas chiffrée et les clés y sont lisibles avec un accès physique à la carte.
- Le capteur de vitesse ne donne pas le sens de rotation.
