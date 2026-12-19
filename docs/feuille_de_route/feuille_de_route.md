# Mini-usine connectée : feuille de route en 7 lots (2 semaines)

Dec 6, 2026 · @Cédric

## Le plan en bref

Le projet tient en 14 jours (du 7 au 20 décembre 2026) si l'on garde le cœur défini par la fiche (section 2.3) et que l'on retire les bonus. Chaque lot se termine par des tests chiffrés ; on ne passe au lot suivant que lorsqu'ils sont tous verts.

**Point de départ (déjà validé le 6 décembre)** : ESP-IDF v6.1.1 installé sur D:, carte ESP32-S3-N16R8 flashée sur COM13, squelette du projet en place (6 tâches FreeRTOS, machine à états, plan de câblage, flash 16 Mo, PSRAM octale, partitions de l'annexe A.3), convoyeur construit, tous les composants disponibles.

| Décision | Contenu | Raison |
| --- | --- | --- |
| **Gardé** | Capteurs, PID, tâche de sécurité, MQTT sur TLS avec mTLS et ACL, commandes signées anti-rejeu, TinyML sur la puce, indice de santé, dashboard Grafana, attaques A1 à A4 et A6 | C'est le cœur « Indispensable » de la fiche : systèmes embarqués + IA + cybersécurité |
| **Simplifié** | IDS : règles de débit + Isolation Forest de base. Telegram via un simple appel HTTP | Souhaitable, mais réalisable en une journée |
| **Remplacé** | Docker → installations Windows directes sur D: | C: n'a plus que 1,6 Go libres ; Docker Desktop et WSL2 en demandent plusieurs |
| **Remplacé** | Nœud B → scripts Python d'attaque sur le PC | Même démonstration (rejeu, usurpation), sans second firmware |
| **Coupé** | OTA signé, Secure Boot v2, Flash Encryption, autoencodeur, attaques A5, A7, A8 | Bonus de la fiche ; Secure Boot brûle des eFuses de façon irréversible. Ils sont présentés en théorie dans le rapport (STRIDE, contre-mesures) |

**Règle de validation d'un lot** : tous ses tests passent, le résultat est noté dans le journal de bord (valeur mesurée, capture d'écran), et un commit Git marque le lot (`lot1: capteurs validés`). Si un lot déborde d'une demi-journée, on applique la règle de repli de la fiche : on retire d'abord un élément « Simplifié », jamais le cœur.

## Planning des 14 jours

&#91;embedded content: planning · 7 lots du 7 au 20 décembre\]

Les lots s'enchaînent sans chevauchement : chacun s'appuie sur le précédent (pas de MQTT sans capteurs, pas de mTLS sans chaîne MQTT qui marche, pas d'IA sans données propres). Le lot 5 a trois jours parce que c'est le plus incertain ; le lot 7 garde deux jours entiers pour mesurer, rédiger et répéter la démonstration du 20 décembre.

## Architecture et structure du dépôt

Le dépôt suit une règle simple : **un dossier par responsabilité, un fichier par tâche FreeRTOS**. Ainsi, chaque section du rapport (tâches, sécurité, IA, réseau) correspond à un fichier précis, et un lecteur retrouve le code d'une fonction de la fiche sans chercher.

### Arborescence cible (en fin de projet)

```text
Projet/                      ← dépôt Git ET projet ESP-IDF (CMakeLists.txt à la racine)
├── CMakeLists.txt           ← nom du projet
├── sdkconfig.defaults       ← flash 16 Mo, PSRAM octale, partitions, tick 1 kHz
├── partitions.csv           ← table de l'annexe A.3
├── main/                    ← l'application : logique propre à la mini-usine
│   ├── main.c               ← démarrage, création des 6 tâches
│   ├── config.h             ← SEULE source des broches et paramètres des tâches
│   ├── app_state.c/.h       ← machine à états ARRÊT / NORMAL / DÉGRADÉ / ALARME
│   ├── shared.c/.h          ← données partagées entre tâches (files, mutex I2C)
│   ├── safety.c             ← safety_task
│   ├── sensors.c            ← sensor_task
│   ├── control.c            ← control_task
│   ├── ai.c                 ← ai_task
│   ├── net.c                ← net_task
│   ├── display.c            ← display_task
│   └── idf_component.yml    ← bibliothèques du registre (mqtt, cjson, esp-dsp…)
├── components/              ← pilotes et briques réutilisables, sans tâche FreeRTOS
│   ├── mpu6050/  ina226/  pid/  secure_cmd/  health_model/
├── pc/                      ← tout ce qui tourne sur le PC
│   ├── pki/                 ← scripts OpenSSL (les clés .key sont exclues de Git)
│   ├── mosquitto/           ← mosquitto.conf, fichier acl
│   ├── nodered/             ← flows.json exporté
│   ├── grafana/             ← dashboard.json exporté
│   ├── collect/  ml/  ids/  attacks/   ← scripts Python
├── data/                    ← jeux de données CSV étiquetés
└── docs/                    ← journal de bord, mesures, photos, rapport
```

### Pourquoi cette structure

- **`main/` contre `components/`** : `main/` contient ce qui est propre à cette machine (états, tâches, choix de seuils). `components/` contient des pilotes qui ne savent rien de la mini-usine : `mpu6050` lit un accéléromètre, `pid` calcule une commande. On peut les tester seuls et les réutiliser dans un autre projet. ESP-IDF compile automatiquement tout sous-dossier de `components/` qui possède un `CMakeLists.txt`.
- **`config.h` unique** : toutes les broches du plan de câblage (section 4.3 de la fiche) sont définies à un seul endroit. Changer une broche = modifier une ligne, sans risque d'oubli.
- **Une tâche par fichier** : le découpage reprend le tableau 5.2 de la fiche (cœur, priorité, période). La tâche de sécurité ne dépend d'aucun autre fichier que `app_state` : c'est ce qui garantit qu'elle n'est jamais bloquée par le réseau ou l'IA.
- **Communication entre tâches** : jamais de variable globale modifiée par deux tâches sans protection. On utilise des **files** (queues) pour les mesures, un **mutex** pour le bus I2C partagé, et `app_state` (section critique) pour l'état. Ces objets sont créés dans `shared.c`.
- **`pc/` versionné** : la configuration de Mosquitto, les flux Node-RED et le dashboard Grafana sont exportés en fichiers texte dans Git. Une autre personne peut donc reconstruire toute la partie serveur, pas seulement le firmware.
- **Secrets hors de Git** : le `.gitignore` exclut `*.key`, `*.pem` et `secrets.h` (mot de passe Wi-Fi, clé HMAC). La fiche l'exige (section 2.2) ; un fichier `secrets.example.h` montre le format attendu.

### Circulation des données entre les tâches

1. `sensor_task` lit le MPU6050 (FIFO) toutes les 20 ms et pousse les échantillons dans une file vers `ai_task`.
2. `sensor_task` met aussi à jour un instantané (courant, tension, température) protégé par mutex.
3. `control_task` lit l'encodeur, calcule le PID et pilote le PWM, en respectant l'état (50 % en DÉGRADÉ, 0 en ARRÊT/ALARME).
4. `ai_task` calcule les caractéristiques, l'inférence et l'indice de santé, puis demande un changement d'état si nécessaire.
5. `net_task` publie l'instantané et le résultat IA chaque seconde, et vérifie les commandes reçues avant de les appliquer.
6. `safety_task` surveille en permanence et coupe tout, quoi qu'en pensent les autres tâches.

&#91;embedded content: architecture · 6 tâches sur 2 cœurs, 5 services PC\]

Les trois tâches du cœur 1 ne dépendent pas du réseau : si le Wi-Fi ou le PC tombe, la machine continue de réguler et de se protéger. Les tâches s'échangent les mesures par la boîte aux lettres remplie par `sensor_task`, et seule `net_task` parle au PC, en MQTT sur TLS mutuel.

## Environnement PC : ce qu'il faut installer

Tous les outils serveur s'installent dans **`D:\IoT`**, sans Docker : C: n'a plus que 1,6 Go libres, et Docker Desktop avec WSL2 en consomme plusieurs. Le résultat est équivalent à la fiche (mêmes logiciels, mêmes ports) ; on le justifie en une phrase dans le rapport.

| Outil | Rôle dans le projet | Où le trouver | Installé ? | Lot |
| --- | --- | --- | --- | --- |
| ESP-IDF v6.1.1 + VS Code | Firmware de l'ESP32 | déjà en place | Oui (`D:\Espressif`) | — |
| Git + OpenSSL | Versions du code ; création des certificats | OpenSSL est fourni avec Git : `D:\Git\usr\bin\openssl.exe` | Oui | 4 |
| Node.js 22 | Fait tourner Node-RED | [nodejs.org](https://nodejs.org) | Oui (v22.20.0) | 3 |
| Mosquitto 2.x | Broker MQTT | [mosquitto.org/download](https://mosquitto.org/download/) | Non | 3 |
| MQTT Explorer | Voir les messages MQTT en direct | [mqtt-explorer.com](https://mqtt-explorer.com) | Non | 3 |
| Node-RED | Reçoit les messages, les range dans InfluxDB | [nodered.org](https://nodered.org/docs/getting-started/windows) | Non | 3 |
| InfluxDB 2.7 OSS | Base de données des mesures | [portal.influxdata.com/downloads](https://portal.influxdata.com/downloads/) | Non | 3 |
| Grafana OSS | Tableau de bord | [grafana.com/grafana/download](https://grafana.com/grafana/download?platform=windows) | Non | 3 |
| Python 3.13 + bibliothèques | Collecte, IDS, scripts d'attaque | déjà en place ; bibliothèques via `pip` | Python oui, bibliothèques non | 3, 5, 6 |
| Wireshark | Prouver que le trafic est chiffré (A1) | [wireshark.org](https://www.wireshark.org/download.html) | Non | 4 |
| Edge Impulse (compte web) | Entraîner et exporter le modèle d'IA | [studio.edgeimpulse.com](https://studio.edgeimpulse.com) | Non | 5 |

### Installation pas à pas

Avant tout : créer le dossier et noter l'adresse IP du PC (elle sert aux certificats et à l'ESP32).

```powershell
New-Item -ItemType Directory -Force D:\IoT
ipconfig
```

Noter la ligne **Adresse IPv4** de la carte Wi-Fi (par exemple `192.168.1.50`). Si possible, fixer cette adresse dans la box (réservation DHCP), sinon les certificats et la configuration de l'ESP32 seront à refaire quand elle change.

**Étape 1 — Mosquitto.** Télécharger `mosquitto-2.x-install-windows-x64.exe`, choisir le dossier `D:\IoT\mosquitto`, décocher « Service » (on le lance à la main pour voir les journaux). Tester avec `D:\IoT\mosquitto\mosquitto.exe -v`. Au premier lancement, Windows demande l'accès réseau : autoriser sur **réseau privé**.

**Étape 2 — MQTT Explorer.** Installer la version Windows dans `D:\IoT\mqtt-explorer`.

**Étape 3 — Node-RED.** Rediriger d'abord npm vers D:, puis installer et lancer :

```powershell
npm config set prefix D:\IoT\npm
npm config set cache D:\IoT\npm-cache
npm install -g --unsafe-perm node-red
D:\IoT\npm\node-red.cmd --userDir D:\IoT\node-red
```

Ajouter `D:\IoT\npm` au PATH utilisateur pour taper simplement `node-red`. Interface : http://localhost:1880. Dans *Manage palette*, installer `node-red-contrib-influxdb`.

**Étape 4 — InfluxDB 2.7.** Télécharger l'archive Windows, l'extraire dans `D:\IoT\influxdb`, puis lancer en forçant les données sur D: :

```powershell
D:\IoT\influxdb\influxd.exe --bolt-path D:\IoT\influxdb\data\influxd.bolt --engine-path D:\IoT\influxdb\data\engine
```

Ouvrir http://localhost:8086, créer l'organisation `usine`, le bucket `mesures`, et copier le **jeton (token)** d'accès. La version 2.7 est choisie plutôt que la 3 parce que son intégration avec Node-RED et Grafana est la plus documentée.

**Étape 5 — Grafana.** Télécharger l'archive « Standalone Windows Binaries », l'extraire dans `D:\IoT\grafana`, lancer `bin\grafana-server.exe` (ou `bin\grafana.exe server` selon la version). Ouvrir http://localhost:3000, identifiant `admin` / `admin`.

**Étape 6 — Python.** Créer un environnement dédié dans le projet (exclu de Git) et garder le cache pip sur D: :

```powershell
$env:PIP_CACHE_DIR = "D:\IoT\pip-cache"
python -m venv pc\.venv
pc\.venv\Scripts\Activate.ps1
pip install paho-mqtt pandas numpy scikit-learn matplotlib requests pyserial
```

**Étape 7 — Wireshark.** Installer dans `D:\IoT\wireshark`, avec **Npcap** (proposé par l'installeur).

**Étape 8 — Edge Impulse.** Créer un compte gratuit, puis un projet « mini-usine ». Rien à installer : l'entraînement se fait dans le navigateur.

**Test de l'environnement (fin du J1).**

| Test | Commande / action | Résultat attendu |
| --- | --- | --- |
| Broker vivant | Terminal 1 : `mosquitto.exe -v` ; terminal 2 : `mosquitto_sub -t test` ; terminal 3 : `mosquitto_pub -t test -m ok` | `ok` s'affiche dans le terminal 2 |
| Node-RED | Ouvrir http://localhost:1880 | Éditeur de flux visible |
| InfluxDB | Ouvrir http://localhost:8086 | Bucket `mesures` créé |
| Grafana | Ouvrir http://localhost:3000 | Connexion admin OK |
| Python | `python -c "import sklearn, paho.mqtt"` | Aucune erreur |
| Espace disque | `Get-PSDrive C` | C: n'a pas perdu plus de 100 Mo |

### Bibliothèques côté ESP32

Dans ESP-IDF v6, plusieurs bibliothèques ne sont plus fournies d'office : elles viennent du **registre de composants** ([components.espressif.com](https://components.espressif.com)). On les déclare une fois, ESP-IDF les télécharge à la compilation suivante (`idf.py reconfigure`).

| Composant | Commande | Lot |
| --- | --- | --- |
| 1-Wire + DS18B20 | `idf.py add-dependency "espressif/ds18b20^0.1.0"` | 1 |
| MQTT | `idf.py add-dependency "espressif/mqtt^1.0.0"` | 3 |
| JSON | `idf.py add-dependency "espressif/cjson^1.7.19"` | 3 |
| FFT et DSP | `idf.py add-dependency "espressif/esp-dsp"` | 5 |

Déjà inclus dans ESP-IDF : pilotes I2C (`driver/i2c_master.h`), PCNT (`driver/pulse_cnt.h`), LEDC (`driver/ledc.h`), écran SSD1306 (`esp_lcd_panel_ssd1306.h`), Wi-Fi, NVS, SNTP, Mbed TLS. Les numéros de version exacts sont à confirmer sur la page de chaque composant au moment de l'ajout.

## Lot 1 — Capteurs (J1–J2, 7–8 décembre)

**Objectif.** La tâche `sensor_task` lit tous les capteurs toutes les 20 ms (50 Hz) et dépose une mesure complète dans une « boîte aux lettres » que les autres tâches consultent.

**Pourquoi en premier.** Tout le reste en dépend : la régulation (lot 2) a besoin de la vitesse, le tableau de bord (lot 3) de valeurs à afficher, et l'IA (lot 5) de données propres. Un capteur faux découvert au lot 5 coûterait toute la collecte.

### Notions à comprendre

- **I2C** : bus à 2 fils (SDA données, SCL horloge) partagé par plusieurs puces. Chaque puce a une **adresse** sur 7 bits (MPU6050 `0x68`, INA226 `0x40`, OLED `0x3C`). Le bus a besoin de résistances de rappel (pull-up) de 4,7 kΩ vers 3,3 V ; la plupart des modules les ont déjà. On parle à une puce en écrivant le numéro d'un **registre** puis en lisant ou écrivant sa valeur.
- **Nouveau pilote I2C d'ESP-IDF** (`driver/i2c_master.h`) : on crée un bus (`i2c_new_master_bus`), on y ajoute chaque puce (`i2c_master_bus_add_device`), puis on lit avec `i2c_master_transmit_receive`. L'ancien pilote `driver/i2c.h` est obsolète : ne pas copier d'exemples qui l'utilisent.
- **1-Wire** : bus à un seul fil pour le DS18B20. Une conversion de température à 12 bits prend **750 ms** : on ne la lit donc pas toutes les 20 ms mais une fois par seconde.
- **PCNT (Pulse Counter)** : périphérique matériel de l'ESP32 qui compte les impulsions du codeur sans occuper le processeur. Vitesse (tr/min) = impulsions comptées ÷ impulsions par tour ÷ durée × 60.
- **Valeur efficace (RMS)** : mesure de l'intensité d'une vibration sur une fenêtre de temps. RMS = racine de la moyenne des carrés des écarts. On retire la gravité (1 g) avant le calcul.
- **Boîte aux lettres FreeRTOS** : une file d'attente de longueur 1 écrite avec `xQueueOverwrite` et lue avec `xQueuePeek`. Le lecteur a toujours la dernière mesure, sans verrou à gérer : c'est plus simple et plus sûr qu'une variable globale protégée par un mutex.

### Bibliothèques

| Besoin | Solution | Source / installation |
| --- | --- | --- |
| I2C | `driver/i2c_master.h` | inclus dans ESP-IDF |
| MPU6050 | pilote maison dans `components/mpu6050` | datasheet et carte des registres sur [invensense.tdk.com](https://invensense.tdk.com) |
| INA226 | pilote maison dans `components/ina226` | datasheet sur [ti.com/product/INA226](https://www.ti.com/product/INA226) |
| DS18B20 | `espressif/ds18b20` (tire `espressif/onewire_bus`) | `idf.py add-dependency "espressif/ds18b20^0.1.0"` puis `idf.py reconfigure` |
| Codeur | `driver/pulse_cnt.h` | inclus dans ESP-IDF |

**Pourquoi écrire soi-même les pilotes MPU6050 et INA226 ?** Chacun ne demande que trois ou quatre registres, et les composants tiers du registre visent souvent l'ancien pilote I2C. Écrire 80 lignes que l'on comprend vaut mieux qu'importer 800 lignes que l'on ne peut pas déboguer, et le rapport peut les expliquer. Chaque pilote est un **composant** séparé (dossier `components/`) pour pouvoir le tester seul et le réutiliser. Création :

```powershell
idf.py create-component -C components mpu6050
idf.py create-component -C components ina226
```

Puis dans `main/CMakeLists.txt`, ajouter `REQUIRES mpu6050 ina226` à `idf_component_register`.

### Sous-étapes

**1.1 — Câblage et scan du bus I2C.** Brancher les trois modules I2C sur SDA = GPIO 8, SCL = GPIO 9, 3,3 V et GND. Écrire dans `sensors.c` une fonction de démarrage qui crée le bus à 400 kHz puis appelle `i2c_master_probe` pour chaque adresse de `0x08` à `0x77` et affiche celles qui répondent.

```c
i2c_master_bus_config_t bus_cfg = {
    .i2c_port = I2C_NUM_0,
    .sda_io_num = PIN_I2C_SDA,
    .scl_io_num = PIN_I2C_SCL,
    .clk_source = I2C_CLK_SRC_DEFAULT,
    .glitch_ignore_cnt = 7,
    .flags.enable_internal_pullup = true,
};
i2c_master_bus_handle_t bus;
ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));
for (uint8_t a = 0x08; a < 0x78; a++) {
    if (i2c_master_probe(bus, a, 50) == ESP_OK) ESP_LOGI(TAG, "I2C 0x%02X", a);
}
```

**1.2 — MPU6050 : réveil et identité.** Écrire `0x00` dans le registre `PWR_MGMT_1` (`0x6B`) pour sortir la puce du sommeil, lire `WHO_AM_I` (`0x75`), régler `ACCEL_CONFIG` (`0x1C`) à ±2 g (`0x00`), soit 16 384 unités par g.

**1.3 — MPU6050 : lecture.** Lire 6 octets à partir de `ACCEL_XOUT_H` (`0x3B`). Chaque axe est un entier signé de 16 bits, **octet de poids fort en premier** : `int16_t ax = (buf[0] << 8) | buf[1];`. Convertir en g en divisant par 16 384.

**1.4 — Indicateur de vibration.** Dans `sensor_task`, garder les 50 dernières normes d'accélération (1 seconde), soustraire 1 g, calculer le RMS. C'est la grandeur que l'IA utilisera au lot 5.

**1.5 — INA226.** Vérifier l'identité (registre `0xFE` doit valoir `0x5449`). Lire la résistance de shunt sur le module (souvent marquée `R100` = 0,1 Ω). Écrire la calibration `CAL = 0,00512 ÷ (pas de courant × R_shunt)` dans le registre `0x05` : avec un pas de 1 mA et 0,1 Ω, CAL = 51. Lire la tension bus (registre `0x02`, 1,25 mV par unité) et le courant (registre `0x04`, 1 mA par unité).

**1.6 — DS18B20.** Ajouter le composant, initialiser le bus 1-Wire sur GPIO 10 (résistance de 4,7 kΩ entre données et 3,3 V obligatoire), lancer une conversion, et ne lire le résultat qu'une itération sur 50 (toutes les secondes).

**1.7 — Codeur avec PCNT.** Créer une unité PCNT sur GPIO 11 qui compte les fronts montants. Toutes les 20 ms, lire le compteur, le remettre à zéro, en déduire la vitesse. Mesurer d'abord le nombre d'impulsions par tour à la main (voir les tests).

**1.8 — Intégration dans `sensor_task`.** Créer `shared.h` avec la structure commune et la boîte aux lettres :

```c
typedef struct {
    int64_t t_us;          // horodatage esp_timer_get_time()
    float   vib_rms_g;     // vibration RMS sur 1 s
    float   ax, ay, az;    // accélération en g
    float   current_ma, bus_v;
    float   temp_c;
    float   speed_rpm;
} sensor_data_t;

extern QueueHandle_t g_sensor_mbox;   // longueur 1, xQueueOverwrite / xQueuePeek
```

La boucle utilise `vTaskDelayUntil` (période exacte de 20 ms, même si la lecture prend un temps variable), et affiche une ligne de résumé toutes les secondes.

### Tests de validation du lot 1

| # | Test | Méthode | Attendu |
| --- | --- | --- | --- |
| T1.1 | Scan I2C | Moniteur série au démarrage | Exactement `0x3C`, `0x40`, `0x68` |
| T1.2 | Identité MPU6050 | Lire `WHO_AM_I` | `0x68` |
| T1.3 | Gravité | Carte posée à plat, immobile | az entre 0,95 et 1,05 g ; ax, ay entre −0,05 et 0,05 g |
| T1.4 | Axes | Basculer la carte de 90° sur chaque côté | Le 1 g passe sur l'axe attendu, signe cohérent |
| T1.5 | Vibration | Moteur arrêté, puis convoyeur en marche, puis tapoter le support | RMS < 0,02 g arrêté ; nettement plus haut en marche ; pic quand on tapote. Noter les trois valeurs dans le journal |
| T1.6 | Identité INA226 | Lire `0xFE` | `0x5449` |
| T1.7 | Tension | Comparer avec un multimètre | Écart < 2 % |
| T1.8 | Courant | Multimètre en série, moteur en marche | Écart < 5 % |
| T1.9 | Température | Air ambiant, puis capteur serré dans la main 30 s | 18–28 °C, puis hausse de plus de 3 °C |
| T1.10 | Impulsions par tour | Faire 10 tours à la main, lire le compteur | Compteur ÷ 10 = valeur constante d'un essai à l'autre (à noter dans `config.h`) |
| T1.11 | Vitesse stable | Moteur à tension fixe pendant 30 s | Variation < 3 % |
| T1.12 | Période | Mesurer l'écart entre deux itérations avec `esp_timer_get_time()` sur 1 000 cycles | Moyenne 20 ms, écart maximal < 1 ms |
| T1.13 | Pile | `uxTaskGetStackHighWaterMark(NULL)` | Plus de 1 000 octets libres |
| T1.14 | Débranchement | Retirer le MPU6050 en marche | Erreur journalisée, pas de redémarrage (`ESP_ERROR_CHECK` interdit dans la boucle) |

### Pièges connus

- **Broches interdites** : sur le module N16R8, les GPIO 35, 36 et 37 sont reliés à la PSRAM octale et les GPIO 26 à 32 à la flash. Les broches 0, 3, 45 et 46 sont des broches de démarrage (strapping). `config.h` les évite déjà ; ne pas en ajouter.
- **Modules en 5 V** : certains modules I2C relèvent SDA/SCL à 5 V. Les alimenter en 3,3 V.
- **Ordre des octets** : MPU6050 et INA226 envoient l'octet de poids fort en premier ; l'ESP32 stocke l'inverse. Toujours recomposer à la main.
- **`ESP_ERROR_CHECK` dans une boucle** : il redémarre la carte à la première erreur de lecture. Le garder pour l'initialisation, tester le code de retour dans la boucle.

**Fin du lot** : tous les tests passent, valeurs notées dans `docs/journal.md`, commit `lot1: capteurs validés`.

## Lot 2 — Moteur, régulation PID et sécurité (J3–J4, 9–10 décembre)

**Objectif.** Le convoyeur tient une vitesse de consigne malgré la charge, et toute situation dangereuse coupe le moteur en moins de 50 ms, quelle que soit la charge des autres tâches.

**Pourquoi maintenant.** C'est le cœur « usine » du projet, et il ne dépend que des capteurs du lot 1. La sécurité doit être en place **avant** de brancher le réseau : on ne veut jamais qu'un bug réseau ou une commande MQTT puisse empêcher l'arrêt d'urgence.

### Notions à comprendre

- **PWM (modulation de largeur d'impulsion)** : on commute la tension du moteur très vite ; le rapport cyclique (pourcentage du temps à l'état haut) règle la vitesse. À 20 kHz, la fréquence est inaudible. Sur l'ESP32, c'est le périphérique **LEDC** (`driver/ledc.h`).
- **Pont en H** : le module de puissance entre l'ESP32 et le moteur. Deux entrées (GPIO 4 et 5) : PWM sur l'une et 0 sur l'autre pour un sens de rotation, l'inverse pour l'autre sens, 0 sur les deux pour l'arrêt. La broche FAULT (GPIO 38) passe à 0 en cas de surintensité ou de surchauffe du pont.
- **Servomoteur** : commandé par une impulsion de 0,5 à 2,5 ms répétée à 50 Hz ; la largeur fixe l'angle. Également sur LEDC, avec un autre timer.
- **Régulateur PID** : calcule la commande à partir de l'erreur e = consigne − mesure. **P** (proportionnel) réagit à l'erreur actuelle, **I** (intégral) supprime l'erreur qui reste en régime établi, **D** (dérivé) freine les dépassements. Forme discrète, avec dt = 50 ms :

```c
float pid_update(pid_t *p, float consigne, float mesure, float dt) {
    float e = consigne - mesure;
    p->integ += p->ki * e * dt;
    p->integ = clampf(p->integ, p->out_min, p->out_max);   // anti-emballement
    float d = (mesure - p->prev_mesure) / dt;              // dérivée sur la mesure
    p->prev_mesure = mesure;
    return clampf(p->kp * e + p->integ - p->kd * d, p->out_min, p->out_max);
}
```

- **Anti-emballement (anti-windup)** : sans la limite de l'intégrale, quand le moteur est bloqué, l'intégrale grossit sans fin et le moteur s'emballe une fois débloqué.
- **Dérivée sur la mesure** : dériver la mesure plutôt que l'erreur évite un à-coup de commande à chaque changement de consigne.
- **Sécurité en couches** : (1) matérielle, le bouton d'arrêt d'urgence coupe aussi le relais électriquement ; (2) logicielle prioritaire, `safety_task` à la priorité 24 sur le cœur 1 ; (3) chien de garde (watchdog) qui redémarre la carte si une tâche critique se fige.

### Bibliothèques

| Besoin | Solution | Source |
| --- | --- | --- |
| PWM moteur et servo | `driver/ledc.h` | inclus dans ESP-IDF ; guide « LED Control (LEDC) » sur [docs.espressif.com](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/peripherals/ledc.html) |
| Interruptions FAULT et ALERT | `driver/gpio.h` (`gpio_install_isr_service`) | inclus |
| Chien de garde des tâches | `esp_task_wdt.h` | inclus |
| PID | composant maison `components/pid` | à écrire (40 lignes) |

### Sous-étapes

**2.1 — PWM moteur en boucle ouverte.** Dans `control.c`, configurer un timer LEDC à 20 kHz avec 10 bits de résolution (valeurs 0 à 1023) et deux canaux sur GPIO 4 et 5. Écrire `motor_set(float duty)` avec duty de −1 à +1 (signe = sens). Tester des paliers 0 %, 25 %, 50 %, 75 %, 100 % et noter la vitesse mesurée à chaque palier : c'est la **caractéristique** du moteur, utile pour régler le PID.

**2.2 — Servo et ventilateur.** Second timer LEDC à 50 Hz pour le servo (GPIO 6), `servo_set_angle(deg)` qui convertit 0–180° en 0,5–2,5 ms. Ventilateur (GPIO 16) en tout-ou-rien, piloté par la température : marche au-dessus de 35 °C, arrêt sous 32 °C (l'écart de 3 °C, appelé **hystérésis**, évite qu'il claque en permanence autour du seuil).

**2.3 — Composant PID.** `idf.py create-component -C components pid`, y placer la structure et `pid_update` ci-dessus, plus `pid_reset` (à appeler à chaque passage en NORMAL pour vider l'intégrale).

**2.4 — Réglage du PID.** Méthode manuelle, convoyeur vide, consigne fixe à 60 % de la vitesse maximale mesurée en 2.1 :

- Ki = Kd = 0. Augmenter Kp jusqu'à ce que la vitesse oscille, puis prendre la moitié de cette valeur.
- Augmenter Ki jusqu'à ce que l'erreur résiduelle disparaisse en moins de 2 s sans dépassement de plus de 10 %.
- Kd reste en général à 0 pour un moteur : la mesure de vitesse est trop bruitée. Ne l'ajouter que si le dépassement reste trop fort.

Pour voir la réponse, afficher `t;consigne;mesure;commande` à chaque cycle dans le moniteur, copier dans un fichier `.csv` et tracer avec Python (`pandas` + `matplotlib`). Ces courbes vont dans le rapport.

**2.5 — Sources de défaut.** Ajouter dans `safety.c` :

| Défaut | Détection | Réaction |
| --- | --- | --- |
| Arrêt d'urgence | GPIO 15 à 0 (déjà fait) | ALARME, relais coupé |
| Défaut du pont | GPIO 38 à 0, interruption | ALARME |
| Surintensité | broche ALERT de l'INA226 (GPIO 21), seuil réglé dans son registre `0x07` | ALARME |
| Moteur bloqué | commande > 50 % et vitesse < 5 % pendant 1 s | ALARME |
| Surchauffe | température > 50 °C | DÉGRADÉ (vitesse limitée à 50 %) |
| Capteurs muets | dernière mesure de la boîte aux lettres plus vieille que 100 ms | ARRÊT |

Les interruptions (FAULT, ALERT) ne font rien d'autre que notifier `safety_task` (`vTaskNotifyGiveFromISR`) : on ne fait jamais de travail long dans une interruption.

**2.6 — Chien de garde.** Inscrire `safety_task`, `sensor_task` et `control_task` au watchdog avec un délai de 1 s (`esp_task_wdt_add`, puis `esp_task_wdt_reset` à chaque tour de boucle).

**2.7 — Mode DÉGRADÉ et acquittement.** En DÉGRADÉ, `control_task` borne la consigne à 50 %. On sort d'ALARME seulement par le bouton d'acquittement (GPIO 18) **et** si plus aucun défaut n'est présent ; on repasse alors en ARRÊT, jamais directement en NORMAL.

### Tests de validation du lot 2

| # | Test | Méthode | Attendu |
| --- | --- | --- | --- |
| T2.1 | Sens et arrêt | duty +0,5, −0,5, 0 | Le convoyeur avance, recule, s'arrête |
| T2.2 | Caractéristique | Paliers 0 à 100 % | Vitesse croissante, notée dans le journal ; zone morte (vitesse nulle) identifiée |
| T2.3 | Servo | Angles 0°, 90°, 180° | Positions nettes, pas de tremblement |
| T2.4 | Ventilateur | Chauffer le DS18B20 à la main ou avec un sèche-cheveux | Marche à 35 °C, arrêt à 32 °C |
| T2.5 | Réponse PID | Échelon de consigne 0 → 60 % | Temps de montée < 1 s, dépassement < 10 %, erreur finale < 3 % |
| T2.6 | Perturbation | Freiner la bande à la main | La vitesse revient à la consigne en moins de 2 s |
| T2.7 | Temps d'arrêt d'urgence | Horodater l'appui (front sur GPIO 15) et la coupure du relais avec `esp_timer_get_time()` | < 50 ms sur 10 essais |
| T2.8 | Arrêt matériel | Version de test qui force le relais à 1 en permanence, puis appui sur l'arrêt d'urgence | Moteur coupé quand même : le bouton est câblé en série avec l'alimentation du pont |
| T2.9 | Moteur bloqué | Bloquer la bande | ALARME en \~1 s, buzzer |
| T2.10 | Capteurs muets | Suspendre `sensor_task` (`vTaskSuspend`) depuis une commande de test | ARRÊT en < 200 ms |
| T2.11 | Acquittement | Appuyer sur ACK avec l'arrêt d'urgence encore enfoncé | Refusé, reste en ALARME |
| T2.12 | Watchdog | Boucle infinie volontaire dans `control_task` (version de test) | Message `task_wdt`, redémarrage |
| T2.13 | Charge | Charger le cœur 0 (boucle de calcul dans une tâche de test) | T2.7 toujours < 50 ms |

### Pièges connus

- **Masse commune** : la masse de l'alimentation moteur et celle de l'ESP32 doivent être reliées, sinon la PWM n'a pas de référence.
- **Parasites moteur** : un condensateur de 100 nF soudé aux bornes du moteur et un condensateur de 470 µF sur l'alimentation du pont évitent les redémarrages intempestifs de l'ESP32 au démarrage du moteur.
- **Zone morte** : en dessous d'un certain rapport cyclique, le moteur ne tourne pas. Limiter la commande minimale du PID juste au-dessus.
- **Relais au démarrage** : il doit rester coupé tant que l'état n'est pas NORMAL (c'est déjà le cas dans `safety.c` : vérifier qu'un redémarrage de la carte ne fait pas claquer le relais).

**Fin du lot** : courbes PID enregistrées dans `docs/`, temps d'arrêt mesuré, commit `lot2: moteur et sécurité validés`.

## Lot 3 — Wi-Fi, MQTT et tableau de bord (J5–J6, 11–12 décembre)

**Objectif.** Les mesures partent de l'ESP32 une fois par seconde, passent par Mosquitto et Node-RED, sont stockées dans InfluxDB et s'affichent en direct dans Grafana. Des commandes simples (marche, arrêt, consigne) reviennent vers la machine.

**Pourquoi d'abord sans chiffrement.** On construit la chaîne **en clair** (port 1883) puis on la sécurise au lot 4. Si on active TLS tout de suite et que rien n'arrive, on ne sait pas si la faute vient du Wi-Fi, du broker, du sujet MQTT ou du certificat. Une couche à la fois. Le port 1883 sera fermé à la fin du lot 4.

### Notions à comprendre

- **Wi-Fi station** : l'ESP32 se connecte à la box comme un téléphone. ESP-IDF signale chaque étape par des **événements** (`WIFI_EVENT_STA_START`, `IP_EVENT_STA_GOT_IP`, `WIFI_EVENT_STA_DISCONNECTED`) ; on y répond dans un gestionnaire, et on reconnecte sur déconnexion. L'ESP32 ne voit que le **2,4 GHz**.
- **NVS** : petite mémoire clé-valeur dans la flash (partition `nvs`). Le Wi-Fi en a besoin : `nvs_flash_init()` en tout premier dans `app_main`.
- **MQTT** : protocole de **publication / abonnement**. Les appareils ne se parlent jamais directement : ils publient des messages sur des **sujets** (topics) auprès d'un **broker** (Mosquitto), qui les redistribue aux abonnés. Le joker `+` remplace un niveau de sujet, `#` tous les niveaux suivants.
- **QoS** : 0 = envoyé une fois sans accusé (mesures périodiques : une perte n'est pas grave) ; 1 = répété jusqu'à accusé de réception (alarmes, changements d'état).
- **Message retenu (retain)** : le broker garde le dernier message d'un sujet et le donne à tout nouvel abonné. Utile pour l'état de la machine : Grafana ou Node-RED connaissent l'état dès leur connexion.
- **Testament (Last Will, LWT)** : message que le broker publie lui-même si l'ESP32 disparaît sans prévenir. On s'en sert pour `status = offline`.
- **JSON** : format texte des messages, lisible par Node-RED sans conversion. Construit avec **cJSON**.
- **SNTP** : met l'horloge de l'ESP32 à l'heure par Internet, pour horodater les mesures.
- **Séries temporelles** : InfluxDB range chaque point sous un **measurement** (table), des **tags** (indexés : identifiant de l'appareil) et des **fields** (valeurs : vitesse, courant…). Grafana l'interroge en langage **Flux**.

### Organisation des sujets MQTT

| Sujet | Sens | QoS | Retain | Contenu |
| --- | --- | --- | --- | --- |
| `usine/conv01/telemetry` | ESP32 → PC | 0 | non | mesures, 1 par seconde |
| `usine/conv01/state` | ESP32 → PC | 1 | oui | état de la machine et raison |
| `usine/conv01/alarm` | ESP32 → PC | 1 | non | événement d'alarme |
| `usine/conv01/status` | broker (LWT) / ESP32 | 1 | oui | `online` ou `offline` |
| `usine/conv01/cmd` | PC → ESP32 | 1 | non | commande |

Pourquoi cette forme : `usine/<appareil>/<type>` permet à un second convoyeur d'arriver sans rien changer côté PC (abonnement à `usine/+/telemetry`), et permet au lot 4 d'écrire des règles d'accès par appareil.

Exemple de message de mesure :

```json
{"ts":1765450000123,"speed_rpm":182.4,"setpoint_rpm":180,"current_ma":412,"bus_v":11.92,"temp_c":27.5,"vib_rms_g":0.041,"state":"NORMAL"}
```

### Bibliothèques

| Besoin | Solution | Installation |
| --- | --- | --- |
| Wi-Fi, NVS, SNTP | `esp_wifi.h`, `nvs_flash.h`, `esp_netif_sntp.h` | inclus ; ajouter `REQUIRES esp_wifi nvs_flash esp_netif` |
| Client MQTT | `espressif/mqtt` | `idf.py add-dependency "espressif/mqtt^1.0.0"` |
| JSON | `espressif/cjson` | `idf.py add-dependency "espressif/cjson^1.7.19"` |
| Base de données côté Node-RED | `node-red-contrib-influxdb` | palette Node-RED |
| Documentation | [docs.espressif.com](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-guides/wifi.html) (Wi-Fi), [mqtt.org](https://mqtt.org), [docs.influxdata.com](https://docs.influxdata.com/influxdb/v2/), [grafana.com/docs](https://grafana.com/docs/grafana/latest/) | — |

Après les deux `add-dependency`, lancer `idf.py reconfigure`.

### Sous-étapes

**3.1 — Secrets hors du dépôt.** Créer `main/secrets.h` (déjà ignoré par Git) et un modèle `main/secrets.h.example` qui, lui, est versionné :

```c
#define WIFI_SSID     "NomDuReseau"
#define WIFI_PASS     "MotDePasse"
#define MQTT_URI      "mqtt://192.168.1.50:1883"   // IP du PC notée à l'installation
#define DEVICE_ID     "conv01"
```

Pourquoi pas `menuconfig` : les valeurs iraient dans `sdkconfig`, qui est versionné. Celui qui clone le projet copie `secrets.h.example` en `secrets.h` et le remplit.

**3.2 — Mosquitto en mode développement.** Créer `pc/mosquitto/mosquitto-dev.conf` :

```
listener 1883 0.0.0.0
allow_anonymous true
```

Mosquitto 2 n'écoute que sur la machine locale si on ne déclare pas de `listener` : sans cette ligne, l'ESP32 est refusé. Lancer avec `mosquitto.exe -v -c pc\mosquitto\mosquitto-dev.conf`. Autoriser le port dans le pare-feu Windows (PowerShell administrateur) :

```powershell
New-NetFirewallRule -DisplayName "MQTT dev" -Direction Inbound -Protocol TCP -LocalPort 1883 -Action Allow -Profile Private
```

**3.3 — Wi-Fi dans `net_task`.** Initialiser NVS, `esp_netif`, la boucle d'événements et le Wi-Fi en mode station. Un **groupe d'événements** FreeRTOS (`xEventGroupCreate`) porte un bit `WIFI_OK` : la tâche attend ce bit avant de lancer MQTT. Sur `WIFI_EVENT_STA_DISCONNECTED`, effacer le bit et rappeler `esp_wifi_connect()`.

**3.4 — Heure.** Démarrer SNTP (`esp_netif_sntp_init` avec `pool.ntp.org`), attendre au plus 10 s, régler le fuseau `setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1)`.

**3.5 — MQTT.** Configurer `esp_mqtt_client_config_t` avec l'URI, l'identifiant client `DEVICE_ID`, un keepalive de 10 s, et le testament `usine/conv01/status` = `offline` (QoS 1, retenu). Sur l'événement `MQTT_EVENT_CONNECTED` : publier `online`, l'état courant, et s'abonner à `usine/conv01/cmd`.

**3.6 — Publication.** Boucle de `net_task` : toutes les secondes, `xQueuePeek` sur la boîte aux lettres, construction du JSON avec cJSON, `esp_mqtt_client_publish` en QoS 0. Les changements d'état sont signalés par `app_state.c` via une file : publication en QoS 1 retenue. Libérer chaque chaîne JSON (`cJSON_Delete`, `free`) pour éviter une fuite mémoire.

**3.7 — Commandes.** Dans `MQTT_EVENT_DATA`, analyser le JSON reçu et n'accepter que trois formes :

```json
{"cmd":"start"}   {"cmd":"stop"}   {"cmd":"setpoint","value":150}
```

Tout le reste est rejeté et journalisé. Une consigne hors de 0–100 % de la vitesse maximale est rejetée. La commande est déposée dans une file vers `control_task` ; **`net_task` ne touche jamais au moteur ni au relais**, et `start` est refusé en ALARME. Au lot 3 ces commandes ne sont pas authentifiées : c'est la faille que le lot 4 ferme (HMAC).

**3.8 — Node-RED.** Flux : nœud *mqtt in* (serveur `localhost:1883`, sujet `usine/+/telemetry`, sortie « parsed JSON object ») → nœud *function* → nœud *influxdb out* (version 2.0, URL `http://localhost:8086`, organisation `usine`, bucket `mesures`, jeton). Code du nœud *function* :

```javascript
const dev = msg.topic.split('/')[1];
const p = msg.payload;
msg.payload = [
  { speed_rpm: p.speed_rpm, setpoint_rpm: p.setpoint_rpm, current_ma: p.current_ma,
    bus_v: p.bus_v, temp_c: p.temp_c, vib_rms_g: p.vib_rms_g, state: p.state },
  { device: dev }
];
msg.measurement = 'telemetry';
return msg;
```

Faire de même pour `usine/+/state` et `usine/+/alarm` (measurement `events`). Exporter le flux (*Menu → Export → JSON*) dans `pc/nodered/flows.json` pour qu'il soit dans Git.

**3.9 — Grafana.** *Connections → Data sources → InfluxDB*, langage **Flux**, URL `http://localhost:8086`, organisation, jeton, bucket par défaut `mesures`. Créer un tableau de bord avec : vitesse et consigne superposées, courant, température, vibration RMS, et un panneau *Stat* pour l'état (couleur par valeur : vert NORMAL, orange DÉGRADÉ, rouge ALARME). Requête type :

```
from(bucket: "mesures")
  |> range(start: v.timeRangeStart, stop: v.timeRangeStop)
  |> filter(fn: (r) => r._measurement == "telemetry" and r.device == "conv01")
  |> filter(fn: (r) => r._field == "speed_rpm" or r._field == "setpoint_rpm")
  |> aggregateWindow(every: v.windowPeriod, fn: mean)
```

Régler l'actualisation à 5 s. Exporter le tableau de bord (*Share → Export → JSON*) dans `pc/grafana/dashboard.json`.

### Tests de validation du lot 3

| # | Test | Méthode | Attendu |
| --- | --- | --- | --- |
| T3.1 | Connexion Wi-Fi | Moniteur série | Adresse IP reçue en < 10 s |
| T3.2 | Reconnexion Wi-Fi | Éteindre la box 30 s puis la rallumer | Reconnexion automatique ; le convoyeur ne s'est jamais arrêté |
| T3.3 | Heure | Journal après SNTP | Date et heure locales correctes à la seconde près |
| T3.4 | Publication | MQTT Explorer abonné à `usine/#` | 1 message `telemetry` par seconde, JSON valide |
| T3.5 | État retenu | Fermer puis rouvrir MQTT Explorer | `state` affiché immédiatement |
| T3.6 | Testament | Débrancher l'ESP32 | `status` passe à `offline` en < 15 s (1,5 × keepalive) |
| T3.7 | Commande valide | Publier `{"cmd":"setpoint","value":150}` | La consigne change, visible dans Grafana |
| T3.8 | Commande invalide | Publier `{"cmd":"setpoint","value":9999}`, puis `bonjour` | Rejet journalisé, aucun effet, pas de plantage |
| T3.9 | Sécurité prioritaire | Publier `start` pendant une ALARME | Refusé |
| T3.10 | Stockage | Data Explorer d'InfluxDB, 10 min de marche | \~600 points sans trou |
| T3.11 | Tableau de bord | Freiner la bande à la main | La chute de vitesse apparaît dans Grafana en < 10 s |
| T3.12 | Broker coupé | Arrêter Mosquitto 1 min | L'ESP32 continue de réguler, se reconnecte seul ensuite |
| T3.13 | Mémoire | Afficher `esp_get_free_heap_size()` toutes les minutes pendant 1 h | Valeur stable (pas de baisse continue = pas de fuite) |

### Pièges connus

- **Profil réseau public** : si Windows classe le Wi-Fi en « public », la règle de pare-feu `Private` ne s'applique pas. *Paramètres → Réseau → Wi-Fi → Profil privé*.
- **IP du PC qui change** : réserver l'adresse dans la box, sinon l'ESP32 cherche le broker au mauvais endroit.
- **Box en 5 GHz seulement** : activer la bande 2,4 GHz ou passer par le partage de connexion du téléphone.
- **Pile de `net_task`** : le JSON et TLS (lot 4) consomment de la pile ; 8 192 octets prévus, vérifier avec `uxTaskGetStackHighWaterMark`.
- **Mesures à 50 Hz** : ne pas les envoyer telles quelles sur MQTT au lot 3 ; 1 Hz suffit au tableau de bord. La collecte rapide pour l'IA a son propre mode au lot 5.

**Fin du lot** : capture d'écran du tableau de bord dans `docs/`, `flows.json` et `dashboard.json` versionnés, commit `lot3: chaîne de données validée`.

## Lot 4 — Sécurité : PKI, mTLS, ACL, HMAC et attaques A1–A3 (J7–J8, 13–14 décembre)

**Objectif.** Seuls les appareils munis d'un certificat signé par notre autorité peuvent parler au broker ; chacun n'accède qu'à ses sujets ; les commandes sont signées et ne peuvent pas être rejouées. On le **prouve** en lançant trois attaques qui échouent.

**Pourquoi à ce moment.** La chaîne en clair du lot 3 fonctionne : si quelque chose casse maintenant, c'est forcément la sécurité. Et l'IDS du lot 6 a besoin d'un système déjà durci pour distinguer une attaque d'une simple erreur de configuration.

### Notions à comprendre

- **Certificat X.509** : carte d'identité numérique. Il contient un nom (CN), une clé publique, une durée de validité, et la **signature** de celui qui l'a émis. La **clé privée** correspondante ne quitte jamais son propriétaire.
- **Autorité de certification (CA)** : notre propre « préfecture ». Sa clé `ca.key` signe tous les certificats ; son certificat `ca.crt` est donné à tout le monde pour vérifier les signatures. Si `ca.key` fuit, tout le système est compromis : c'est le fichier le plus sensible du projet.
- **TLS** : chiffre la connexion et authentifie le serveur. **mTLS** (TLS mutuel) : le client présente aussi un certificat, et le broker refuse ceux qu'il ne reconnaît pas. Plus besoin de mot de passe.
- **SAN (Subject Alternative Name)** : champ du certificat serveur qui liste les noms et adresses IP valides. L'ESP32 refuse un serveur dont l'IP n'y figure pas.
- **Courbe elliptique P-256** : type de clé choisi plutôt que RSA, car la poignée de main TLS est plusieurs fois plus rapide sur l'ESP32 avec des clés plus courtes, à sécurité équivalente.
- **ACL** : liste de contrôle d'accès du broker. On s'appuie sur le CN du certificat comme nom d'utilisateur (`use_identity_as_username`).
- **HMAC-SHA256** : empreinte d'un message calculée avec une clé secrète partagée. Sans la clé, impossible de produire une empreinte valide ; une seule lettre changée invalide l'empreinte.
- **Rejeu (replay)** : renvoyer un message valide enregistré plus tôt. Parade : un horodatage (refus si plus de 30 s d'écart) et un compteur (nonce) qui doit toujours augmenter.
- **Pourquoi HMAC en plus de mTLS ?** mTLS protège chaque connexion jusqu'au broker, pas le message de bout en bout. Un autre client autorisé et compromis (Node-RED, par exemple) pourrait publier une commande. Le HMAC prouve que la commande vient de quelqu'un qui détient la clé de commande.
- **STRIDE** : grille d'analyse des menaces de Microsoft (usurpation d'identité, falsification, répudiation, fuite d'information, déni de service, élévation de privilèges). On l'utilise pour relier chaque mesure de sécurité à une menace.

### Outils et bibliothèques

| Besoin | Solution | Source |
| --- | --- | --- |
| Créer les clés et certificats | OpenSSL fourni avec Git : `D:\Git\usr\bin\openssl.exe` | [openssl.org/docs](https://www.openssl.org/docs/) |
| TLS côté ESP32 | ESP-TLS + Mbed TLS 4 (inclus), utilisés par `espressif/mqtt` | [docs.espressif.com, ESP-TLS](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/api-reference/protocols/esp_tls.html) |
| HMAC côté ESP32 | API PSA de Mbed TLS (`psa/crypto.h`, `psa_mac_verify`) | [mbed-tls.readthedocs.io](https://mbed-tls.readthedocs.io) |
| HMAC côté PC | module `hmac` de Python, module `crypto` de Node.js | inclus |
| Broker TLS | Mosquitto, page de manuel `mosquitto.conf` | [mosquitto.org/man/mosquitto-conf-5.html](https://mosquitto.org/man/mosquitto-conf-5.html) |
| Observation du trafic | Wireshark | installé à l'environnement |

### Sous-étapes

**4.1 — Créer la PKI.** Dans `pc/pki/` (les `*.key` sont déjà exclus de Git ; seuls les `.crt` publics sont versionnés). Remplacer `192.168.1.50` par l'IP du PC.

```powershell
$o = "D:\Git\usr\bin\openssl.exe"
cd pc\pki
# 1. Autorité de certification (10 ans)
& $o ecparam -name prime256v1 -genkey -noout -out ca.key
& $o req -x509 -new -key ca.key -sha256 -days 3650 -subj "/CN=Usine-CA" -out ca.crt
# 2. Serveur Mosquitto, avec l'IP du PC dans le SAN
& $o ecparam -name prime256v1 -genkey -noout -out server.key
& $o req -new -key server.key -subj "/CN=broker" -out server.csr
Set-Content san.ext "subjectAltName=IP:192.168.1.50,DNS:localhost,IP:127.0.0.1"
& $o x509 -req -in server.csr -CA ca.crt -CAkey ca.key -CAcreateserial -days 825 -sha256 -extfile san.ext -out server.crt
# 3. Un certificat par client : conv01, nodered, ids
foreach ($c in "conv01","nodered","ids") {
  & $o ecparam -name prime256v1 -genkey -noout -out "$c.key"
  & $o req -new -key "$c.key" -subj "/CN=$c" -out "$c.csr"
  & $o x509 -req -in "$c.csr" -CA ca.crt -CAkey ca.key -CAcreateserial -days 825 -sha256 -out "$c.crt"
}
```

Vérifier un certificat : `& $o x509 -in server.crt -noout -text` (chercher le SAN et les dates). **Sauvegarder `ca.key` hors du dépôt** (clé USB) : sans elle, impossible d'émettre un nouveau certificat.

**4.2 — Mosquitto en mTLS.** Fichier `pc/mosquitto/mosquitto.conf` :

```
per_listener_settings false
allow_anonymous false
acl_file D:/GCSE/.../Projet/pc/mosquitto/acl

listener 8883 0.0.0.0
cafile   D:/GCSE/.../Projet/pc/pki/ca.crt
certfile D:/GCSE/.../Projet/pc/pki/server.crt
keyfile  D:/GCSE/.../Projet/pc/pki/server.key
require_certificate true
use_identity_as_username true
tls_version tlsv1.2
```

(Écrire les chemins complets avec des `/`.) Le port 1883 n'est plus déclaré : il est fermé. Supprimer aussi la règle de pare-feu « MQTT dev » et en créer une pour 8883.

**4.3 — ACL.** Fichier `pc/mosquitto/acl` : `%u` est remplacé par le CN du client, donc un appareil ne peut écrire que sous son propre nom.

```
# Appareils : écrivent leurs mesures, lisent leurs commandes
pattern write usine/%u/telemetry
pattern write usine/%u/state
pattern write usine/%u/alarm
pattern write usine/%u/status
pattern read  usine/%u/cmd

user nodered
topic read  usine/#
topic write usine/+/cmd

user ids
topic read usine/#
topic write ids/alert
```

**4.4 — ESP32 en mTLS.** Copier `ca.crt`, `conv01.crt` et `conv01.key` dans `main/certs/` et les intégrer au programme (`EMBED_TXTFILES certs/ca.crt certs/conv01.crt certs/conv01.key` dans `main/CMakeLists.txt`). `conv01.key` reste exclu de Git par la règle `*.key`. Dans la configuration MQTT :

```c
extern const char ca_crt_start[]     asm("_binary_ca_crt_start");
extern const char dev_crt_start[]    asm("_binary_conv01_crt_start");
extern const char dev_key_start[]    asm("_binary_conv01_key_start");

esp_mqtt_client_config_t cfg = {
    .broker.address.uri = "mqtts://192.168.1.50:8883",
    .broker.verification.certificate = ca_crt_start,
    .credentials.client_id = DEVICE_ID,
    .credentials.authentication.certificate = dev_crt_start,
    .credentials.authentication.key = dev_key_start,
};
```

SNTP doit avoir réglé l'heure **avant** la connexion : un ESP32 qui croit être en 1970 juge tous les certificats « pas encore valides ».

**4.5 — Node-RED en mTLS.** Dans le nœud de serveur MQTT : port 8883, cocher *Use TLS*, créer une configuration TLS avec `nodered.crt`, `nodered.key` et `ca.crt`, et cocher *Verify server certificate*.

**4.6 — Commandes signées (composant `secure_cmd`).** Format :

```json
{"cmd":"setpoint","value":150,"ts":1765450000,"nonce":42,"mac":"9f1c…"}
```

`mac` = HMAC-SHA256, en hexadécimal, de la chaîne `cmd|value|ts|nonce` (ici `setpoint|150|1765450000|42`), avec une clé de 32 octets aléatoires générée une fois (`& $o rand -hex 32`) et placée dans `secrets.h` et dans une variable d'environnement de Node-RED, jamais dans Git. L'ESP32 vérifie dans l'ordre : MAC valide (`psa_mac_verify`, qui compare en temps constant), `|ts − maintenant| < 30 s`, `nonce` > dernier nonce accepté (gardé en NVS pour survivre à un redémarrage). Un seul échec : rejet et message sur `usine/conv01/alarm`. Côté Node-RED, calculer le MAC dans un nœud *function* (onglet *Setup* → module `crypto`) :

```javascript
const c = { cmd: msg.payload.cmd, value: msg.payload.value ?? 0,
            ts: Math.floor(Date.now() / 1000), nonce: flow.get('nonce') + 1 || 1 };
flow.set('nonce', c.nonce);
const s = `${c.cmd}|${c.value}|${c.ts}|${c.nonce}`;
c.mac = crypto.createHmac('sha256', Buffer.from(env.get('CMD_KEY'), 'hex')).update(s).digest('hex');
msg.payload = c;
return msg;
```

**4.7 — Attaques de démonstration.** Scripts dans `pc/attacks/`, à lancer sur le réseau du projet uniquement. Numérotation **de la fiche** (section 7.6), vérifiée le 13 décembre : A1 écoute, A2 rejeu, A3 usurpation d'un capteur, A4 inondation, A5 faux broker, A6 télémétrie falsifiée incohérente, A7 lecture de la flash, A8 firmware non signé. Preuves dans `docs/attaques/`.

- **A1 — Écoute sans TLS, puis avec TLS.** Wireshark sur la carte Wi-Fi du PC, filtre `tcp.port == 8883`. Avant (port 1883) : le JSON est lisible en clair. Après : seul `TLS Application Data` apparaît. Faire les deux captures pour le rapport.
- **A2 — Rejeu d'une commande capturée.** `a2_replay.py` utilise le certificat `nodered` pour simuler un client autorisé mais compromis : seul le HMAC peut alors bloquer l'attaque. Il capture une commande légitime et (a) la renvoie telle quelle (attendu : « compteur déjà utilisé ») ; en complément (falsification) il envoie (b) une commande sans `mac` et (c) une commande dont la valeur a été modifiée après signature.
- **A3 — Usurpation d'un capteur sans certificat valide.** `a3_spoof.py` tente (a) une connexion sans certificat, avec `mosquitto_pub` (outil de la fiche) puis paho-mqtt ; (b) avec un certificat `conv01` signé par une autre CA, créée exprès. En complément (élévation de privilèges) : (c) avec le certificat `ids` légitime, une publication sur `usine/conv01/cmd` et une fausse mesure sur `usine/conv01/telemetry`.
- **A5 — Faux broker (homme du milieu).** `a5_fake_broker.ps1` (vrai Mosquitto arrêté pendant l'essai) lance un Mosquitto pirate sur la même IP et le même port 8883, avec un certificat crédible (CN `broker`, bon SAN) signé par une fausse « Usine-CA ». Attendu : l'ESP32 refuse la chaîne (`tlsv1 alert unknown ca` dans le journal du pirate), aucun CONNECT ni aucune mesure livrés ; il se reconnecte seul au vrai broker quand celui-ci revient.

**4.8 — Tableau STRIDE.** Version complète, avec les preuves, la défense en profondeur et les risques résiduels : `docs/attaques/STRIDE.md` (13 décembre). À reporter dans le rapport et à compléter aux lots 6 et 7. Résumé :

| Menace | Exemple dans le projet | Parade | Preuve |
| --- | --- | --- | --- |
| Usurpation (S) | faux capteur, faux PC ou faux broker | mTLS, CA privée | A3 a, b ; A5 |
| Falsification (T) | consigne modifiée en route, commande rejouée | TLS, HMAC, nonce | A2 a, b, c |
| Répudiation (R) | « je n'ai pas envoyé cet arrêt » | horodatage + compteur + HMAC dans chaque commande, CN du certificat, rejets et changements d'état dans InfluxDB (`events`) | alarmes A2, capture Grafana (partiel) |
| Fuite d'information (I) | écoute du Wi-Fi | TLS 1.2 | A1 |
| Déni de service (D) | inondation de messages | limites Mosquitto, IDS (lot 6), sécurité locale de la machine | lot 6 |
| Élévation de privilèges (E) | appareil qui publie pour un autre | ACL `%u` | A3 c |
| Risque résiduel | clé privée lisible dans la flash si on vole la carte (A7), firmware non signé (A8) | chiffrement de la flash, Secure Boot (coupés : eFuses irréversibles) | à citer dans le rapport |

### Tests de validation du lot 4

| # | Test | Méthode | Attendu |
| --- | --- | --- | --- |
| T4.1 | Certificat serveur | `openssl x509 -in server.crt -noout -text` | SAN avec l'IP du PC, signé par Usine-CA |
| T4.2 | Port en clair fermé | `mosquitto_pub -h 192.168.1.50 -p 1883 -t x -m y` | Connexion refusée |
| T4.3 | ESP32 connecté | Moniteur série + journal Mosquitto | `MQTT_EVENT_CONNECTED`, Mosquitto affiche `conv01` |
| T4.4 | Chaîne complète | Grafana | Les données arrivent comme au lot 3 |
| T4.5 | Temps de connexion | Horodater le début et `MQTT_EVENT_CONNECTED` | < 3 s (noter la valeur) — **mesuré le 13 déc. : 1767 ms** (TCP + TLS 1.2 ECDSA + CONNECT, après SNTP) |
| T4.6 | A1 | Captures Wireshark avant / après | Avant : JSON lisible ; après : rien de lisible |
| T4.7 | A3 a | Sans certificat | Connexion refusée pendant la poignée de main |
| T4.8 | A3 b | Certificat d'une autre CA | Refus (`certificate verify failed` dans Mosquitto) |
| T4.9 | A3 c | `ids` publie sur `cmd` | Message ignoré par le broker, l'ESP32 ne reçoit rien |
| T4.10 | Commande signée | Bouton Node-RED | Acceptée, consigne changée |
| T4.11 | A2 b, c | Sans MAC ; valeur modifiée | Rejet + alarme publiée |
| T4.12 | A2 a | Rejeu de la même commande | Rejet (nonce déjà utilisé) |
| T4.13 | Nonce après redémarrage | Redémarrer l'ESP32, rejouer la dernière commande | Toujours rejetée |
| T4.14 | Dépôt propre | `git log --all -- "*.key"` et `git grep -I "PRIVATE KEY"` | Aucun résultat |

### Pièges connus

- **Horloge** : c'est l'erreur n° 1 en TLS embarqué (voir 4.4).
- **IP absente du SAN** : `esp-tls: Failed to verify peer certificate` alors que tout semble juste. Refaire `server.crt` quand l'IP change.
- **Mémoire** : une session TLS consomme environ 40 Ko de RAM. Si la poignée de main échoue faute de mémoire, autoriser Mbed TLS à utiliser la PSRAM (`menuconfig` → *Component config → mbedTLS → Memory allocation strategy → External SPIRAM*).
- **Chemins Windows dans `mosquitto.conf`** : utiliser `/`, et éviter les espaces.
- **Clé de CA écrasée** : relancer le bloc 1 de 4.1 invalide tous les certificats. Ne le faire qu'une fois.

**Fin du lot** : captures A1, journaux A2 et A3 dans `docs/attaques/`, tableau STRIDE à jour, commit `lot4: sécurité validée` (vérifier T4.14 **avant** le commit).

## Lot 5 — Données, TinyML et indice de santé (J9–J11, 15–17 décembre)

**Objectif.** Un petit réseau de neurones, exécuté **sur l'ESP32**, reconnaît l'état mécanique du convoyeur à partir des vibrations et du courant, et en déduit un indice de santé de 0 à 100 publié chaque seconde.

**Pourquoi trois jours.** C'est le lot le plus incertain : la qualité du modèle dépend entièrement des données, et on ne la connaît qu'après l'entraînement. D'où un plan de repli fixé à l'avance (5.6).

### Notions à comprendre

- **TinyML** : exécuter un modèle d'apprentissage automatique sur un microcontrôleur. Avantages : réponse sans réseau, données brutes qui ne quittent pas la machine, faible débit MQTT (on envoie un résultat, pas 500 mesures par seconde).
- **Fréquence d'échantillonnage** : 50 Hz suffisent pour la régulation, pas pour les vibrations. Un balourd sur un rouleau à 10 tours/s vibre à 10 Hz et ses harmoniques montent bien plus haut. Théorème de Nyquist : on ne voit que les fréquences inférieures à la moitié de la fréquence d'échantillonnage. On échantillonne donc l'accéléromètre à **500 Hz** (fréquences visibles jusqu'à 250 Hz).
- **FIFO du MPU6050** : la puce mesure seule à 500 Hz et range les mesures dans sa mémoire tampon interne (1 024 octets). `sensor_task` vide ce tampon à chaque cycle de 20 ms (\~10 mesures). On garde ainsi un seul propriétaire du bus I2C.
- **Fenêtre** : le modèle ne regarde pas une mesure mais un paquet d'1 seconde (500 échantillons × 3 axes), avec un recouvrement de 50 % entre deux fenêtres.
- **Caractéristiques (features)** : grandeurs résumant une fenêtre : RMS par axe, crête, facteur de crête, énergie par bande de fréquences (FFT), courant moyen, écart de vitesse. Le réseau apprend sur ces grandeurs plutôt que sur les échantillons bruts : modèle bien plus petit, besoin de moins de données.
- **FFT** : décompose le signal en fréquences. Un balourd fait apparaître un pic à la fréquence de rotation, un desserrage une énergie large bande.
- **Quantification int8** : les poids du réseau passent de nombres à virgule de 32 bits à des entiers de 8 bits. Modèle 4 fois plus petit et plus rapide, avec une perte de précision en général inférieure à 1 point.
- **Matrice de confusion** : tableau « classe réelle × classe prédite ». Elle montre quelles pannes sont confondues entre elles, ce qu'un pourcentage global cache.
- **Jeu de test séparé** : données jamais vues à l'entraînement, enregistrées **un autre jour**. Sinon le score mesure la mémoire du modèle, pas sa capacité à généraliser.

### Classes à reconnaître

Trois classes, simulées de façon réversible sur le convoyeur :

| Classe | Comment la produire | Signature attendue |
| --- | --- | --- |
| `normal` | bande vide puis chargée normalement, aux 3 vitesses de travail | référence |
| `surcharge` | patin de friction ou poids important sur la bande | courant élevé, écart de vitesse |
| `balourd` | petite masse (vis + écrou, pièce) collée sur un côté d'un rouleau | pic de vibration à la fréquence de rotation |

Le desserrage (vis du moteur ou du support dévissée) était prévu comme quatrième classe ; il a été **abandonné** : le moteur est collé (super glue) dans une structure en carton, on ne pouvait pas reproduire ce jeu de façon fiable pour le jeu de test du J10. C'est une extension possible sur un montage vissé.

### Outils et bibliothèques

| Besoin | Solution | Source / installation |
| --- | --- | --- |
| FFT sur l'ESP32 | `espressif/esp-dsp` (fonctions `dsps_fft2r_fc32`, fenêtres de Hann) | `idf.py add-dependency "espressif/esp-dsp"` ; [docs.espressif.com/projects/esp-dsp](https://docs.espressif.com/projects/esp-dsp/en/latest/) |
| Enregistrement des données | `pc/collect/collect.py` (pyserial) | voir 5.2 |
| Entraînement, quantification, export | Edge Impulse Studio (compte gratuit) | [docs.edgeimpulse.com](https://docs.edgeimpulse.com) |
| Exécution du modèle | bibliothèque C++ exportée par Edge Impulse (contient TensorFlow Lite Micro) | export « C++ library », placé dans `components/health_model` |
| Plan de repli | scikit-learn, puis poids exportés en C | `pip install scikit-learn` (déjà fait) |

### Sous-étapes

**5.1 — Acquisition à 500 Hz et caractéristiques (J9 matin).** Régler le MPU6050 : `SMPLRT_DIV` (`0x19`) = 1 et filtre `CONFIG` (`0x1A`) = 1, soit 500 Hz avec un filtre anti-repliement à \~184 Hz ; activer la FIFO pour l'accéléromètre (`FIFO_EN` `0x23` = `0x08`, `USER_CTRL` `0x6A` = `0x40`). `sensor_task` lit `FIFO_COUNT` (`0x72`) puis les octets de `FIFO_R_W` (`0x74`) et pousse les échantillons dans un tampon circulaire en **PSRAM** (`heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`). `ai_task` prend une fenêtre toutes les 500 ms, applique une fenêtre de Hann et une FFT de 512 points avec esp-dsp, puis calcule les caractéristiques dans `ai.c`.

**5.2 — Mode collecte (J9).** Une commande signée `{"cmd":"collect","value":1}` (ou une option de compilation) fait écrire chaque fenêtre sur le port série, une ligne CSV par échantillon : `t_ms,ax,ay,az,current_ma,speed_rpm`. Le script PC enregistre dans un fichier nommé par la classe :

```powershell
python pc\collect\collect.py --port COM13 --baud 921600 --label balourd --minutes 5
```

Pourquoi le port série et pas MQTT : 500 lignes par seconde passeraient par TLS et le broker pour rien ; la liaison USB est plus simple et sans perte. Le moniteur ESP-IDF doit être fermé pendant la collecte (port occupé).

**5.3 — Plan de collecte (J9 après-midi).** Pour chaque classe, 5 minutes à chacune des 3 vitesses de travail, soit environ 15 minutes et 1 800 fenêtres par classe. Noter dans le journal la position exacte et la nature de la masse de balourd, ainsi que le réglage du frein de surcharge, pour pouvoir refaire la même panne. Le **J10 au matin**, enregistrer une nouvelle session de 2 minutes par classe et par vitesse : ce sera le jeu de test réel.

**5.4 — Entraînement dans Edge Impulse (J10).** Dans le projet « mini-usine » :

- *Data acquisition → Upload data* : envoyer les CSV avec le label correspondant ; laisser Edge Impulse séparer 80 % entraînement / 20 % test.
- *Create impulse* : fenêtre 1 000 ms, pas 500 ms, fréquence 500 Hz ; bloc de traitement **Spectral Analysis** sur ax, ay, az ; bloc **Raw data** ou **Flatten** sur le courant et la vitesse ; bloc d'apprentissage **Classification** ; ajouter un bloc **Anomaly detection (K-means)** pour repérer ce qui ne ressemble à aucune classe connue.
- *Classifier* : 2 couches denses de 20 et 10 neurones, 50 cycles d'entraînement (epochs) pour commencer. Viser plus de 90 % de précision sur la validation.
- *Deployment* : cible **C++ library**, optimisation **Quantized (int8)** + EON Compiler. Noter l'estimation de RAM, de flash et de latence affichée.

**5.5 — Intégration sur l'ESP32 (J10 après-midi – J11 matin).** Dézipper l'export dans `components/health_model/`, ajouter un `CMakeLists.txt` qui compile ses sources C++ (s'inspirer du dépôt officiel [github.com/edgeimpulse/firmware-espressif-esp32](https://github.com/edgeimpulse/firmware-espressif-esp32)). Dans `ai.c`, remplir le tampon d'entrée et appeler `run_classifier()`. Si la Spectral Analysis est faite par la bibliothèque, elle remplace la FFT d'esp-dsp ; garder esp-dsp uniquement pour le plan de repli.

**5.6 — Plan de repli (décision le J10 à midi).** Si l'intégration bloque encore à midi le J10, on passe au plan B sans attendre : les caractéristiques de 5.1 sont enregistrées en CSV, un `MLPClassifier` (scikit-learn, une couche cachée de 16 neurones) est entraîné dans `pc/ml/train.py`, et ses poids sont écrits dans un fichier `model_weights.h` par le même script. L'inférence fait alors 30 lignes de C (deux multiplications matrice × vecteur et un softmax). On perd la quantification automatique, mais on garde un vrai réseau embarqué et un résultat démontrable.

**5.7 — Indice de santé et décision (J11).** Indice brut = 100 × probabilité de `normal` × (1 − score d'anomalie normalisé, plafonné à 1). Lissage par moyenne glissante exponentielle (α = 0,1) pour éviter qu'une seule fenêtre douteuse fasse tout basculer. Décision :

| Indice lissé | Action |
| --- | --- |
| ≥ 70 | rien |
| 40 à 70 pendant 10 s | alerte MQTT, voyant orange clignotant |
| < 40 pendant 10 s | demande de passage en DÉGRADÉ (vitesse 50 %) |

**L'IA ne déclenche jamais l'ALARME ni l'arrêt** : un modèle peut se tromper, la sécurité reste aux règles simples et vérifiables du lot 2. Elle ne peut que ralentir la machine.

**5.8 — Publication.** Nouveau sujet `usine/conv01/health`, 1 message par seconde : `{"hi":87,"class":"normal","p":[0.91,0.03,0.04,0.02],"anom":0.12,"t_inf_ms":9}`. Ajouter `pattern write usine/%u/health` dans l'ACL, un flux Node-RED vers le measurement `health`, et dans Grafana une jauge pour l'indice et une courbe des probabilités.

### Tests de validation du lot 5

| # | Test | Méthode | Attendu |
| --- | --- | --- | --- |
| T5.1 | Fréquence réelle | Compter les échantillons reçus en 10 s | 5 000 ± 1 %, sans débordement de FIFO (bit `FIFO_OFLOW_INT`) |
| T5.2 | Spectre | Tracer la FFT d'une fenêtre `balourd` en Python | Pic net à la fréquence de rotation du rouleau |
| T5.3 | Volume de données | Compte dans Edge Impulse | ≥ 1 500 fenêtres par classe, classes équilibrées à ± 20 % |
| T5.4 | Précision (validation) | Edge Impulse | ≥ 90 % |
| T5.5 | Précision (test d'un autre jour) | *Model testing* sur la session du J10 | ≥ 85 % ; matrice de confusion recopiée dans le rapport |
| T5.6 | Latence embarquée | `esp_timer_get_time()` autour de `run_classifier()` | < 50 ms (noter la valeur ; comparer à l'estimation Edge Impulse) |
| T5.7 | Mémoire | `heap_caps_get_free_size` avant / après chargement | Assez de RAM interne restante pour TLS (> 100 Ko) |
| T5.8 | Temps réel préservé | Refaire T1.12 et T2.7 avec l'IA active | Période capteurs et temps d'arrêt inchangés |
| T5.9 | Reconnaissance en direct | Provoquer chaque panne 1 min | ≥ 8 fenêtres sur 10 dans la bonne classe |
| T5.10 | Indice de santé | Passer de `normal` à `balourd` | L'indice descend sous 40 en moins de 20 s, la machine passe en DÉGRADÉ ; retour > 70 une fois la masse retirée |
| T5.11 | Pas d'arrêt par l'IA | Forcer un indice à 0 dans une version de test | DÉGRADÉ seulement, jamais ALARME |
| T5.12 | Tableau de bord | Grafana | Jauge et probabilités suivent la panne |

### Pièges connus

- **Données d'une seule séance** : le modèle apprend le bruit du jour (position du câble USB, température). D'où le jeu de test enregistré le lendemain.
- **Fuite entre entraînement et test** : avec un recouvrement de 50 %, deux fenêtres voisines se ressemblent beaucoup. Ne jamais mettre une même minute d'enregistrement dans les deux jeux : séparer par fichier, pas par fenêtre.
- **Vitesse confondue avec panne** : si toutes les données `normal` sont à la même vitesse, le modèle croira que « autre vitesse = panne ». D'où les 3 vitesses pour chaque classe.
- **FIFO qui déborde** : si `sensor_task` est retardée de plus de \~170 ms, la FIFO (1 024 octets = 170 échantillons de 6 octets) déborde. Lire `INT_STATUS` et la vider en cas de débordement.
- **Taille de pile de `ai_task`** : la bibliothèque d'inférence peut demander plus que les 8 Ko prévus. Surveiller avec `uxTaskGetStackHighWaterMark`, passer à 16 Ko si besoin.

**Fin du lot** : CSV dans `data/` (s'ils dépassent 50 Mo, ne pas les mettre dans Git et le noter), matrice de confusion et mesures de latence dans `docs/`, commit `lot5: TinyML validé`.

## Lot 6 — Détection d'intrusion, alertes Telegram, attaques A4 et A6 (J12, 18 décembre)

**Objectif.** Un script Python surveille le trafic MQTT et les journaux du broker, repère ce qui s'écarte du fonctionnement normal, et prévient l'opérateur sur Telegram, comme pour les alarmes machine.

**Pourquoi un seul jour.** Les briques existent déjà : le broker et ses journaux (lot 4), scikit-learn (installé), Node-RED (lot 3). Ce lot les assemble. Le lot 4 **empêche** les attaques connues ; ce lot **détecte** ce qui passe quand même, par exemple un appareil légitime mais compromis.

### Notions à comprendre

- **IDS (Intrusion Detection System)** : système qui observe sans bloquer et lève une alerte. Deux approches complémentaires : par **règles** (seuils écrits à la main, faciles à expliquer) et par **anomalie** (un modèle apprend le comportement normal et signale l'inhabituel, y compris une attaque jamais vue).
- **Isolation Forest** : algorithme de détection d'anomalies. Il découpe les données au hasard ; un point anormal est isolé en très peu de coupes. Il s'entraîne **uniquement sur du trafic normal**, ce qui évite d'avoir à collecter des attaques.
- **Fenêtre de trafic** : toutes les 10 s et pour chaque client, on calcule des grandeurs : nombre de messages, taille moyenne, nombre de sujets distincts, commandes rejetées, connexions et déconnexions, échecs TLS.
- **Bot Telegram** : compte automatique piloté par une API HTTP. On lui envoie un message avec une simple requête `POST` vers `api.telegram.org`.
- **Anti-spam des alertes** : une même alerte n'est renvoyée qu'au plus toutes les 5 minutes. Sinon une attaque par inondation devient aussi une inondation du téléphone.

### Outils

| Besoin | Solution | Source |
| --- | --- | --- |
| Lecture MQTT en mTLS | `paho-mqtt` avec le certificat `ids` | [eclipse.dev/paho](https://eclipse.dev/paho/) ; déjà installé |
| Modèle d'anomalie | `sklearn.ensemble.IsolationForest` | [scikit-learn.org](https://scikit-learn.org/stable/modules/outlier_detection.html) |
| Journal du broker | fichier de log Mosquitto | option `log_dest file` |
| Notifications | bot Telegram + nœud *http request* de Node-RED | [core.telegram.org/bots](https://core.telegram.org/bots) |

### Sous-étapes

**6.1 — Journal du broker.** Ajouter à `mosquitto.conf` :

```
log_dest file D:/IoT/mosquitto/mosquitto.log
log_dest stdout
log_type error
log_type warning
log_type notice
log_type information
connection_messages true
log_timestamp_format %Y-%m-%dT%H:%M:%S
```

Ajouter aussi des limites qui serviront contre l'inondation : `max_packet_size 4096` (aucun de nos messages ne dépasse 1 Ko) et `max_queued_messages 100`.

**6.2 — Collecte du trafic normal.** `pc/ids/ids.py` s'abonne à `usine/#` avec le certificat `ids`, lit le journal en continu (comme `tail -f`), et écrit une ligne de caractéristiques par client toutes les 10 s dans `data/ids_normal.csv`. Le laisser tourner **au moins 1 heure** de fonctionnement normal varié : démarrages, arrêts, changements de consigne depuis Node-RED, une alarme acquittée, un redémarrage de l'ESP32.

**6.3 — Entraînement.** `pc/ids/train_ids.py` :

```python
import pandas as pd, joblib
from sklearn.ensemble import IsolationForest
X = pd.read_csv("data/ids_normal.csv").drop(columns=["t", "client"])
model = IsolationForest(n_estimators=200, contamination=0.01, random_state=0).fit(X)
joblib.dump(model, "pc/ids/iforest.joblib")
```

`contamination=0.01` signifie : « au plus 1 % du trafic normal sera signalé ». C'est le réglage entre fausses alertes et alertes manquées ; l'ajuster après T6.2.

**6.4 — Détection.** En mode surveillance, `ids.py` passe chaque fenêtre dans le modèle et applique en plus des règles fixes :

| Règle | Seuil de départ |
| --- | --- |
| Débit d'un client | > 5 fois son débit normal maximal |
| Commandes rejetées (HMAC, rejeu) | ≥ 3 en 1 minute |
| Échecs de connexion TLS | ≥ 5 en 1 minute depuis une même adresse IP |
| Client inconnu connecté | tout CN hors de la liste `conv01`, `nodered`, `ids` |
| Appareil hors ligne | `status = offline` pendant plus de 30 s |

Chaque détection publie sur `ids/alert` : `{"type":"flood","client":"conv02","score":-0.31,"detail":"412 msg/10 s"}`.

**6.5 — Bot Telegram.** Dans Telegram, écrire à **@BotFather**, envoyer `/newbot`, choisir un nom : il renvoie un **jeton**. Envoyer un message quelconque au nouveau bot, puis ouvrir dans un navigateur `https://api.telegram.org/bot<JETON>/getUpdates` pour lire le `chat.id`. Le jeton est un secret : le mettre dans une variable d'environnement de Node-RED (`TELEGRAM_TOKEN`), jamais dans `flows.json`.

**6.6 — Flux d'alerte dans Node-RED.** Trois entrées : `ids/alert`, `usine/+/alarm` et `usine/+/health` (seulement quand l'indice passe sous 40) → nœud *function* qui met en forme et applique l'anti-spam (mémoire `flow.get`/`flow.set` de la dernière alerte par type) → nœud *http request* en `POST` vers `https://api.telegram.org/bot{{env.TELEGRAM_TOKEN}}/sendMessage` avec `{"chat_id": …, "text": …}`. Écrire aussi chaque alerte dans InfluxDB (measurement `events`) et l'afficher en **annotation** sur les courbes de Grafana.

**6.7 — Attaques A4 et A6.** Intitulés vérifiés dans la fiche (section 7.6) le 13 décembre :

- **A4 — Inondation MQTT.** Créer un certificat de test `conv02` (même commande qu'en 4.1). `a4_flood.py` se connecte avec et publie 200 messages par seconde sur `usine/conv02/telemetry`. Les ACL l'autorisent (c'est son propre sujet) : seule la détection peut le voir. Attendu (fiche) : détection IDS, mode dégradé, alerte Telegram.
- **A6 — Télémétrie falsifiée incohérente.** `a6_fake_telemetry.py` joue un appareil compromis (certificat `conv01`, ESP32 débranché) et publie des mesures physiquement impossibles : 250 tr/min avec un courant de 0 mA et un rapport cyclique nul, ou l'inverse. mTLS, ACL et HMAC laissent passer (identité valide, topic autorisé) : seule la **cohérence physique** vérifiée par l'IDS peut le voir (vitesse ↔ rapport cyclique ↔ courant). Alerte `incoherent`.
- **Complément (hors numérotation de la fiche) — connexions répétées.** `scan_tls.py` ouvre 50 connexions TLS en 30 s avec le certificat de la fausse CA de A3 b ; l'IDS doit les voir dans le journal (`tls_fail`).

### Tests de validation du lot 6

| # | Test | Méthode | Attendu |
| --- | --- | --- | --- |
| T6.1 | Journal | Connecter puis déconnecter l'ESP32 | Lignes `New client connected … conv01` dans `mosquitto.log` |
| T6.2 | Fausses alertes | 30 min de fonctionnement normal (autre jour que la collecte) | ≤ 2 alertes |
| T6.3 | A4 détectée | Lancer `a4_flood.py` | Alerte `flood` en < 20 s, Telegram reçu |
| T6.4 | A4 sans effet sur la machine | Pendant A4 | La régulation et le temps d'arrêt d'urgence restent conformes (T2.7) |
| T6.5 | A6 détectée | Lancer `a6_fake_telemetry.py` | Alerte `incoherent` en < 30 s (compléments : `scan_tls.py` → `tls_fail`) |
| T6.6 | A2 détectée | Relancer `a2_replay.py` (lot 4) | Alerte `cmd_rejected` |
| T6.7 | Client inconnu | Connexion avec `conv02` | Alerte `unknown_client` |
| T6.8 | Alarme machine | Arrêt d'urgence | Message Telegram en < 10 s |
| T6.9 | Anti-spam | A4 pendant 5 min | Un seul message Telegram pour le type `flood` |
| T6.10 | Secrets | `git grep -I "api.telegram.org/bot[0-9]"` | Aucun jeton dans le dépôt |

### Pièges connus

- **Node-RED et ses secrets** : les mots de passe des nœuds vont dans `flows_cred.json`, chiffré avec `credentialSecret` (dans `settings.js`). Ajouter `flows_cred.json` au `.gitignore`.
- **Modèle entraîné sur trop peu de trafic** : moins d'une heure, et chaque redémarrage de l'ESP32 paraît anormal. Inclure ces événements dans la collecte.
- **Échelle des grandeurs** : Isolation Forest supporte des colonnes d'échelles différentes, mais pas une colonne constante (toujours 0) : la retirer.
- **Journal verrouillé** : sous Windows, lire `mosquitto.log` en mode partagé (ouverture en lecture seule) pour ne pas bloquer Mosquitto.

**Fin du lot** : captures des messages Telegram et des alertes dans Grafana dans `docs/attaques/`, tableau STRIDE complété (ligne D), commit `lot6: détection validée`.

## Lot 7 — Écran, mesures, rapport et démonstration (J13–J14, 19–20 décembre)

**Objectif.** Le projet est mesuré avec des chiffres, documenté pour qu'un autre puisse le refaire, et présentable en 10 minutes sans improvisation.

**Pourquoi deux jours entiers.** Un système qui marche mais dont on ne peut pas prouver les performances vaut peu à l'évaluation. Les mesures demandent du temps de machine (essais répétés, endurance), et le rapport s'écrit vite seulement si le journal a été tenu à chaque lot.

### 7.1 — Écran OLED (J13, 2 h maximum)

C'est un « Should » : à faire seulement si les lots 1 à 6 sont validés. Pilote `esp_lcd_panel_ssd1306.h` (inclus dans ESP-IDF) sur le bus I2C déjà créé, adresse `0x3C`. esp\_lcd n'affiche que des pixels : ajouter une police 8 × 8 sous forme de tableau C (domaine public, par exemple « font8x8 ») et une fonction qui écrit une chaîne dans un tampon de 128 × 64 bits, envoyé toutes les 200 ms par `display_task`. Contenu : état de la machine, vitesse / consigne, indice de santé, IP et état MQTT. Comme l'écran partage le bus avec les capteurs, vérifier ensuite que T1.12 (période de 20 ms) tient toujours.

### 7.2 — Essai d'endurance (nuit du J12 au J13)

Laisser tourner le système complet 8 heures, convoyeur en marche lente, IDS actif. Au démarrage, l'ESP32 publie la cause de son dernier redémarrage (`esp_reset_reason()`) sur `usine/conv01/status`. Le matin, vérifier dans Grafana : aucun trou de données, aucun redémarrage, mémoire libre stable.

### 7.3 — Campagne de mesures (J13)

Chaque mesure est répétée (au moins 10 fois quand c'est possible) et on note la moyenne, le minimum et le maximum. La plupart ont déjà été faites aux lots précédents : on les refait ici **sur le système complet**, toutes fonctions actives.

| Indicateur | Méthode | Origine |
| --- | --- | --- |
| Temps de réaction à l'arrêt d'urgence | horodatages GPIO 15 → relais | T2.7 |
| Précision de régulation | temps de montée, dépassement, erreur finale | T2.5 |
| Gigue de `sensor_task` | écart maximal à 20 ms sur 10 000 cycles | T1.12 |
| Charge processeur par cœur et par tâche | `vTaskGetRunTimeStats()` (activer *FreeRTOS → Enable run time stats* dans menuconfig) | nouveau |
| Taille du programme et mémoire | `idf.py size` et `idf.py size-components` | nouveau |
| Latence de bout en bout | horodatage ESP32 (`ts`) comparé à l'heure de réception dans Node-RED (les deux horloges sont synchronisées par NTP) | nouveau |
| Temps de connexion TLS | début de connexion → `MQTT_EVENT_CONNECTED` | T4.5 |
| Latence d'inférence, RAM du modèle | `esp_timer_get_time()` | T5.6, T5.7 |
| Précision du modèle | matrice de confusion sur le jeu de test | T5.5 |
| IDS : détections et fausses alertes | A3, A4, A6 rejouées ; 30 min normales | T6.2 – T6.6 |
| Disponibilité | endurance de 8 h | 7.2 |

Un script `pc/ml/report_plots.py` produit toutes les figures (courbes PID, matrice de confusion, histogramme de latence) à partir des CSV, pour qu'elles soient reproductibles.

### 7.4 — Rapport (J13 après-midi – J14 matin)

Plan proposé, chaque partie renvoyant aux tests du lot correspondant :

- Contexte et cahier des charges (reprise de la fiche, priorités MoSCoW, ce qui a été coupé et pourquoi)
- Architecture : matérielle (schéma de câblage), logicielle (tâches, cœurs, priorités, flux de données), réseau (MQTT, sujets, PKI)
- Temps réel et sûreté : machine à états, couches de sécurité, mesures du lot 2
- Chaîne de données et supervision : captures de Grafana
- Cybersécurité : STRIDE, mTLS, ACL, HMAC, attaques et preuves, IDS, risques résiduels
- IA embarquée : données, caractéristiques, modèle, quantification, résultats, limites
- Résultats chiffrés (tableau de 7.3) et comparaison aux objectifs
- Bilan, limites et suites (chiffrement de la flash, Secure Boot, mise à jour OTA signée)
- Annexes : procédure d'installation, journal de bord

### 7.5 — Scénario de démonstration (J14 après-midi)

| Minute | Action | Ce que le jury voit |
| --- | --- | --- |
| 0–1 | Présentation de la maquette et de l'architecture | schéma, convoyeur à l'arrêt |
| 1–3 | Démarrage et consigne depuis Node-RED | Grafana : vitesse qui rejoint la consigne ; écran OLED |
| 3–4 | Freinage de la bande à la main | le PID compense en direct |
| 4–5 | Arrêt d'urgence, puis acquittement | relais coupé, buzzer, Telegram reçu, retour en ARRÊT |
| 5–7 | Pose de la masse de balourd | l'indice de santé baisse, passage en DÉGRADÉ, alerte |
| 7–9 | Attaques A2 puis A4 | commande rejetée, alerte IDS sur Telegram, machine non perturbée |
| 9–10 | Wireshark : trafic chiffré ; tableau des résultats | preuves chiffrées |

Répéter la démo deux fois en entier. Prévoir une **vidéo de secours** de chaque étape (le Wi-Fi d'une salle d'examen est souvent capricieux) et, si possible, le partage de connexion d'un téléphone comme réseau de repli, avec l'IP du PC réservée et un `server.crt` déjà généré pour cette adresse.

### 7.6 — Reproductibilité

Écrire `README.md` à la racine : prérequis (section Environnement PC de ce document), clonage, copie de `secrets.h.example`, création de la PKI, compilation, lancement des services. Puis le **tester vraiment** : cloner le dépôt dans un nouveau dossier, suivre le README à la lettre, et noter chaque étape manquante.

### Tests de validation finale

| # | Test | Attendu |
| --- | --- | --- |
| T7.1 | Endurance 8 h | 0 redémarrage, 0 trou de données, mémoire libre stable à ± 2 Ko |
| T7.2 | Charge processeur | Cœur 1 (temps réel) < 50 % ; marge sur le cœur 0 |
| T7.3 | Tous les tests des lots 1 à 6 | Repassés sur le système complet, résultats dans le tableau 7.3 |
| T7.4 | Clone neuf | Le projet compile et tourne en suivant seulement le README |
| T7.5 | Dépôt propre | T4.14 et T6.10 repassés sur tout l'historique |
| T7.6 | Démo chronométrée | 10 min ± 1, deux fois sans incident |

**Fin du projet** : tag Git `v1.0`, rapport en PDF dans `docs/`, vidéo de secours sauvegardée hors du PC.

## Méthode de travail : Git, journal, routine quotidienne

### Mettre le projet sous Git (J1, 10 minutes)

Le dossier `Projet` n'est pas encore un dépôt. Compléter d'abord `.gitignore` avec les lignes propres au PC :

```
pc/.venv/
flows_cred.json
*.csr
*.srl
__pycache__/
```

Puis :

```powershell
cd D:\GCSE\GCSE2\S1\Technologies_IoT_architectes_protocoles_et_applications\Projet
git init -b main
git add .
git status          # vérifier qu'aucun .key, secrets.h ou build/ n'apparaît
git commit -m "lot0: squelette FreeRTOS, partitions, machine à états"
```

Pour une sauvegarde distante, créer un dépôt **privé** sur GitHub ou GitLab et `git push`. Toujours lancer `git status` avant `git add .` : c'est le dernier moment où l'on voit passer un secret.

### Règles de commit

- Un commit par sous-étape qui marche, avec un message qui dit quoi et dans quel lot : `lot2: PID réglé, Kp=0.8 Ki=2.5`.
- Un commit de fin de lot, après tous les tests, suivi d'un tag : `git tag lot2`. Si un lot suivant casse tout, `git diff lot2` montre exactement ce qui a changé.
- Une seule branche (`main`) : en travaillant seul sur 14 jours, les branches coûtent plus qu'elles ne rapportent. Pour une expérience risquée (plan B du lot 5), une branche temporaire `essai-sklearn`.

### Journal de bord (`docs/journal.md`)

C'est la matière première du rapport et la preuve du travail. Une entrée par jour, 10 minutes maximum :

```markdown
## J5 — 11/12 — Lot 3 (Wi-Fi, MQTT)
Objectif du jour : 3.1 à 3.6
Fait : Wi-Fi + SNTP + publication telemetry
Tests : T3.1 OK (IP en 3,2 s) ; T3.4 OK ; T3.6 OK (offline en 13 s)
Problèmes : broker injoignable → Mosquitto écoutait seulement en local ; ajout de `listener 1883 0.0.0.0`
Décisions : sujets usine/<id>/<type> (permet les ACL par appareil)
Demain : 3.7 à 3.9, tests T3.7 à T3.13
```

Toujours noter les **valeurs mesurées**, pas seulement « OK » : le rapport en a besoin.

### Routine quotidienne (plus de 4 h par jour)

| Moment | Durée | Contenu |
| --- | --- | --- |
| Début | 10 min | relire l'entrée d'hier, choisir les sous-étapes du jour |
| Bloc 1 | \~1 h 45 | réalisation |
| Pause | 15 min | loin de l'écran |
| Bloc 2 | \~1 h 45 | réalisation et tests |
| Fin | 20 min | tests du jour, journal, commit, push |

### Quand ça bloque

- **Plus de 45 minutes sur un même problème** : écrire en une phrase ce qui est attendu et ce qui se passe, puis chercher le message d'erreur exact dans la documentation Espressif et le forum [esp32.com](https://esp32.com).
- **Plus de 2 heures** : appliquer le plan de repli du lot s'il existe, sinon réduire (une classe en moins, une attaque en moins) et le noter dans le journal. Un lot réduit mais validé vaut mieux qu'un lot complet qui ne marche pas.
- **Retard de plus d'une demi-journée sur le planning** : couper d'abord les « Could » (OLED, annotation Grafana), puis les « Should » (anomalie K-means, A6), jamais les « Must » (sécurité machine, mTLS, TinyML de base, démo).

### Sauvegardes

En plus du dépôt distant : copier `pc/pki/ca.key` et `main/secrets.h` sur une clé USB (ils ne sont pas dans Git), et exporter chaque soir les flux Node-RED et le tableau de bord Grafana (ils sont versionnés en JSON).

## Sources et documentation de référence

Sources officielles d'abord : les tutoriels de blogs visent souvent d'anciennes versions (ESP-IDF 4, ancien pilote I2C, Arduino).

### ESP32 et ESP-IDF

- Documentation ESP-IDF pour l'ESP32-S3 (choisir la version v6.1 en haut à gauche) : [docs.espressif.com/projects/esp-idf](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/)
- Exemples officiels, à copier comme point de départ : dossier `D:\Espressif\v6.1.1\esp-idf\examples` (`peripherals/i2c`, `peripherals/pcnt`, `peripherals/ledc`, `protocols/mqtt`, `wifi/getting_started/station`)
- Registre de composants : [components.espressif.com](https://components.espressif.com)
- Fiche technique de l'ESP32-S3 et du module WROOM-1 (brochage, broches réservées) : [espressif.com/en/support/documents/technical-documents](https://www.espressif.com/en/support/documents/technical-documents)
- Documentation FreeRTOS (tâches, files, notifications) : [freertos.org/Documentation](https://www.freertos.org/Documentation/00-Overview)
- Forum : [esp32.com](https://esp32.com)

### Capteurs et actionneurs

- MPU-6050, fiche technique et carte des registres : [invensense.tdk.com](https://invensense.tdk.com/products/motion-tracking/6-axis/mpu-6050/)
- INA226 : [ti.com/product/INA226](https://www.ti.com/product/INA226)
- DS18B20 : [analog.com](https://www.analog.com/en/products/ds18b20.html)
- SSD1306 : fiche technique Solomon Systech (chercher « SSD1306 datasheet »)
- Fiche technique du pont en H utilisé (selon la référence montée sur la maquette)

### Réseau et données

- Spécification MQTT 3.1.1 et 5 : [mqtt.org/mqtt-specification](https://mqtt.org/mqtt-specification/)
- Mosquitto, configuration : [mosquitto.org/man/mosquitto-conf-5.html](https://mosquitto.org/man/mosquitto-conf-5.html)
- Node-RED : [nodered.org/docs](https://nodered.org/docs/)
- InfluxDB 2 et le langage Flux : [docs.influxdata.com/influxdb/v2](https://docs.influxdata.com/influxdb/v2/)
- Grafana : [grafana.com/docs/grafana/latest](https://grafana.com/docs/grafana/latest/)

### Sécurité

- OpenSSL, commandes `req`, `x509`, `ecparam` : [docs.openssl.org](https://docs.openssl.org/master/man1/)
- Mbed TLS et l'API PSA Crypto : [mbed-tls.readthedocs.io](https://mbed-tls.readthedocs.io/en/latest/)
- HMAC, RFC 2104 : [rfc-editor.org/rfc/rfc2104](https://www.rfc-editor.org/rfc/rfc2104)
- Modèle de menaces STRIDE (Microsoft) : [learn.microsoft.com, Threat Modeling Tool](https://learn.microsoft.com/en-us/azure/security/develop/threat-modeling-tool-threats)
- Guide de sécurité de l'Internet des objets, OWASP IoT Top 10 : [owasp.org/www-project-internet-of-things](https://owasp.org/www-project-internet-of-things/)

### IA embarquée et détection

- Edge Impulse, documentation et intégration ESP32 : [docs.edgeimpulse.com](https://docs.edgeimpulse.com)
- TensorFlow Lite for Microcontrollers : [ai.google.dev/edge/litert/microcontrollers](https://ai.google.dev/edge/litert/microcontrollers/overview)
- ESP-DSP (FFT) : [docs.espressif.com/projects/esp-dsp](https://docs.espressif.com/projects/esp-dsp/en/latest/)
- scikit-learn, Isolation Forest : [scikit-learn.org](https://scikit-learn.org/stable/modules/outlier_detection.html#isolation-forest)
- Livre de référence : P. Warden et D. Situnayake, *TinyML*, O'Reilly, 2019

### Documents du projet

- Fiche de projet : `Fiche_de_projet_IoT.pdf` (annexes A.1 à A.3 : PKI, configuration Mosquitto, partitions)
- Guide de prise en main d'ESP-IDF (document précédent) : [Guide ESP-IDF : de zéro au programme sur l'ESP32-S3](https://claude.ai/artifact/GkHLfMwjEU5Sg6FNto6s15)
